/*
 * KCAN Controller kRPC client and vessel stream handling.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc_stream.h"

#include "can_controller.h"
#include "can/flight_state.h"
#include "kcan/protocol.h"
#include "krpc/connection_handshake.h"
#include "krpc/wire.h"
#include "krpc/lwip_tcp_backend.h"
#include "krpc/transport.h"
#include "krpc/messages.h"
#include "krpc/client.h"
#include "session/control_bridge.h"
#include "session/control_handler.h"
#include "session/resource_catalog.h"
#include "session/krpc_session.h"
#include "session/stream_operations.h"
#include "session/vessel_session.h"
#include "session/vessel_stream_configurator.h"
#include "session/stream_update_processor.h"
#include "session/feature_host.h"
#include "status_display.h"
#include "config/runtime_config.h"
#include "app/wifi_link.h"
#include "app/krpc_stream_operations.h"
#include "app/resource_catalog_publisher.h"
#include "app/pico_vessel_configuration_operations.h"
#include "app/pico_stream_update_hooks.h"

#include "pico/critical_section.h"
#include "pico/stdlib.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

class PicoClock final : public krpc::Clock {
public:
    /// Returns the wrapping millisecond counter since boot.
    std::uint32_t now_ms() const override {
        return to_ms_since_boot(get_absolute_time());
    }

    /// Blocks for the requested number of milliseconds.
    void sleep_ms(std::uint32_t duration_ms) override {
        ::sleep_ms(duration_ms);
    }
};

class PicoLock final : public krpc::Lock {
public:
    /// Initializes a Pico critical section for transport receive state.
    PicoLock() {
        critical_section_init(&section_);
    }

    /// Enters the critical section, blocking until it is available.
    void lock() override {
        critical_section_enter_blocking(&section_);
    }

    /// Leaves the critical section.
    void unlock() override {
        critical_section_exit(&section_);
    }

private:
    critical_section_t section_;
};

constexpr unsigned int kProtocolVersion = 2;
constexpr int kReceiveTimeoutMs = 50;
constexpr std::uint32_t kJoystickTimeoutMs = KCAN_JOYSTICK_TIMEOUT_MS;
constexpr std::uint32_t kTrafficUpdateIntervalMs = 2000;
constexpr std::uint32_t kTelemetryRefreshIntervalMs = 1000;
static_assert(kJoystickTimeoutMs > 0);
PicoClock clock;
kcan::app::ResourceCatalogPublisher resource_catalog_publisher(clock);
PicoLock receive_lock;
krpc::LwipTcpBackend tcp_backend;
krpc::Transport transport(tcp_backend, receive_lock);
krpc::RpcClient rpc_client(transport, clock);

/// Converts a count over a nonzero elapsed interval to a saturated per-second rate.
std::uint32_t rate_per_second(std::uint64_t count,
                              std::uint32_t elapsed_ms) {
    const std::uint64_t rate = count * 1000 / elapsed_ms;
    return static_cast<std::uint32_t>(
        std::min<std::uint64_t>(rate, UINT32_MAX));
}

/// Takes transport/CAN counters and updates display rates at two-second intervals.
/// Counter reads reset the accumulated counts.
void update_traffic_display(std::uint32_t now_ms,
                            std::uint32_t& last_update_ms) {
    const std::uint32_t elapsed_ms = now_ms - last_update_ms;
    if (elapsed_ms < kTrafficUpdateIntervalMs) {
        return;
    }
    last_update_ms = now_ms;

    const std::uint64_t network_bytes =
        static_cast<std::uint64_t>(
            transport.take_rx_bytes()) +
        transport.take_tx_bytes();
    std::uint32_t can_rx_frames = 0;
    std::uint32_t can_tx_frames = 0;
    can_take_traffic_counts(can_rx_frames, can_tx_frames);

    const std::uint64_t can_frames =
        static_cast<std::uint64_t>(can_rx_frames) + can_tx_frames;
    status_display_set_traffic(
        rate_per_second(network_bytes, elapsed_ms),
        rate_per_second(can_frames, elapsed_ms));
}

/// Closes the current TCP transport.
void abort_tcp() {
    transport.close();
}

/// Removes a complete transport message if one is available.
bool pop_framed_message(std::vector<std::uint8_t>& message) {
    if (!transport.receive(message)) {
        return false;
    }
    return true;
}

/// Logs and identifies a server disconnect message without closing the transport.
bool log_server_disconnect(
    const std::vector<std::uint8_t>& message) {
    krpc::DisconnectInfo disconnect;
    if (!krpc::parse_disconnect(message, disconnect)) {
        return false;
    }
    std::printf("kRPC server disconnect (reason %u): %s\n",
                static_cast<unsigned>(disconnect.reason),
                disconnect.message.c_str());
    return true;
}

/// Takes a queued update or transport message, filtering unsolicited responses.
/// A server disconnect closes TCP; when no message is available, sleeps 10 ms.
bool receive_message_available(std::vector<std::uint8_t>& message) {
    std::vector<std::uint8_t> rpc_update;
    if (rpc_client.receive_update(rpc_update)) {
        message = std::move(rpc_update);
        return true;
    }
    if (pop_framed_message(message)) {
        if (log_server_disconnect(message)) {
            abort_tcp();
            return false;
        }
        if (rpc_client.report_unsolicited_response(message)) {
            return false;
        }
        return true;
    }
    sleep_ms(10);
    return false;
}

/// Extracts result bytes and null status, logging a parsed RPC error on failure.
bool parse_rpc_result(const std::vector<std::uint8_t>& response,
                      std::vector<std::uint8_t>& value,
                      bool& is_null) {
    krpc::RpcResult parsed;
    if (!krpc::parse_rpc_result(response, parsed)) {
        krpc::RpcErrorInfo error;
        if (krpc::parse_rpc_error(response, error)) {
            std::printf("kRPC RPC error in %s.%s: %s\n",
                        error.service.c_str(), error.exception.c_str(),
                        error.description.c_str());
        }
        return false;
    }
    value = std::move(parsed.value);
    is_null = parsed.is_null;
    return true;
}

/// Invokes a batch with a five-second timeout and returns its raw response.
/// Logs server disconnects and closes TCP when one is reported.
bool invoke_rpc_calls(
    const std::vector<std::vector<std::uint8_t>>& calls,
    std::vector<std::uint8_t>& response) {
    std::vector<std::uint8_t> wire_response;
    if (!rpc_client.invoke_calls(calls, wire_response, 5000)) {
        krpc::DisconnectInfo disconnect;
        if (rpc_client.take_disconnect(disconnect)) {
            std::printf("kRPC server disconnect (reason %u): %s\n",
                        static_cast<unsigned>(disconnect.reason),
                        disconnect.message.c_str());
            abort_tcp();
        }
        return false;
    }
    response = std::move(wire_response);
    return true;
}

/// Sends a batch without waiting for its response.
bool send_rpc_calls(const std::vector<std::vector<std::uint8_t>>& calls) {
    return rpc_client.send_calls(calls);
}

/// Invokes one procedure and returns its non-null result bytes on success.
bool invoke_rpc(const char* service,
                const char* procedure,
                const std::vector<std::vector<std::uint8_t>>& arguments,
                std::vector<std::uint8_t>& result) {
    const std::vector<std::uint8_t> call =
        krpc::RpcClient::encode_procedure_call(
            service, procedure, arguments);
    std::vector<std::uint8_t> response;
    if (!invoke_rpc_calls({call}, response)) {
        return false;
    }
    bool is_null = false;
    return parse_rpc_result(response, result, is_null) && !is_null;
}

kcan::app::PicoVesselConfigurationOperations vessel_configuration_operations(
    invoke_rpc, resource_catalog_publisher);

/// Connects the framed transport to the specified host and port.
bool connect_tcp(const char* host, unsigned short port) {
    return transport.connect(host, port);
}

/// Publishes requested resource snapshots, logging publication failures.
void service_resource_snapshot_requests(kcan::VesselSession& session) {
    while (can_receive_resource_snapshot_request()) {
        if (!resource_catalog_publisher.publish_snapshot(
                session.resource_catalog)) {
            std::printf("Failed to publish requested resource snapshot\n");
        }
    }
}

/// Drains joystick and control inputs and clears timed-out joystick axes.
/// Control RPCs are sent without waiting for responses.
void service_control_inputs(kcan::VesselSession& session) {
    kcan::JoystickEvent joystick_event{};
    while (can_receive_joystick_event(joystick_event)) {
        kcan::apply_joystick_event(
            session, joystick_event,
            to_ms_since_boot(get_absolute_time()), send_rpc_calls);
    }

    kcan::ControlEvent control_event{};
    while (can_receive_control_event(control_event)) {
        kcan::apply_control_event(
            session, control_event, send_rpc_calls);
    }
    kcan::clear_stale_joystick_axes(
        session, to_ms_since_boot(get_absolute_time()),
        kJoystickTimeoutMs, send_rpc_calls);
}

/// Services controls during a synchronous RPC; context must point to a VesselSession.
void service_control_inputs_during_rpc(void* context) {
    service_control_inputs(
        *static_cast<kcan::VesselSession*>(context));
}

/// Applies a session event and logs invalid transitions into backoff.
kcan::KrpcSessionStepResult advance_session(
    kcan::KrpcSession& session, kcan::KrpcSessionEvent event,
    std::uint32_t now_ms) {
    const kcan::KrpcSessionStepResult result = session.step(event, now_ms);
    if (result == kcan::KrpcSessionStepResult::InvalidTransition) {
        std::printf(
            "Invalid kRPC session event %u; entering reconnect backoff\n",
            static_cast<unsigned>(event));
    }
    return result;
}

/// Connects TCP and performs the kRPC handshake, advancing session state.
/// Updates the OLED and logs failures; closes TCP on handshake failure.
bool perform_handshake(
    const char* host, unsigned short port,
    kcan::KrpcSession& session_state) {
    status_display_set_krpc_status("CONNECTING");
    std::printf("Connecting to kRPC at %s:%u...\n", host, port);
    if (!connect_tcp(host, port)) {
        std::printf("kRPC connection failed\n");
        status_display_set_krpc_status("OFFLINE");
        advance_session(
            session_state, kcan::KrpcSessionEvent::TcpConnectFailed,
            to_ms_since_boot(get_absolute_time()));
        return false;
    }
    if (advance_session(session_state, kcan::KrpcSessionEvent::TcpConnected,
                        to_ms_since_boot(get_absolute_time())) !=
        kcan::KrpcSessionStepResult::Advanced) {
        abort_tcp();
        status_display_set_krpc_status("OFFLINE");
        return false;
    }
    const krpc::ConnectionHandshakeResult result =
        krpc::perform_connection_handshake(
            transport, clock, "KCAN Controller", kProtocolVersion);
    if (result.status == krpc::ConnectionHandshakeStatus::Accepted) {
        std::printf("kRPC connected\n");
        status_display_set_krpc_status("CONNECTED");
        if (advance_session(
                session_state, kcan::KrpcSessionEvent::HandshakeAccepted,
                to_ms_since_boot(get_absolute_time())) !=
            kcan::KrpcSessionStepResult::Advanced) {
            abort_tcp();
            status_display_set_krpc_status("OFFLINE");
            return false;
        }
        return true;
    }

    krpc::log_connection_handshake_failure(result);
    status_display_set_krpc_status("OFFLINE");
    abort_tcp();
    advance_session(
        session_state, kcan::KrpcSessionEvent::HandshakeFailed,
        to_ms_since_boot(get_absolute_time()));
    return false;
}

/// Adds scene and active-vessel streams, logging and displaying setup failures.
/// A successful first stream is not explicitly removed if the second add fails.
bool add_session_streams(
    kcan::VesselSession& session,
    kcan::app::KrpcStreamOperations& stream_operations) {
    if (!session.session_streams.add(
            {kcan::FeatureKind::Scene, "KRPC", "get_GameScene", 0.0f},
            {}, stream_operations)) {
        std::printf("Failed to add game-scene stream\n");
        status_display_set_krpc_status("ERROR");
        return false;
    }
    if (!session.session_streams.add(
            {kcan::FeatureKind::ActiveVessel,
             "SpaceCenter", "get_ActiveVessel", 0.0f},
            {}, stream_operations)) {
        std::printf("Failed to add active-vessel stream\n");
        status_display_set_krpc_status("ERROR");
        return false;
    }
    return true;
}

/// Polls current telemetry bindings and applies queued updates before the response.
/// Returns false for RPC, update, or refresh errors, or if the response becomes
/// stale before application; individual handling may already have changed state.
bool refresh_telemetry(
    kcan::VesselSession& session,
    kcan::app::KrpcStreamOperations& stream_operations,
    kcan::FeatureHost& feature_host,
    kcan::StreamUpdateHooks& hooks) {
    const std::vector<kcan::StreamBinding> bindings =
        kcan::telemetry_refresh_bindings(session);
    if (bindings.empty()) {
        return true;
    }
    std::vector<std::vector<std::uint8_t>> calls;
    calls.reserve(bindings.size());
    for (const kcan::StreamBinding& binding : bindings) {
        calls.push_back(krpc::RpcClient::encode_procedure_call(
            binding.spec.service, binding.spec.procedure, binding.arguments));
    }
    std::vector<std::uint8_t> response;
    const std::uint32_t started_ms = clock.now_ms();
    if (!invoke_rpc_calls(calls, response)) {
        std::printf("Telemetry refresh request failed\n");
        return false;
    }
    if (clock.now_ms() - started_ms >=
        kcan::FlightState::kFreshnessTimeoutMs) {
        std::printf("Telemetry refresh response arrived too late\n");
        return false;
    }
    std::vector<std::uint8_t> update;
    while (rpc_client.receive_update(update)) {
        if (!kcan::process_stream_update(
                update, session, stream_operations,
                feature_host, hooks)) {
            return false;
        }
    }
    if (clock.now_ms() - started_ms >=
        kcan::FlightState::kFreshnessTimeoutMs) {
        std::printf("Telemetry refresh became stale while processing updates\n");
        return false;
    }
    return kcan::process_telemetry_refresh(
        response, bindings, session, stream_operations, feature_host, hooks);
}

/// Services controls, snapshots, telemetry refreshes, and incoming stream updates.
/// Installs a control-poll callback during synchronous RPCs and clears it on exit.
/// Link or processing failure closes or abandons the connection and advances backoff.
void run_connected_session(
    kcan::KrpcSession& session_state,
    kcan::VesselSession& session,
    kcan::app::KrpcStreamOperations& stream_operations,
    kcan::FeatureHost& feature_host,
    std::uint32_t& last_traffic_update_ms) {
    kcan::app::PicoStreamUpdateHooks update_hooks(
        clock, vessel_configuration_operations);
    std::uint32_t last_refresh_ms = clock.now_ms();
    rpc_client.set_invoke_poll_callback(
        service_control_inputs_during_rpc, &session);
    while (true) {
        update_traffic_display(to_ms_since_boot(get_absolute_time()),
                               last_traffic_update_ms);
        if (!wifi_link_is_up()) {
            can_set_controller_status(false, false);
            ensure_wifi_connected();
            can_set_controller_status(true, false);
            abort_tcp();
            std::printf("Wi-Fi link lost; reconnecting kRPC\n");
            status_display_set_krpc_status("OFFLINE");
            advance_session(
                session_state, kcan::KrpcSessionEvent::LinkLost,
                to_ms_since_boot(get_absolute_time()));
            break;
        }
        if (transport.is_closed()) {
            std::printf("kRPC link closed; reconnecting\n");
            can_set_controller_status(wifi_link_is_up(), false);
            status_display_set_krpc_status("OFFLINE");
            advance_session(
                session_state, kcan::KrpcSessionEvent::LinkLost,
                to_ms_since_boot(get_absolute_time()));
            break;
        }

        service_control_inputs(session);
        service_resource_snapshot_requests(session);

        const std::uint32_t now_ms = clock.now_ms();
        if (session.should_process_flight_streams() &&
            now_ms - last_refresh_ms >= kTelemetryRefreshIntervalMs) {
            last_refresh_ms = now_ms;
            if (!refresh_telemetry(session, stream_operations,
                                   feature_host, update_hooks)) {
                std::printf("Reconnecting after telemetry refresh failure\n");
                abort_tcp();
                can_set_controller_status(wifi_link_is_up(), false);
                status_display_set_krpc_status("OFFLINE");
                advance_session(session_state, kcan::KrpcSessionEvent::LinkLost,
                                clock.now_ms());
                break;
            }
        }

        std::vector<std::uint8_t> update;
        if (!receive_message_available(update)) {
            continue;
        }
        if (!kcan::process_stream_update(
            update, session, stream_operations,
            feature_host, update_hooks)) {
            std::printf("Reconnecting after kRPC stream failure\n");
            abort_tcp();
            can_set_controller_status(wifi_link_is_up(), false);
            status_display_set_krpc_status("OFFLINE");
            advance_session(session_state, kcan::KrpcSessionEvent::LinkLost,
                            to_ms_since_boot(get_absolute_time()));
            break;
        }
    }
    rpc_client.set_invoke_poll_callback(nullptr);
}

}  // namespace

/// Reconnects indefinitely, respecting session backoff and reinitializing vessel state.
/// Connection and subscription failures are logged and retried.
void run_krpc_session_loop(const char* host, unsigned short port) {
    std::uint32_t last_traffic_update_ms =
        to_ms_since_boot(get_absolute_time());
    kcan::KrpcSession session_state;
    while (true) {
        const std::uint32_t now_ms =
            to_ms_since_boot(get_absolute_time());
        if (session_state.state() == kcan::KrpcSessionState::Backoff) {
            const kcan::KrpcSessionStepResult result = advance_session(
                session_state, kcan::KrpcSessionEvent::BackoffElapsed,
                now_ms);
            if (result != kcan::KrpcSessionStepResult::Advanced) {
                const std::uint32_t remaining_ms =
                    session_state.backoff_remaining_ms(now_ms);
                sleep_ms(remaining_ms < 10 ? remaining_ms : 10);
                continue;
            }
        }
        ensure_wifi_connected();
        can_set_controller_status(true, false);
        rpc_client.reset();
        update_traffic_display(to_ms_since_boot(get_absolute_time()),
                               last_traffic_update_ms);
        if (!perform_handshake(host, port, session_state)) {
            continue;
        }

        kcan::VesselSession session;
        kcan::app::KrpcStreamOperations stream_operations(invoke_rpc);
        kcan::FeatureHost feature_host;
        if (!add_session_streams(session, stream_operations)) {
            abort_tcp();
            advance_session(
                session_state,
                kcan::KrpcSessionEvent::SubscribeFailed,
                to_ms_since_boot(get_absolute_time()));
            continue;
        }
        if (advance_session(session_state,
                            kcan::KrpcSessionEvent::SubscribeComplete,
                            to_ms_since_boot(get_absolute_time())) !=
            kcan::KrpcSessionStepResult::Advanced) {
            abort_tcp();
            continue;
        }
        can_set_controller_status(true, true);

        run_connected_session(
            session_state, session, stream_operations,
            feature_host, last_traffic_update_ms);
    }

}

void krpc_stream_task(const char* host, unsigned short port) {
    run_krpc_session_loop(host, port);
}
