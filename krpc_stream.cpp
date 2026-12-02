/*
 * KCAN Controller kRPC client and vessel stream handling.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc_stream.h"

#include "can_controller.h"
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
#include "session/vessel_stream_manager.h"
#include "session/vessel_stream_configurator.h"
#include "session/stream_update_processor.h"
#include "session/feature_host.h"
#include "status_display.h"
#include "config/runtime_config.h"
#include "app/wifi_link.h"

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
    std::uint32_t now_ms() const override {
        return to_ms_since_boot(get_absolute_time());
    }

    void sleep_ms(std::uint32_t duration_ms) override {
        ::sleep_ms(duration_ms);
    }
};

class PicoLock final : public krpc::Lock {
public:
    PicoLock() {
        critical_section_init(&section_);
    }

    void lock() override {
        critical_section_enter_blocking(&section_);
    }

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
static_assert(kJoystickTimeoutMs > 0);
PicoClock clock;
PicoLock receive_lock;
krpc::LwipTcpBackend tcp_backend;
krpc::Transport transport(tcp_backend, receive_lock);
krpc::RpcClient rpc_client(transport, clock);

std::uint32_t rate_per_second(std::uint64_t count,
                              std::uint32_t elapsed_ms) {
    const std::uint64_t rate = count * 1000 / elapsed_ms;
    return static_cast<std::uint32_t>(
        std::min<std::uint64_t>(rate, UINT32_MAX));
}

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

bool encode_procedure_call(const char* service, const char* procedure,
                           const std::vector<std::vector<std::uint8_t>>&
                               arguments,
                           std::vector<std::uint8_t>& call) {
    call.clear();
    krpc::append_string(call, 1, service);
    krpc::append_string(call, 2, procedure);
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        std::vector<std::uint8_t> argument;
        krpc::append_u32_field(argument, 1, static_cast<std::uint32_t>(i));
        krpc::append_bytes(argument, 2, arguments[i]);

        krpc::append_bytes(call, 3, argument);
    }
    return true;
}

void abort_tcp() {
    transport.close();
}

bool pop_framed_message(std::vector<std::uint8_t>& message) {
    if (!transport.receive(message)) {
        return false;
    }
    return true;
}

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
        return true;
    }
    sleep_ms(10);
    return false;
}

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

bool send_rpc_calls(const std::vector<std::vector<std::uint8_t>>& calls) {
    return rpc_client.send_calls(calls);
}

bool invoke_rpc(const char* service,
                const char* procedure,
                const std::vector<std::vector<std::uint8_t>>& arguments,
                std::vector<std::uint8_t>& result) {
    std::vector<std::uint8_t> call;
    if (!encode_procedure_call(service, procedure, arguments, call)) {
        return false;
    }
    std::vector<std::uint8_t> response;
    if (!invoke_rpc_calls({call}, response)) {
        return false;
    }
    bool is_null = false;
    return parse_rpc_result(response, result, is_null) && !is_null;
}

bool decode_stream_id(const std::vector<std::uint8_t>& value,
                      std::uint64_t& stream_id) {
    return krpc::decode_stream_id(value, stream_id);
}

std::vector<std::uint8_t> encode_u64_argument(std::uint64_t value) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, value);
    return argument;
}

std::vector<std::uint8_t> encode_float_argument(float value) {
    std::vector<std::uint8_t> argument;
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    krpc::append_u32(argument, bits);
    return argument;
}

template <typename Publisher, typename Message>
void enqueue_can_message(Publisher publisher, const Message& message) {
    const std::uint32_t deadline =
        to_ms_since_boot(get_absolute_time()) + 100;
    while (!publisher(message)) {
        if (to_ms_since_boot(get_absolute_time()) >= deadline) {
            std::printf("Dropped CAN publish message: queue timeout\n");
            return;
        }
        sleep_ms(1);
    }
}

bool send_resource_catalog(const std::vector<std::string>& names,
                           std::uint16_t generation) {
    if (names.size() > std::numeric_limits<std::uint16_t>::max()) {
        return false;
    }
    for (const std::string& name : names) {
        if (name.empty() ||
            name.size() > std::numeric_limits<std::uint8_t>::max()) {
            return false;
        }
    }

    const kcan::ResourceCatalogBegin begin = {
        generation,
        static_cast<std::uint16_t>(names.size()),
    };
    enqueue_can_message(can_publish_resource_catalog, begin);

    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::uint16_t resource_id =
            static_cast<std::uint16_t>(i + 1);
        const std::string& name = names[i];
        for (std::size_t offset = 0; offset < name.size();) {
            kcan::ResourceNameFragment fragment = {};
            fragment.generation = generation;
            fragment.resource_id = resource_id;
            fragment.total_length = static_cast<std::uint8_t>(name.size());
            fragment.offset = static_cast<std::uint8_t>(offset);
            fragment.length = static_cast<std::uint8_t>(
                std::min<std::size_t>(
                    kcan::kResourceNameFragmentBytes,
                    name.size() - offset));
            for (std::uint8_t j = 0; j < fragment.length; ++j) {
                fragment.bytes[j] =
                    static_cast<std::uint8_t>(name[offset + j]);
            }
            enqueue_can_message(can_publish_resource_name, fragment);
            offset += fragment.length;
        }
    }
    return true;
}

class PicoVesselConfigurationOperations final
    : public kcan::VesselConfigurationOperations {
public:
    bool invoke(
        const char* service, const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments,
        std::vector<std::uint8_t>& result) override {
        return invoke_rpc(service, procedure, arguments, result);
    }

    bool publish_resource_catalog(
        const std::vector<std::string>& names,
        std::uint16_t generation) override {
        return send_resource_catalog(names, generation);
    }
};

PicoVesselConfigurationOperations vessel_configuration_operations;

bool connect_tcp(const char* host, unsigned short port) {
    return transport.connect(host, port);
}

bool send_scene_change(std::uint32_t scene) {
    if (scene > static_cast<std::uint32_t>(kcan::Scene::Administration)) {
        std::printf("Received invalid kRPC scene value %lu\n",
                    static_cast<unsigned long>(scene));
        return false;
    }
    enqueue_can_message(can_publish_scene_change,
                        static_cast<kcan::Scene>(scene));
    return true;
}

class KrpcStreamOperations final : public kcan::StreamOperations {
public:
    bool add_stream(
        const char* service, const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments,
        std::uint64_t& stream_id) override {
        std::vector<std::uint8_t> nested_call;
        if (!encode_procedure_call(
                service, procedure, arguments, nested_call)) {
            return false;
        }

        std::vector<std::uint8_t> result;
        if (!invoke_rpc("KRPC", "AddStream", {nested_call}, result)) {
            std::printf("Failed to add stream for %s.%s\n",
                        service, procedure);
            return false;
        }
        if (!decode_stream_id(result, stream_id)) {
            constexpr std::size_t kMaxLoggedResultBytes = 16;
            const std::size_t logged_result_bytes =
                std::min(result.size(), kMaxLoggedResultBytes);
            std::printf(
                "Invalid stream ID payload for %s.%s (%u bytes):",
                service, procedure, static_cast<unsigned>(result.size()));
            for (std::size_t index = 0;
                 index < logged_result_bytes; ++index) {
                std::printf(" %02x", static_cast<unsigned>(result[index]));
            }
            if (logged_result_bytes < result.size()) {
                std::printf(" ...");
            }
            std::printf("\n");
            return false;
        }
        return true;
    }

    bool remove_stream(std::uint64_t stream_id) override {
        std::vector<std::uint8_t> result;
        return invoke_rpc("KRPC", "RemoveStream",
                          {encode_u64_argument(stream_id)}, result);
    }

    bool set_stream_rate(
        std::uint64_t stream_id, float rate) override {
        std::vector<std::uint8_t> result;
        return invoke_rpc("KRPC", "SetStreamRate",
                          {encode_u64_argument(stream_id),
                           encode_float_argument(rate)},
                          result);
    }
};

void service_control_inputs(kcan::VesselSession& session) {
    kcan::JoystickEvent joystick_event{};
    while (can_receive_joystick_event(joystick_event)) {
        kcan::apply_joystick_event(
            session, joystick_event,
            to_ms_since_boot(get_absolute_time()), send_rpc_calls);
    }

    CanControlEvent control_event{};
    while (can_receive_control_event(control_event)) {
        kcan::apply_control_event(
            session, control_event, send_rpc_calls);
    }
    kcan::clear_stale_joystick_axes(
        session, to_ms_since_boot(get_absolute_time()),
        kJoystickTimeoutMs, send_rpc_calls);
}

void service_control_inputs_during_rpc(void* context) {
    service_control_inputs(
        *static_cast<kcan::VesselSession*>(context));
}

void clear_vessel_streams(kcan::VesselSession& session,
                           kcan::StreamOperations& operations) {
    if (!session.remove_vessel_streams(operations)) {
        std::printf("Failed to remove one or more vessel streams\n");
    }
    can_set_navball_status({false, false, false});
    can_set_flight_vertical_speed(0);
    can_set_maneuver_delta_v_cm_per_s(0);
    can_set_current_stage(0);
}

class PicoStreamUpdateHooks final : public kcan::StreamUpdateHooks {
public:
    bool publish_scene_change(std::uint32_t scene) override {
        return send_scene_change(scene);
    }

    void clear_vessel_streams(
        kcan::VesselSession& session,
        kcan::StreamOperations& operations) override {
        ::clear_vessel_streams(session, operations);
        kcan::publish_empty_resource_catalog(
            session.resource_catalog, vessel_configuration_operations);
    }

    bool configure_vessel(
        kcan::VesselSession& session,
        std::uint64_t vessel_id,
        kcan::StreamOperations& operations,
        kcan::VesselStreamManager& stream_manager) override {
        return kcan::configure_vessel(
            session, vessel_id, operations, stream_manager,
            vessel_configuration_operations);
    }
};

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

bool add_session_streams(
    kcan::VesselSession& session,
    KrpcStreamOperations& stream_operations) {
    if (!session.session_streams.add(
            {kcan::FeatureKind::Scene, kcan::StreamScope::Scene,
             "KRPC", "get_GameScene", 0.0f, false},
            {}, stream_operations)) {
        std::printf("Failed to add game-scene stream\n");
        status_display_set_krpc_status("ERROR");
        return false;
    }
    if (!session.session_streams.add(
            {kcan::FeatureKind::ActiveVessel,
             kcan::StreamScope::Scene,
             "SpaceCenter", "get_ActiveVessel", 0.0f, false},
            {}, stream_operations)) {
        std::printf("Failed to add active-vessel stream\n");
        status_display_set_krpc_status("ERROR");
        return false;
    }
    return true;
}

void run_connected_session(
    kcan::KrpcSession& session_state,
    kcan::VesselSession& session,
    KrpcStreamOperations& stream_operations,
    kcan::VesselStreamManager& stream_manager,
    kcan::FeatureHost& feature_host,
    std::uint32_t& last_traffic_update_ms) {
    PicoStreamUpdateHooks update_hooks;
    rpc_client.set_invoke_poll_callback(
        service_control_inputs_during_rpc, &session);
    while (true) {
        update_traffic_display(to_ms_since_boot(get_absolute_time()),
                               last_traffic_update_ms);
        if (!wifi_link_is_up()) {
            ensure_wifi_connected();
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
            status_display_set_krpc_status("OFFLINE");
            advance_session(
                session_state, kcan::KrpcSessionEvent::LinkLost,
                to_ms_since_boot(get_absolute_time()));
            break;
        }

        service_control_inputs(session);

        std::vector<std::uint8_t> update;
        if (!receive_message_available(update)) {
            continue;
        }
        kcan::process_stream_update(
            update, session, stream_operations, stream_manager,
            feature_host, update_hooks);
    }
    rpc_client.set_invoke_poll_callback(nullptr);
}

}  // namespace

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
        rpc_client.reset();
        update_traffic_display(to_ms_since_boot(get_absolute_time()),
                               last_traffic_update_ms);
        if (!perform_handshake(host, port, session_state)) {
            continue;
        }

        kcan::VesselSession session;
        KrpcStreamOperations stream_operations;
        kcan::VesselStreamManager stream_manager;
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

        run_connected_session(
            session_state, session, stream_operations, stream_manager,
            feature_host, last_traffic_update_ms);
    }

}

void krpc_stream_task(const char* host, unsigned short port) {
    run_krpc_session_loop(host, port);
}
