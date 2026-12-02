/*
 * KCAN Controller kRPC client and vessel stream handling.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc_stream.h"

#include "can_controller.h"
#include "kcan/protocol.h"
#include "krpc/wire.h"
#include "krpc/lwip_tcp_backend.h"
#include "krpc/transport.h"
#include "krpc/messages.h"
#include "krpc/client.h"
#include "session/control_bridge.h"
#include "session/resource_catalog.h"
#include "session/stream_router.h"
#include "session/krpc_session.h"
#include "session/stream_operations.h"
#include "session/vessel_session.h"
#include "session/vessel_stream_manager.h"
#include "features/navball_status.h"
#include "features/resource_stream.h"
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

using kcan::ResourceReading;
using kcan::ResourceStream;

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

using krpc::read_varint;
using krpc::read_bytes_field;
using krpc::skip_field;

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

std::vector<std::uint8_t> encode_connection_request(const char* name) {
    std::vector<std::uint8_t> request;
    krpc::append_string(request, 2, name);
    krpc::append_u32_field(request, 4, kProtocolVersion);

    std::vector<std::uint8_t> message;
    krpc::append_bytes(message, 4, request);
    return message;
}

bool send_framed(const std::vector<std::uint8_t>& message) {
    return transport.send(message);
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

bool receive_framed(std::vector<std::uint8_t>& message) {
    const std::uint32_t deadline = to_ms_since_boot(get_absolute_time()) + 5000;
    while (!transport.is_closed() &&
           to_ms_since_boot(get_absolute_time()) < deadline) {
        if (pop_framed_message(message)) {
            return true;
        }
        sleep_ms(10);
    }
    return false;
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

bool parse_nested_field(const std::uint8_t* data, std::size_t length,
                        std::uint32_t field_number,
                        const std::uint8_t*& nested,
                        std::size_t& nested_length) {
    return krpc::find_nested_field(data, length, field_number,
                                   nested, nested_length);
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

std::uint64_t decode_u64(const std::vector<std::uint8_t>& value) {
    std::uint64_t decoded = 0;
    krpc::decode_u64(value, decoded);
    return decoded;
}

bool decode_stream_id(const std::vector<std::uint8_t>& value,
                      std::uint64_t& stream_id) {
    return krpc::decode_stream_id(value, stream_id);
}

std::uint32_t decode_enum(const std::vector<std::uint8_t>& value) {
    return static_cast<std::uint32_t>(decode_u64(value));
}

double decode_double(const std::vector<std::uint8_t>& value) {
    double decoded = 0.0;
    krpc::decode_double(value, decoded);
    return decoded;
}

std::vector<std::uint8_t> encode_object_argument(std::uint64_t object_id) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, object_id);
    return argument;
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

bool decode_float(const std::vector<std::uint8_t>& value, float& decoded) {
    return krpc::decode_float(value, decoded);
}

bool decode_first_object_id(const std::vector<std::uint8_t>& encoded,
                            std::uint64_t& object_id) {
    return krpc::decode_first_object_id(encoded, object_id);
}

bool decode_vector_magnitude(const std::vector<std::uint8_t>& encoded,
                             double& magnitude) {
    return krpc::decode_vector_magnitude(encoded, magnitude);
}

bool parse_resource_names(const std::vector<std::uint8_t>& encoded,
                          std::vector<std::string>& names) {
    return krpc::parse_resource_names(encoded, names);
}

bool load_resource_names(std::uint64_t vessel_id,
                         std::uint64_t& resources_id,
                         std::vector<std::string>& names) {
    std::vector<std::uint8_t> resources_result;
    if (!invoke_rpc("SpaceCenter", "Vessel_Resources",
                    {encode_object_argument(vessel_id)}, resources_result)) {
        return false;
    }
    resources_id = decode_u64(resources_result);
    if (resources_id == 0) {
        return false;
    }

    std::vector<std::uint8_t> names_result;
    if (!invoke_rpc("SpaceCenter", "Resources_get_Names",
                    {encode_object_argument(resources_id)}, names_result)) {
        return false;
    }
    return parse_resource_names(names_result, names);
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

void apply_control_event(kcan::VesselSession& session,
                         const CanControlEvent& event) {
    kcan::ControlBridge& control = session.control_bridge;
    if (!session.is_flight_scene() ||
        control.control_object_id == 0) {
        std::printf("Ignoring CAN control without an active Flight control\n");
        return;
    }

    if (event.type == CanControlEventType::Button) {
        const kcan::ButtonEvent& button = event.payload.button;
        if (button.button_id >= control.button_sequences.size()) {
            std::printf("Unsupported vessel control ID %u\n",
                        static_cast<unsigned>(button.button_id));
            return;
        }
        if (!control.accept_button(button.button_id, button.sequence)) {
            return;
        }
        if (button.button_id ==
                static_cast<std::uint8_t>(
                    kcan::VesselControl::Parachutes) &&
            button.state == kcan::ButtonState::Released) {
            return;
        }

        std::vector<std::uint8_t> call;
        if (!control.make_button_call(button, call) ||
            !send_rpc_calls({call})) {
            std::printf("Failed to apply vessel control ID %u\n",
                        static_cast<unsigned>(button.button_id));
        }
        return;
    }

    if (event.type == CanControlEventType::ActionGroup) {
        const kcan::ActionGroupEvent& action_group =
            event.payload.action_group;
        if (action_group.group_id >=
            control.action_group_sequences.size()) {
            std::printf("Invalid action group ID %u\n",
                        static_cast<unsigned>(action_group.group_id));
            return;
        }
        if (!control.accept_action_group(
                action_group.group_id, action_group.sequence)) {
            return;
        }
        if (action_group.state != kcan::ButtonState::Pressed) {
            return;
        }
        if (action_group.group_id > 9 &&
            !control.extended_action_groups_available) {
            std::printf(
                "Action group %u requires Extended Action Groups\n",
                static_cast<unsigned>(action_group.group_id));
            return;
        }

        std::vector<std::uint8_t> call;
        if (!control.make_action_group_call(action_group, call) ||
            !send_rpc_calls({call})) {
            std::printf("Failed to toggle action group %u\n",
                        static_cast<unsigned>(action_group.group_id));
        }
    }
}

void apply_joystick_event(kcan::VesselSession& session,
                          const kcan::JoystickEvent& event) {
    kcan::ControlBridge& control = session.control_bridge;
    if (!session.is_flight_scene() ||
        control.control_object_id == 0) {
        return;
    }
    if (!control.accept_joystick(event.joystick, event.sequence)) {
        return;
    }
    std::vector<std::vector<std::uint8_t>> calls;
    if (!control.make_joystick_calls(
            event.joystick, event.x, event.y, event.z, calls) ||
        !send_rpc_calls(calls)) {
        std::printf("Failed to apply %s joystick axes\n",
                    event.joystick == kcan::Joystick::Rotation
                        ? "rotation"
                        : "translation");
        return;
    }
    control.record_joystick(
        event.joystick,
        to_ms_since_boot(get_absolute_time()),
        event.x, event.y, event.z);
}

void clear_stale_joystick_axes(kcan::VesselSession& session) {
    kcan::ControlBridge& control = session.control_bridge;
    if (!session.is_flight_scene() ||
        control.control_object_id == 0) {
        return;
    }

    const std::uint32_t now_ms =
        to_ms_since_boot(get_absolute_time());
    for (std::size_t index = 0;
         index < control.joystick_input_active.size();
         ++index) {
        if (!control.joystick_is_stale(
                index, now_ms, kJoystickTimeoutMs)) {
            continue;
        }
        const kcan::Joystick joystick =
            static_cast<kcan::Joystick>(index);
        std::vector<std::vector<std::uint8_t>> calls;
        if (control.make_joystick_calls(
                joystick, 0.0f, 0.0f, 0.0f, calls) &&
            send_rpc_calls(calls)) {
            control.mark_joystick_cleared(index);
        } else {
            control.mark_joystick_update_failed(index, now_ms);
            std::printf("Failed to clear stale joystick axes\n");
        }
    }
}

void publish_empty_resource_catalog(kcan::ResourceCatalog& catalog) {
    ++catalog.generation;
    if (!send_resource_catalog({}, catalog.generation)) {
        std::printf("Failed to publish empty resource catalog\n");
    }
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

bool configure_vessel(kcan::VesselSession& session,
                      std::uint64_t vessel_id,
                      kcan::StreamOperations& operations,
                      kcan::VesselStreamManager& stream_manager) {
    kcan::ResourceCatalog& catalog = session.resource_catalog;
    kcan::ControlBridge& control = session.control_bridge;
    std::uint64_t vertical_speed_stream = kcan::kInvalidStreamId;
    std::uint64_t stage_stream = kcan::kInvalidStreamId;
    std::uint64_t nodes_stream = kcan::kInvalidStreamId;

#ifdef KCAN_FEATURE_FLIGHT_TELEMETRY
    std::vector<std::uint8_t> flight_result;
    if (!invoke_rpc("SpaceCenter", "Vessel_Flight",
                    {encode_object_argument(vessel_id)},
                    flight_result)) {
        return false;
    }
    const std::uint64_t flight_object_id = decode_u64(flight_result);
    if (flight_object_id == 0) {
        return false;
    }
    const kcan::StreamSetupResult flight_setup =
        stream_manager.add_required_flight_streams(
            session, vessel_id, flight_object_id, operations);
    if (!flight_setup.ready) {
        if (!flight_setup.rollback_succeeded) {
            std::printf("Failed to roll back required flight streams\n");
        }
        return false;
    }
    if (!stream_manager.add_optional_stream(
            session, "Flight_get_VerticalSpeed", flight_object_id,
            vertical_speed_stream, operations,
            kcan::FeatureKind::FlightVerticalSpeed)) {
        std::printf("Vertical speed stream unavailable\n");
    }
#else
    session.active_vessel_id = vessel_id;
    session.flight_streams_added = true;
#endif

    auto add_optional_stream = [&](const char* procedure,
                                   std::uint64_t object_id,
                                   std::uint64_t& stream_id,
                                   kcan::FeatureKind feature) {
        if (!stream_manager.add_optional_stream(
                session, procedure, object_id, stream_id, operations,
                feature)) {
            std::printf("%s stream unavailable\n", procedure);
            return false;
        }
        return true;
    };

    std::vector<std::uint8_t> control_result;
    if (invoke_rpc("SpaceCenter", "Vessel_Control",
                   {encode_object_argument(vessel_id)},
                   control_result)) {
        control.control_object_id = decode_u64(control_result);
    }
    if (control.control_object_id != 0) {
        std::vector<std::uint8_t> action_group_probe;
        control.extended_action_groups_available = invoke_rpc(
            "SpaceCenter", "Control_GetActionGroup",
            {encode_object_argument(control.control_object_id),
             encode_u64_argument(10)},
            action_group_probe);
        if (!control.extended_action_groups_available) {
            std::printf(
                "Extended Action Groups unavailable; using groups 0-9\n");
        }
    } else {
        std::printf("Failed to obtain vessel control interface\n");
    }
    if (control.control_object_id != 0) {
#ifdef KCAN_FEATURE_MANEUVER_TELEMETRY
        add_optional_stream("Control_get_CurrentStage",
                            control.control_object_id,
                            stage_stream,
                            kcan::FeatureKind::ControlStage);
        add_optional_stream("Control_get_Nodes",
                            control.control_object_id,
                            nodes_stream,
                            kcan::FeatureKind::ControlNodes);
#endif
    }
    kcan::features::NavballStatusFeature navball_status_feature;
    if (!navball_status_feature.configure(
            control.control_object_id, vessel_id,
            session.navball_streams, operations)) {
        std::printf("One or more navball status streams unavailable\n");
    }

#ifdef KCAN_FEATURE_RESOURCE_STREAMS
    std::vector<std::string> names;
    if (!load_resource_names(vessel_id,
                             catalog.resources_id, names)) {
        std::printf("Failed to retrieve vessel resource names\n");
        publish_empty_resource_catalog(catalog);
        return true;
    }

    catalog.set_names(names);
    ++catalog.generation;
    if (!send_resource_catalog(names, catalog.generation)) {
        std::printf("Invalid or unpublishable vessel resource catalog\n");
        publish_empty_resource_catalog(catalog);
        return true;
    }

    const kcan::StreamSetupResult resource_setup =
        stream_manager.add_resource_streams(session, operations);
    if (!resource_setup.ready) {
        std::printf("Failed to add vessel resource stream\n");
        if (!resource_setup.rollback_succeeded) {
            std::printf("Failed to roll back one or more resource streams\n");
        }
        publish_empty_resource_catalog(catalog);
    }
#else
    publish_empty_resource_catalog(catalog);
#endif
    return true;
}

bool perform_handshake(
    const char* host, unsigned short port,
    kcan::KrpcSession& session_state) {
    status_display_set_krpc_status("CONNECTING");
    std::printf("Connecting to kRPC at %s:%u...\n", host, port);
    session_state.on_tcp_connect_attempt();
    if (!connect_tcp(host, port)) {
        std::printf("kRPC connection failed\n");
        status_display_set_krpc_status("OFFLINE");
        session_state.on_tcp_connect_failed(
            to_ms_since_boot(get_absolute_time()));
        return false;
    }
    session_state.on_tcp_connected();
    if (!send_framed(encode_connection_request("KCAN Controller"))) {
        std::printf("kRPC handshake send failed\n");
        status_display_set_krpc_status("OFFLINE");
        abort_tcp();
        session_state.on_handshake_failed(
            to_ms_since_boot(get_absolute_time()));
        session_state.on_handshake_failed(
            to_ms_since_boot(get_absolute_time()));
        return false;
    }

    std::vector<std::uint8_t> handshake;
    if (!receive_framed(handshake)) {
        std::printf("kRPC handshake response timed out or link closed\n");
    } else if (krpc::parse_connection_response(handshake, kProtocolVersion)) {
        std::printf("kRPC connected\n");
        status_display_set_krpc_status("CONNECTED");
        session_state.on_handshake_accepted();
        return true;
    } else {
        krpc::ConnectionResponseInfo response;
        if (krpc::parse_connection_response_info(handshake, response)) {
            std::printf(
                "kRPC handshake rejected (status %u, protocol %u): %s\n",
                static_cast<unsigned>(response.status),
                static_cast<unsigned>(response.protocol_version),
                response.message.c_str());
        } else if (!log_server_disconnect(handshake)) {
            std::printf("kRPC handshake failed: invalid response\n");
        }
    }
    status_display_set_krpc_status("OFFLINE");
    abort_tcp();
    return false;
}

bool add_session_streams(
    kcan::VesselSession& session,
    KrpcStreamOperations& stream_operations) {
    kcan::StreamRouter& streams = session.streams;
    if (!stream_operations.add_stream(
            "KRPC", "get_GameScene", {}, streams.scene_stream)) {
        std::printf("Failed to add game-scene stream\n");
        status_display_set_krpc_status("ERROR");
        return false;
    }
    if (!stream_operations.add_stream(
            "SpaceCenter", "get_ActiveVessel", {},
            streams.active_vessel_stream)) {
        std::printf("Failed to add active-vessel stream\n");
        status_display_set_krpc_status("ERROR");
        return false;
    }
    return true;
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
            const std::uint32_t remaining_ms =
                session_state.backoff_remaining_ms(now_ms);
            if (remaining_ms != 0) {
                sleep_ms(remaining_ms < 10 ? remaining_ms : 10);
                continue;
            }
            session_state.begin_connecting();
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
        kcan::StreamRouter& stream_router = session.streams;
        kcan::FeatureHost feature_host;
        if (!add_session_streams(session, stream_operations)) {
            abort_tcp();
            session_state.on_subscribe_failed(
                to_ms_since_boot(get_absolute_time()));
            continue;
        }
        session_state.on_subscribe_complete();

        kcan::ResourceCatalog& resource_catalog = session.resource_catalog;
        std::uint64_t& maneuver_node_id = session.maneuver_node_id;
        bool& sas_active = session.sas_active;
        bool& rcs_active = session.rcs_active;
        bool& has_target = session.has_target;

        while (true) {
            update_traffic_display(to_ms_since_boot(get_absolute_time()),
                                   last_traffic_update_ms);
            if (!wifi_link_is_up()) {
                ensure_wifi_connected();
                abort_tcp();
                std::printf("Wi-Fi link lost; reconnecting kRPC\n");
                status_display_set_krpc_status("OFFLINE");
                session_state.on_running_link_lost(
                    to_ms_since_boot(get_absolute_time()));
                break;
            }
            if (transport.is_closed()) {
                std::printf("kRPC link closed; reconnecting\n");
                status_display_set_krpc_status("OFFLINE");
                session_state.on_running_link_lost(
                    to_ms_since_boot(get_absolute_time()));
                break;
            }
            kcan::JoystickEvent joystick_event{};
            while (can_receive_joystick_event(joystick_event)) {
                apply_joystick_event(session, joystick_event);
            }

            CanControlEvent control_event{};
            while (can_receive_control_event(control_event)) {
                apply_control_event(session, control_event);
            }
            clear_stale_joystick_axes(session);

            std::vector<std::uint8_t> update;
            if (!receive_message_available(update)) {
                continue;
            }

            const std::uint8_t* stream_update = nullptr;
            std::size_t stream_update_length = 0;
            if (!parse_nested_field(update.data(), update.size(),
                                    3, stream_update,
                                    stream_update_length)) {
                continue;
            }

            std::size_t position = 0;
            while (position < stream_update_length) {
                std::uint64_t key = 0;
                if (!read_varint(stream_update, stream_update_length,
                                 position, key)) {
                    break;
                }
                const std::uint32_t field =
                    static_cast<std::uint32_t>(key >> 3);
                const std::uint32_t wire_type =
                    static_cast<std::uint32_t>(key & 7);
                if (field == 1 && wire_type == 2) {
                    const std::uint8_t* result = nullptr;
                    std::size_t result_length = 0;
                    if (!read_bytes_field(stream_update,
                                          stream_update_length,
                                          position, result,
                                          result_length)) {
                        break;
                    }

                    std::size_t result_position = 0;
                    std::uint64_t stream_id = 0;
                    std::vector<std::uint8_t> stream_value;
                    bool stream_is_null = false;
                    while (result_position < result_length) {
                        std::uint64_t result_key = 0;
                        if (!read_varint(result, result_length,
                                         result_position, result_key)) {
                            break;
                        }
                        const std::uint32_t result_field =
                            static_cast<std::uint32_t>(result_key >> 3);
                        const std::uint32_t result_wire =
                            static_cast<std::uint32_t>(result_key & 7);
                        if (result_field == 1 && result_wire == 0) {
                            read_varint(result, result_length,
                                        result_position, stream_id);
                        } else if (result_field == 2 && result_wire == 2) {
                            const std::uint8_t* procedure_result = nullptr;
                            std::size_t procedure_result_length = 0;
                            if (!read_bytes_field(
                                    result, result_length, result_position,
                                    procedure_result,
                                    procedure_result_length)) {
                                break;
                            }
                            std::size_t procedure_position = 0;
                            while (procedure_position <
                                   procedure_result_length) {
                                std::uint64_t procedure_key = 0;
                                if (!read_varint(
                                        procedure_result,
                                        procedure_result_length,
                                        procedure_position,
                                        procedure_key)) {
                                    break;
                                }
                                const std::uint32_t procedure_field =
                                    static_cast<std::uint32_t>(
                                        procedure_key >> 3);
                                const std::uint32_t procedure_wire =
                                    static_cast<std::uint32_t>(
                                        procedure_key & 7);
                                if (procedure_field == 2 &&
                                    procedure_wire == 2) {
                                    const std::uint8_t* bytes = nullptr;
                                    std::size_t bytes_length = 0;
                                    if (!read_bytes_field(
                                            procedure_result,
                                            procedure_result_length,
                                            procedure_position,
                                            bytes, bytes_length)) {
                                        break;
                                    }
                                    stream_value.assign(
                                        bytes, bytes + bytes_length);
                                } else if (procedure_field == 3 &&
                                           procedure_wire == 0) {
                                    std::uint64_t null_value = 0;
                                    read_varint(
                                        procedure_result,
                                        procedure_result_length,
                                        procedure_position, null_value);
                                    stream_is_null = null_value != 0;
                                } else if (!skip_field(
                                               procedure_result,
                                               procedure_result_length,
                                               procedure_position,
                                               procedure_wire)) {
                                    break;
                                }
                            }
                        } else if (!skip_field(
                                       result, result_length, result_position,
                                       result_wire)) {
                            break;
                        }
                    }

                    const kcan::FeatureKind navball_feature =
                        feature_host.route_navball(stream_id, session);
                    if (navball_feature != kcan::FeatureKind::Unknown) {
                        kcan::features::NavballStatusFeature navball_feature_handler;
                        const kcan::features::NavballStatusUpdate update =
                            navball_feature_handler.decode(
                                navball_feature, stream_value, stream_is_null);
                        if (update.valid) {
                            if (navball_feature == kcan::FeatureKind::NavballSAS) {
                                sas_active = update.active;
                            } else if (navball_feature ==
                                       kcan::FeatureKind::NavballRCS) {
                                rcs_active = update.active;
                            } else {
                                has_target = update.active;
                            }
                            session.set_navball_status(
                                sas_active, rcs_active, has_target);
                            can_set_navball_status(
                                {sas_active, rcs_active, has_target});
                        }
                        continue;
                    }
                    const kcan::FeatureKind resource_feature =
                        feature_host.route_resource(stream_id, session);
#ifdef KCAN_FEATURE_RESOURCE_STREAMS
                    if (resource_feature == kcan::FeatureKind::ResourceAmount ||
                        resource_feature == kcan::FeatureKind::ResourceCapacity) {
                        if (!session.should_process_flight_streams()) continue;
                        for (const ResourceStream& resource_stream :
                             resource_catalog.streams) {
                            if (stream_id != resource_stream.stream_id ||
                                resource_stream.resource_index >=
                                    resource_catalog.readings.size()) {
                                continue;
                            }
                            float resource_value = 0.0f;
                            if (!decode_float(stream_value, resource_value)) {
                                std::printf(
                                    "Received invalid vessel resource value\n");
                                break;
                            }
                            if (session.set_resource_value(
                                    resource_stream.resource_index,
                                    resource_stream.is_capacity,
                                    resource_value)) {
                                ResourceReading& reading =
                                    resource_catalog.readings[
                                        resource_stream.resource_index];
                                const kcan::ResourceValue value = {
                                    static_cast<std::uint16_t>(
                                        resource_stream.resource_index + 1),
                                    reading.amount,
                                    reading.capacity,
                                };
                                enqueue_can_message(
                                    can_publish_resource_value, value);
                            }
                            break;
                        }
                        continue;
                    }
#endif
                    const kcan::FeatureKind flight_feature =
                        feature_host.route_flight(stream_id, session);
#ifdef KCAN_FEATURE_FLIGHT_TELEMETRY
                    if (flight_feature == kcan::FeatureKind::FlightAltitude ||
                        flight_feature == kcan::FeatureKind::FlightSpeed ||
                        flight_feature == kcan::FeatureKind::FlightVerticalSpeed) {
                        if (stream_is_null || stream_value.empty()) continue;
                        if (flight_feature == kcan::FeatureKind::FlightAltitude &&
                            session.should_process_flight_streams()) {
                            const double altitude = decode_double(stream_value);
                            const double altitude_cm = altitude * 100.0;
                            if (altitude_cm >= 0.0 &&
                                altitude_cm <= 4294967295.0) {
                                can_set_flight_altitude(
                                    static_cast<std::uint32_t>(altitude_cm));
                            }
                        } else if (flight_feature == kcan::FeatureKind::FlightSpeed &&
                                   session.should_process_flight_streams()) {
                            const double speed = decode_double(stream_value);
                            const double speed_cm = speed * 100.0;
                            if (speed_cm >= 0.0 &&
                                speed_cm <= 4294967295.0) {
                                can_set_flight_speed(
                                    static_cast<std::uint32_t>(speed_cm));
                            }
                        } else if (flight_feature ==
                                   kcan::FeatureKind::FlightVerticalSpeed) {
                            const double speed =
                                decode_double(stream_value) * 100.0;
                            if (std::isfinite(speed) &&
                                speed >= std::numeric_limits<std::int32_t>::min() &&
                                speed <= std::numeric_limits<std::int32_t>::max()) {
                                can_set_flight_vertical_speed(
                                    static_cast<std::int32_t>(std::round(speed)));
                            }
                        }
                        continue;
                    }
#endif
#ifdef KCAN_FEATURE_MANEUVER_TELEMETRY
                    if (flight_feature == kcan::FeatureKind::ControlStage) {
                        if (stream_is_null || stream_value.empty()) continue;
                        const std::uint64_t stage = decode_u64(stream_value);
                        if (stage <= UINT8_MAX) {
                            can_set_current_stage(
                                static_cast<std::uint8_t>(stage));
                        }
                        continue;
                    }
#endif
#ifdef KCAN_FEATURE_MANEUVER_TELEMETRY
                    if (flight_feature == kcan::FeatureKind::ControlNodes) {
                        std::uint64_t new_node_id = 0;
                        if (!stream_is_null && !stream_value.empty() &&
                            !decode_first_object_id(stream_value, new_node_id)) {
                            std::printf("Received invalid maneuver node list\n");
                            continue;
                        }
                        if (session.set_maneuver_node(new_node_id)) {
                            if (!session.flight_streams.remove_feature(
                                    kcan::FeatureKind::ManeuverDeltaV,
                                    stream_operations)) {
                                std::printf(
                                    "Failed to replace maneuver delta-v stream\n");
                            }
                            maneuver_node_id = new_node_id;
                            can_set_maneuver_delta_v_cm_per_s(0);
                            if (maneuver_node_id != 0) {
                                std::uint64_t delta_v_stream =
                                    kcan::kInvalidStreamId;
                                if (!session.flight_streams.add(
                                        {kcan::FeatureKind::ManeuverDeltaV,
                                         kcan::StreamScope::Vessel,
                                         "SpaceCenter",
                                         "ManeuverNode_get_DeltaV",
                                         0.0f, false},
                                        {encode_object_argument(maneuver_node_id)},
                                        stream_operations, &delta_v_stream)) {
                                    std::printf(
                                        "Maneuver delta-v stream unavailable\n");
                                }
                            }
                        }
                        continue;
                    }
                    if (flight_feature == kcan::FeatureKind::ManeuverDeltaV) {
                        if (stream_is_null || stream_value.empty()) continue;
                        double delta_v = 0.0;
                        if (decode_vector_magnitude(stream_value, delta_v) &&
                            delta_v >= 0.0 &&
                            delta_v * 100.0 <= UINT32_MAX) {
                            can_set_maneuver_delta_v_cm_per_s(
                                static_cast<std::uint32_t>(
                                    std::round(delta_v * 100.0)));
                        } else {
                            std::printf("Received invalid maneuver delta-v\n");
                        }
                        continue;
                    }
#endif

                    switch (stream_router.route(stream_id)) {
                    case kcan::StreamKind::Scene:
                        if (stream_is_null || stream_value.empty()) break;
                    {
                        const std::uint32_t scene =
                            decode_enum(stream_value);
                        const kcan::SceneTransition transition =
                            session.update_scene(scene);
                        if (transition.changed) {
                            send_scene_change(scene);
                        }
                        if (transition.clear_vessel_streams) {
                            clear_vessel_streams(
                                session, stream_operations);
                            publish_empty_resource_catalog(
                                resource_catalog);
                        }
                        break;
                    }
                    case kcan::StreamKind::ActiveVessel:
                        if (stream_is_null || stream_value.empty() ||
                            !session.is_flight_scene()) {
                            break;
                        }
                    {
                        const std::uint64_t new_vessel_id =
                            decode_u64(stream_value);
                        if (session.update_active_vessel(new_vessel_id)) {
                            clear_vessel_streams(
                                session, stream_operations);
                            publish_empty_resource_catalog(
                                resource_catalog);
                            if (!configure_vessel(
                                    session, new_vessel_id,
                                    stream_operations, stream_manager)) {
                                std::printf(
                                   "Failed to add streams for active vessel\n");
                            }
                        }
                        break;
                    }
                    case kcan::StreamKind::Unknown:
                    default:
                        break;
                    }
                } else if (!skip_field(stream_update,
                                       stream_update_length,
                                       position, wire_type)) {
                    break;
                }
            }
        }
    }

}

void krpc_stream_task(const char* host, unsigned short port) {
    run_krpc_session_loop(host, port);
}
