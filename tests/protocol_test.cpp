/*
 * KCAN Controller CAN protocol tests.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "kcan/protocol.h"
#include "krpc/wire.h"
#include "krpc/messages.h"
#include "session/stream_operations.h"
#include "session/vessel_session.h"
#include "can/flight_state.h"
#include "can/can_tx.h"
#include "can/can_rx.h"
#include "can/can_event_hub.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace {

class FakeStreamOperations final : public kcan::StreamOperations {
public:
    /// Assigns the next fake stream ID when stream creation is enabled.
    bool add_stream(
        const char*, const char*,
        const std::vector<std::vector<std::uint8_t>>&,
        std::uint64_t& stream_id) override {
        if (!add_succeed) return false;
        stream_id = next_stream_id++;
        return true;
    }

    /// Records the removal and fails for the configured stream ID.
    bool remove_stream(std::uint64_t stream_id) override {
        removed_streams.push_back(stream_id);
        return stream_id != failed_stream_id;
    }

    /// Reports whether fake stream operations are enabled; ignores the rate.
    bool set_stream_rate(std::uint64_t, float) override {
        return add_succeed;
    }

    std::vector<std::uint64_t> removed_streams;
    std::uint64_t failed_stream_id = 0;
    bool add_succeed = false;
    std::uint64_t next_stream_id = 0;
};

}  // namespace

/// Runs host checks for CAN protocol, session helpers, and kRPC wire parsing.
int main() {
    assert(kcan::feature_metadata(kcan::FeatureKind::FlightAltitude).family ==
           kcan::FeatureFamily::FlightTelemetry);
    assert(kcan::feature_metadata(kcan::FeatureKind::FlightAltitude).registry ==
           kcan::FeatureRegistryKind::Flight);
    assert(kcan::feature_metadata(kcan::FeatureKind::NavballTargetDirection).telemetry_refresh);
    assert(!kcan::feature_metadata(kcan::FeatureKind::NavballTargetVessel).telemetry_refresh);
    assert(kcan::feature_metadata(kcan::FeatureKind::ReadoutGroundAltitude).family ==
           kcan::FeatureFamily::ReadoutTelemetry);
    {
        kcan::CanEventHub hub;
        kcan::JoystickEvent joystick = {
            kcan::Joystick::Rotation, 0.5f, -0.25f, 0.0f, 10,
        };
        assert(!hub.publish_joystick(joystick));
        hub.set_scene(kcan::Scene::Flight);
        assert(hub.scene_active());
        assert(hub.publish_joystick(joystick));
        kcan::JoystickEvent received_joystick = {};
        assert(hub.receive_joystick(received_joystick));
        assert(received_joystick.sequence == 10);
        assert(!hub.receive_joystick(received_joystick));

        kcan::ControlEvent button = {};
        button.type = kcan::ControlEventType::Button;
        button.payload.button = {
            42, kcan::ButtonState::Pressed, 65535,
        };
        assert(hub.publish_control(button));
        kcan::ControlEvent received_control = {};
        assert(hub.receive_control(received_control));
        assert(received_control.payload.button.button_id == 42);

        hub.set_scene(kcan::Scene::SpaceCenter);
        assert(!hub.scene_active());
        assert(!hub.publish_control(button));
    }
    {
        kcan::CanEventHub hub;
        hub.set_scene(kcan::Scene::Flight);
        kcan::ControlEvent button{};
        button.type = kcan::ControlEventType::Button;
        button.payload.button = {42, kcan::ButtonState::Pressed, 1};
        const kcan::JoystickEvent joystick{
            kcan::Joystick::Rotation, 1.0f, 0.0f, 0.0f, 1};
        for (int i = 0; i < 32; ++i) {
            assert(hub.publish_control(button));
        }
        assert(!hub.publish_control(button));
        assert(hub.publish_joystick(joystick));
        hub.set_scene(kcan::Scene::Flight);
        kcan::ControlEvent received{};
        assert(hub.receive_control(received));
        assert(received.payload.button.button_id == 42);
        hub.set_scene(kcan::Scene::SpaceCenter);
        hub.set_scene(kcan::Scene::Flight);
        kcan::JoystickEvent received_joystick{};
        assert(!hub.receive_control(received));
        assert(!hub.receive_joystick(received_joystick));
        assert(hub.publish_control(button));
        kcan::ControlEvent action{};
        action.type = kcan::ControlEventType::ActionGroup;
        action.payload.action_group = {10, kcan::ButtonState::Pressed, 2};
        assert(hub.publish_control(action));
        assert(hub.publish_joystick(joystick));
        hub.clear_scene_state();
        hub.set_scene(kcan::Scene::Flight);
        assert(!hub.receive_control(received));
        assert(!hub.receive_joystick(received_joystick));
        for (int i = 0; i < 32; ++i) {
            assert(hub.publish_control(button));
        }
        assert(!hub.publish_control(button));
        assert(hub.receive_control(received));
        assert(received.payload.button.sequence == 1);
    }
    {
        kcan::Frame frame = {};

        assert(kcan::encode_scene_status(
            {kcan::Scene::Flight}, frame));
        assert(kcan::dispatch_rx(frame).kind == kcan::RxKind::Unsupported);

        assert(kcan::encode_button_event(
            {42, kcan::ButtonState::Pressed, 65535}, frame));
        kcan::RxDispatch button =
            kcan::dispatch_rx(frame);
        assert(button.kind == kcan::RxKind::Button);
        assert(button.payload.button.button_id == 42);

        assert(kcan::encode_action_group_event(
            {250, kcan::ButtonState::Pressed, 0xBEEF}, frame));
        kcan::RxDispatch action =
            kcan::dispatch_rx(frame);
        assert(action.kind == kcan::RxKind::ActionGroup);
        assert(action.payload.action_group.group_id == 250);

        assert(kcan::encode_joystick_event(
            {kcan::Joystick::Translation, -1.0f, 0.5f, 0.0f, 0x1234},
            frame));
        kcan::RxDispatch joystick =
            kcan::dispatch_rx(frame);
        assert(joystick.kind == kcan::RxKind::Joystick);
        assert(joystick.payload.joystick.x == -1.0f);

        frame = {0x08010001U, 8, {}};
        assert(kcan::dispatch_rx(frame).kind == kcan::RxKind::Unsupported);

        assert(kcan::encode_snapshot_request(
            {kcan::SnapshotGroup::Navball}, frame));
        kcan::RxDispatch snapshot =
            kcan::dispatch_rx(frame);
        assert(snapshot.kind == kcan::RxKind::SnapshotRequest);
        assert(snapshot.payload.snapshot_request.group ==
               kcan::SnapshotGroup::Navball);

        frame = {};
        assert(kcan::dispatch_rx(frame).kind ==
               kcan::RxKind::Unsupported);
    }
    {
        kcan::Frame frame = {};
        kcan::QueuedTx scene =
            kcan::QueuedTx::scene_change(kcan::Scene::Flight);
        assert(kcan::encode_queued_tx(scene, frame));
        assert(frame.length == 1 && frame.data[0] == 1);

        kcan::QueuedTx invalid_scene =
            kcan::QueuedTx::scene_change(
                static_cast<kcan::Scene>(10));
        assert(!kcan::encode_queued_tx(invalid_scene, frame));

        kcan::QueuedTx catalog =
            kcan::QueuedTx::resource_catalog({0x1234, 2});
        assert(kcan::encode_queued_tx(catalog, frame));

        kcan::ResourceNameFragment name = {
            0x1234, 2, 8, 3, 3, {'F', 'u', 'e'},
        };
        kcan::QueuedTx name_tx =
            kcan::QueuedTx::resource_name(name);
        assert(kcan::encode_queued_tx(name_tx, frame));

        kcan::QueuedTx value =
            kcan::QueuedTx::resource_value({2, 15.0f, 20.0f});
        assert(kcan::encode_queued_tx(value, frame));

        kcan::QueuedTx invalid_value =
            kcan::QueuedTx::resource_value({0, 15.0f, 20.0f});
        assert(!kcan::encode_queued_tx(invalid_value, frame));
    }
    {
        kcan::FlightState state;
        state.set_altitude(123456, 1000);
        state.set_vertical_speed(-1234, 2500);
        state.set_maneuver_delta_v(12345, 2500);
        state.set_navball_status(
            {true, false, true}, kcan::NavballStatusField::Sas, 1000);
        state.set_navball_status(
            {true, false, true}, kcan::NavballStatusField::Rcs, 1200);
        state.set_navball_status(
            {true, false, true}, kcan::NavballStatusField::Target, 2500);
        state.set_stage(7, 2500);
        assert(state.set_navball_direction(
            kcan::kNavballProgradeSignalId, {3.0f, 4.0f, 0.0f}, 1000));
        assert(!state.set_navball_direction(
            99, {1.0f, 0.0f, 0.0f}, 1000));
        assert(!state.set_navball_direction(
            kcan::kNavballRetrogradeSignalId, {0.0f, 0.0f, 0.0f}, 1000));
        const kcan::FlightSnapshot snapshot = state.load(2500);
        assert(snapshot.altitude_cm == 123456);
        assert(snapshot.vertical_speed_cm_per_s == -1234);
        assert(snapshot.maneuver_delta_v_cm_per_s == 12345);
        assert(snapshot.navball_flags == 0x05);
        assert(snapshot.altitude_fresh);
        assert(snapshot.vertical_speed_fresh);
        assert(snapshot.maneuver_delta_v_fresh);
        assert(snapshot.stage_fresh);
        assert(snapshot.navball_status_fresh);
        assert(snapshot.stage == 7);
        assert(snapshot.navball_markers[0].available);
        assert(std::fabs(
            snapshot.navball_markers[0].direction.x - 0.6f) < 0.001f);
        assert(std::fabs(
            snapshot.navball_markers[0].direction.y - 0.8f) < 0.001f);
        const kcan::FlightSnapshot partially_stale = state.load(3000);
        assert(!partially_stale.altitude_fresh);
        assert(partially_stale.altitude_cm == 0);
        assert(!partially_stale.navball_status_fresh);
        assert(partially_stale.navball_flags == 0x04);
        assert(!partially_stale.navball_markers[0].available);
        assert(state.clear_navball_direction(
            kcan::kNavballProgradeSignalId));
        assert(!state.load(2500).navball_markers[0].available);
        state.clear();
        const kcan::FlightSnapshot cleared = state.load(3000);
        assert(cleared.altitude_cm == 0);
        assert(cleared.vertical_speed_cm_per_s == 0);
        assert(cleared.maneuver_delta_v_cm_per_s == 0);
        assert(cleared.navball_flags == 0);
        assert(cleared.stage == 0);
        for (const kcan::NavballMarkerSnapshot& marker :
             cleared.navball_markers) {
            assert(!marker.available);
        }
    }
    {
        kcan::FlightState state;
        const std::uint32_t update_ms =
            std::numeric_limits<std::uint32_t>::max() - 999;
        state.set_altitude(42, update_ms);
        assert(state.load(999).altitude_fresh);
        assert(!state.load(1000).altitude_fresh);
    }
    {
        kcan::VesselSession session;
        session.active_vessel_id = 42;
        session.maneuver_node_id = 7;
        session.flight_streams_added = true;
        session.sas_active = true;
        session.resource_catalog.resources_id = 99;
        session.control_bridge.control_object_id = 123;
        session.reset_vessel();
        assert(session.active_vessel_id == 0);
        assert(session.maneuver_node_id == 0);
        assert(!session.flight_streams_added);
        assert(!session.sas_active);
        assert(session.resource_catalog.resources_id == 0);
        assert(session.control_bridge.control_object_id == 0);
        const kcan::SceneTransition initial_flight =
            session.update_scene(static_cast<std::uint32_t>(
                kcan::Scene::Flight));
        assert(initial_flight.changed);
        assert(!initial_flight.clear_vessel_streams);
        const kcan::SceneTransition repeated_flight =
            session.update_scene(static_cast<std::uint32_t>(
                kcan::Scene::Flight));
        assert(!repeated_flight.changed);
        assert(!repeated_flight.clear_vessel_streams);
        assert(session.update_active_vessel(42));
        assert(!session.update_active_vessel(42));
        assert(session.update_active_vessel(43));
        assert(!session.update_active_vessel(43));
        assert(session.set_maneuver_node(7));
        assert(!session.set_maneuver_node(7));
        assert(!session.has_vessel_streams());
        assert(!session.should_process_flight_streams());
        session.flight_streams_added = true;
        assert(session.has_vessel_streams());
        assert(session.should_process_flight_streams());
        const kcan::SceneTransition leaving_flight =
            session.update_scene(static_cast<std::uint32_t>(
                kcan::Scene::SpaceCenter));
        assert(leaving_flight.changed);
        assert(leaving_flight.clear_vessel_streams);
        assert(!session.is_flight_scene());
        assert(!session.update_active_vessel(44));
        session.reset_vessel();
        const kcan::SceneTransition unchanged_scene =
            session.update_scene(static_cast<std::uint32_t>(
                kcan::Scene::SpaceCenter));
        assert(!unchanged_scene.changed);
        assert(!unchanged_scene.clear_vessel_streams);
        const kcan::SceneTransition entering_flight =
            session.update_scene(static_cast<std::uint32_t>(
                kcan::Scene::Flight));
        assert(entering_flight.changed);
        assert(!entering_flight.clear_vessel_streams);
        assert(session.update_active_vessel(44));
        session.resource_catalog.readings.assign(
            1, kcan::ResourceReading{0.0f, 0.0f, false, false});
        assert(!session.set_resource_value(0, false, 10.0f));
        assert(session.set_resource_value(0, true, 20.0f));
    }
    {
        kcan::VesselSession session;
        FakeStreamOperations operations;
        operations.add_succeed = true;
        operations.next_stream_id = 100;

        assert(!session.has_vessel_streams());
        assert(session.navball_streams.add(
            {kcan::FeatureKind::NavballProgradeDirection,
             "SpaceCenter", "Flight_direction", 0.0f},
            {}, operations));
        assert(session.has_vessel_streams());

        session.reset_vessel();
        assert(!session.has_vessel_streams());
        assert(session.readout_streams.add(
            {kcan::FeatureKind::ReadoutGroundAltitude,
             "SpaceCenter", "Flight_get_SurfaceAltitude", 0.0f},
            {}, operations));
        assert(session.has_vessel_streams());

        session.reset_vessel();
        assert(!session.has_vessel_streams());
        assert(session.resource_streams.add(
            {kcan::FeatureKind::ResourceAmount,
             "SpaceCenter", "Resources_Amount", 0.0f},
            {}, operations));
        assert(session.has_vessel_streams());

        session.reset_vessel();
        assert(!session.has_vessel_streams());
        assert(session.flight_streams.add(
            {kcan::FeatureKind::FlightAltitude,
             "SpaceCenter", "Flight_get_MeanAltitude", 0.0f},
            {}, operations));
        assert(session.has_vessel_streams());
    }
    {
        kcan::VesselSession session;
        session.resource_catalog.streams = {
            {12, 0, false},
            {13, 0, true},
        };
        session.active_vessel_id = 42;
        session.flight_streams_added = true;
        session.control_bridge.control_object_id = 84;

        FakeStreamOperations operations;
        operations.add_succeed = true;
        operations.next_stream_id = 12;
        assert(session.resource_streams.add(
            {kcan::FeatureKind::ResourceAmount,
             "SpaceCenter", "Resources_Amount", 1.0f},
            {}, operations));
        assert(session.resource_streams.add(
            {kcan::FeatureKind::ResourceCapacity,
             "SpaceCenter", "Resources_Max", 1.0f},
            {}, operations));
        operations.failed_stream_id = 13;
        assert(!session.remove_vessel_streams(operations));
        assert((operations.removed_streams ==
                std::vector<std::uint64_t>{12, 13}));
        assert(session.resource_catalog.streams.empty());
        assert(session.active_vessel_id == 0);
        assert(!session.flight_streams_added);
        assert(session.control_bridge.control_object_id == 0);
    }
    {
        std::vector<std::uint8_t> procedure_result;
        std::vector<std::uint8_t> value = {'O', 'K'};
        krpc::append_bytes(procedure_result, 2, value);

        krpc::ProcedureResult merged;
        assert(krpc::parse_procedure_result(
            procedure_result.data(), procedure_result.size(), merged));
        std::vector<std::uint8_t> null_field;
        krpc::append_u64_field(null_field, 3, 1);
        assert(krpc::parse_procedure_result(
            null_field.data(), null_field.size(), merged));
        assert(merged.result.value == value && merged.result.is_null);

        std::vector<std::uint8_t> rpc_response;
        krpc::append_bytes(rpc_response, 2, procedure_result);

        std::vector<std::uint8_t> response;
        krpc::append_bytes(response, 2, rpc_response);

        krpc::RpcResult parsed;
        assert(krpc::parse_rpc_result(response, parsed));
        assert(!parsed.is_null);
        assert(parsed.value == value);

        std::vector<std::uint8_t> batch_response;
        krpc::append_bytes(batch_response, 2, rpc_response);
        assert(krpc::parse_rpc_batch_result(batch_response, 1));
        assert(!krpc::parse_rpc_batch_result(batch_response, 2));

        response.push_back(0x80);
        krpc::RpcResult malformed;
        assert(!krpc::parse_rpc_result(response, malformed));
    }
    {
        std::vector<std::uint8_t> encoded_stream;
        std::uint64_t stream_id = 99;
        assert(krpc::decode_stream_id(encoded_stream, stream_id));
        assert(stream_id == 0);

        std::vector<std::uint8_t> empty_value;
        std::vector<std::uint8_t> procedure_result;
        krpc::append_bytes(procedure_result, 2, empty_value);
        std::vector<std::uint8_t> rpc_response;
        krpc::append_bytes(rpc_response, 2, procedure_result);
        std::vector<std::uint8_t> response;
        krpc::append_bytes(response, 2, rpc_response);
        krpc::RpcResult parsed_result;
        assert(krpc::parse_rpc_result(response, parsed_result));
        assert(!parsed_result.is_null);
        assert(krpc::decode_stream_id(
            parsed_result.value, stream_id));
        assert(stream_id == 0);

        krpc::append_u64_field(encoded_stream, 1, 42);
        assert(krpc::decode_stream_id(encoded_stream, stream_id));
        assert(stream_id == 42);

        const std::vector<std::uint8_t> legacy_stream_id = {0x43};
        assert(krpc::decode_stream_id(legacy_stream_id, stream_id));
        assert(stream_id == 67);

        encoded_stream.push_back(0x80);
        assert(!krpc::decode_stream_id(encoded_stream, stream_id));
    }

    {
        std::vector<std::uint8_t> nan_bytes;
        const double nan_value = std::numeric_limits<double>::quiet_NaN();
        std::uint64_t nan_bits = 0;
        std::memcpy(&nan_bits, &nan_value, sizeof(nan_bits));
        for (std::uint8_t i = 0; i < 8; ++i) {
            nan_bytes.push_back(
                static_cast<std::uint8_t>(nan_bits >> (i * 8)));
        }
        double decoded_nan = 0.0;
        assert(!krpc::decode_double(nan_bytes, decoded_nan));

        std::vector<std::uint8_t> inf_bytes;
        const float inf_value = std::numeric_limits<float>::infinity();
        std::uint32_t inf_bits = 0;
        std::memcpy(&inf_bits, &inf_value, sizeof(inf_bits));
        krpc::append_u32(inf_bytes, inf_bits);
        float decoded_inf = 0.0f;
        assert(!krpc::decode_float(inf_bytes, decoded_inf));
    }
    {
        std::vector<std::uint8_t> envelope;
        krpc::append_key(envelope, 2, 2);
        std::vector<std::uint8_t> response;
        krpc::append_u64_field(response, 3, 42);
        krpc::append_bytes(envelope, 2, response);

        std::uint64_t response_id = 0;
        assert(krpc::parse_response_id(response, response_id));
        assert(response_id == 42);

        std::vector<std::uint8_t> name;
        krpc::append_varint(name, 4);
        name.insert(name.end(), {'F', 'u', 'e', 'l'});
        std::vector<std::uint8_t> names;
        krpc::append_bytes(names, 1, name);
        std::vector<std::string> decoded_names;
        assert(krpc::parse_resource_names(names, decoded_names));
    }

    {
        std::vector<std::uint8_t> connection;
        krpc::append_u32_field(connection, 4, 2);
        std::vector<std::uint8_t> client_identifier(16, 1);
        krpc::append_bytes(connection, 3, client_identifier);
        std::vector<std::uint8_t> handshake;
        krpc::append_bytes(handshake, 5, connection);
        assert(krpc::parse_connection_response(handshake, 2));
        krpc::ConnectionResponseInfo successful_connection;
        assert(krpc::parse_connection_response_info(
            handshake, successful_connection));
        assert(!successful_connection.has_status);
        assert(successful_connection.status == 0);

        std::vector<std::uint8_t> rejected_connection;
        krpc::append_u32_field(rejected_connection, 1, 4);
        krpc::append_string(
            rejected_connection, 2, "wrong protocol version");
        krpc::append_u32_field(rejected_connection, 4, 3);
        handshake.clear();
        krpc::append_bytes(handshake, 5, rejected_connection);
        assert(!krpc::parse_connection_response(handshake, 2));
        krpc::ConnectionResponseInfo connection_info;
        assert(krpc::parse_connection_response_info(
            handshake, connection_info));
        assert(connection_info.status == 4);
        assert(connection_info.protocol_version == 3);
        assert(connection_info.message == "wrong protocol version");

        std::vector<std::uint8_t> status_only;
        krpc::append_u32_field(status_only, 1, 5);
        krpc::append_string(status_only, 2, "connection denied");
        handshake.clear();
        krpc::append_bytes(handshake, 5, status_only);
        assert(krpc::parse_connection_response_info(
            handshake, connection_info));
        assert(!connection_info.has_protocol_version);
        assert(connection_info.message == "connection denied");
        assert(!krpc::parse_connection_response(handshake, 2));

        std::vector<std::uint8_t> disconnect_message;
        krpc::append_u32_field(disconnect_message, 1, 4);
        krpc::append_string(
            disconnect_message, 2, "wrong protocol version");
        handshake.clear();
        krpc::append_bytes(handshake, 6, disconnect_message);
        krpc::DisconnectInfo disconnect;
        assert(krpc::parse_disconnect(handshake, disconnect));
        assert(disconnect.reason == 4);
        assert(disconnect.message == "wrong protocol version");
    }
    {
        std::vector<std::uint8_t> error;
        krpc::append_string(error, 1, "KRPC");
        krpc::append_string(error, 2, "InvalidArgumentException");
        krpc::append_string(error, 3, "bad stream procedure");
        krpc::append_string(error, 4, "stack");
        std::vector<std::uint8_t> rpc_response;
        krpc::append_bytes(rpc_response, 1, error);
        krpc::append_u64_field(rpc_response, 3, 5);
        std::vector<std::uint8_t> message;
        krpc::append_bytes(message, 2, rpc_response);
        krpc::RpcErrorInfo parsed_error;
        assert(krpc::parse_rpc_error(message, parsed_error));
        assert(parsed_error.service == "KRPC");
        assert(parsed_error.exception == "InvalidArgumentException");
        assert(parsed_error.description == "bad stream procedure");
        assert(parsed_error.stack_trace == "stack");

        std::vector<std::uint8_t> procedure_error;
        krpc::append_string(procedure_error, 1, "SpaceCenter");
        krpc::append_string(procedure_error, 2, "InvalidArgumentException");
        krpc::append_string(procedure_error, 3, "missing argument");
        std::vector<std::uint8_t> procedure_result;
        krpc::append_bytes(procedure_result, 1, procedure_error);
        std::vector<std::uint8_t> procedure_rpc_response;
        krpc::append_bytes(
            procedure_rpc_response, 2, procedure_result);
        krpc::append_u64_field(procedure_rpc_response, 3, 5);
        std::vector<std::uint8_t> procedure_response;
        krpc::append_bytes(
            procedure_response, 2, procedure_rpc_response);
        assert(krpc::parse_rpc_error(
            procedure_response, parsed_error));
        assert(parsed_error.service == "SpaceCenter");
        assert(parsed_error.exception == "InvalidArgumentException");
        assert(parsed_error.description == "missing argument");
    }

    {
        std::vector<std::uint8_t> rpc_response;
        krpc::append_bytes(rpc_response, 2, {});
        std::vector<std::uint8_t> response;
        krpc::append_bytes(response, 2, rpc_response);
        krpc::RpcResult result;
        assert(krpc::parse_rpc_result(response, result));
        assert(result.value.empty() && !result.is_null);
    }
    {
        std::uint64_t decoded = 0;
        const std::vector<std::uint8_t> overflow{
            0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x02};
        assert(!krpc::decode_u64(overflow, decoded));
        assert(!krpc::decode_u64({1, 0}, decoded));
    }
    {
        std::vector<std::uint8_t> fixed;
        for (std::size_t i = 0; i < 3; ++i) {
            std::uint64_t bits = 0;
            if (i == 0) {
                double value = 3.0;
                std::memcpy(&bits, &value, sizeof(bits));
            } else if (i == 1) {
                double value = 4.0;
                std::memcpy(&bits, &value, sizeof(bits));
            } else {
                double value = 0.0;
                std::memcpy(&bits, &value, sizeof(bits));
            }
            std::vector<std::uint8_t> component;
            for (std::uint8_t byte = 0; byte < 8; ++byte)
                component.push_back(static_cast<std::uint8_t>(bits >> (byte * 8)));
            krpc::append_bytes(fixed, 1, component);
        }
        double magnitude = 0.0;
        assert(krpc::decode_vector_magnitude(fixed, magnitude));
        assert(std::fabs(magnitude - 5.0) < 0.0001);
        fixed.pop_back();
        assert(!krpc::decode_vector_magnitude(fixed, magnitude));

        std::vector<std::uint8_t> floating;
        std::uint32_t bits = 0;
        float value = -12.5f;
        std::memcpy(&bits, &value, sizeof(bits));
        krpc::append_u32(floating, bits);
        float decoded = 0.0f;
        assert(krpc::decode_float(floating, decoded));
        assert(decoded == value);
    }
    {
        std::vector<std::uint8_t> wire;
        krpc::append_varint(wire, 300);
        assert(wire.size() == 2);
        assert(wire[0] == 0xAC && wire[1] == 0x02);

        std::size_t position = 0;
        std::uint64_t decoded = 0;
        assert(krpc::read_varint(wire.data(), wire.size(),
                                 position, decoded));
        assert(decoded == 300);
        assert(position == wire.size());

        const std::uint8_t truncated[] = {0x80};
        position = 0;
        assert(!krpc::read_varint(truncated, 1, position, decoded));

        wire.clear();
        krpc::append_string(wire, 2, "KCAN");
        krpc::append_u32_field(wire, 4, 2);

        krpc::FieldReader reader(wire.data(), wire.size());
        std::uint32_t field = 0;
        std::uint32_t wire_type = 0;
        assert(reader.next(field, wire_type));
        assert(field == 2 && wire_type == 2);
        const std::uint8_t* bytes = nullptr;
        std::size_t bytes_length = 0;
        assert(reader.read_bytes(bytes, bytes_length));
        assert(bytes_length == 4);
        assert(std::memcmp(bytes, "KCAN", 4) == 0);
        assert(reader.next(field, wire_type));
        assert(field == 4 && wire_type == 0);
        std::uint64_t value = 0;
        assert(reader.read_varint(value));
        assert(value == 2);
        assert(reader.done());
    }

    kcan::Frame frame = {};
    kcan::Identifier identifier = {};

    const kcan::NavballStatus navball_status = {true, false, true};
    assert(kcan::encode_navball_status(navball_status, frame));
    assert(frame.length == 1 && frame.data[0] == 0x05);
    kcan::NavballStatus decoded_status = {};
    assert(kcan::decode_navball_status(frame, decoded_status));
    assert(decoded_status.sas_active);
    assert(!decoded_status.rcs_active);
    assert(decoded_status.has_target);
    frame.data[0] |= 0x80;
    assert(!kcan::decode_navball_status(frame, decoded_status));

    const kcan::NavballFlightReadout flight_readout = {123456789, -12345};
    assert(kcan::encode_navball_flight_readout(flight_readout, frame));
    kcan::NavballFlightReadout decoded_flight_readout = {};
    assert(kcan::decode_navball_flight_readout(frame,
                                               decoded_flight_readout));
    assert(decoded_flight_readout.altitude_cm ==
           flight_readout.altitude_cm);
    assert(decoded_flight_readout.vertical_speed_cm_per_s ==
           flight_readout.vertical_speed_cm_per_s);

    const kcan::NavballManeuverDeltaV maneuver_delta_v = {1234.5f};
    assert(kcan::encode_navball_maneuver_delta_v(maneuver_delta_v, frame));
    kcan::NavballManeuverDeltaV decoded_delta_v = {};
    assert(kcan::decode_navball_maneuver_delta_v(frame, decoded_delta_v));
    assert(std::fabs(decoded_delta_v.delta_v_m_per_s -
                     maneuver_delta_v.delta_v_m_per_s) < 0.001f);
    assert(!kcan::encode_navball_maneuver_delta_v({-1.0f}, frame));

    const kcan::NavballStage stage = {7};
    assert(kcan::encode_navball_stage(stage, frame));
    kcan::NavballStage decoded_stage = {};
    assert(kcan::decode_navball_stage(frame, decoded_stage));
    assert(decoded_stage.current_stage == stage.current_stage);

    const kcan::NormalizedVector3 vector = {3.0f, 4.0f, 0.0f};
    assert(kcan::encode_vector3(kcan::kNavballProgradeSignalId, vector, frame));
    assert(frame.length == 6);
    kcan::NormalizedVector3 decoded_vector = {};
    std::uint16_t signal_id = 0;
    assert(kcan::decode_vector3(frame, signal_id, decoded_vector));
    assert(signal_id == kcan::kNavballProgradeSignalId);
    assert(std::fabs(decoded_vector.x - 0.6f) < 0.0001f);
    assert(std::fabs(decoded_vector.y - 0.8f) < 0.0001f);
    assert(std::fabs(decoded_vector.z) < 0.0001f);
    const kcan::NormalizedVector3 zero_vector = {0.0f, 0.0f, 0.0f};
    assert(!kcan::encode_vector3(1, zero_vector, frame));

    const kcan::UnitQuaternion quaternion = {1.0f, 1.0f, 1.0f, 1.0f};
    assert(kcan::encode_quaternion(kcan::kNavballVesselAttitudeSignalId,
                                   quaternion, frame));
    assert(frame.length == 8);
    for (std::uint8_t i = 0; i < frame.length; i += 2) {
        assert(frame.data[i] == 0x00 && frame.data[i + 1] == 0x40);
    }
    kcan::UnitQuaternion decoded_quaternion = {};
    assert(kcan::decode_quaternion(frame, signal_id, decoded_quaternion));
    assert(signal_id == kcan::kNavballVesselAttitudeSignalId);
    assert(std::fabs(decoded_quaternion.w - 0.5f) < 0.0001f);
    assert(std::fabs(decoded_quaternion.x - 0.5f) < 0.0001f);
    assert(std::fabs(decoded_quaternion.y - 0.5f) < 0.0001f);
    assert(std::fabs(decoded_quaternion.z - 0.5f) < 0.0001f);
    const kcan::UnitQuaternion zero_quaternion = {0.0f, 0.0f, 0.0f, 0.0f};
    assert(!kcan::encode_quaternion(1, zero_quaternion, frame));

    const kcan::ButtonEvent button = {
        42, kcan::ButtonState::Pressed, 65535,
    };
    assert(kcan::encode_button_event(button, frame));
    assert(frame.length == 3);
    kcan::ButtonEvent decoded_button = {};
    assert(kcan::decode_button_event(frame, decoded_button));
    assert(kcan::decode_identifier(frame.id, identifier));
    assert(identifier.signal_id == button.button_id);
    assert(decoded_button.button_id == button.button_id);
    assert(decoded_button.state == button.state);
    assert(decoded_button.sequence == button.sequence);
    frame.data[0] = 2;
    assert(!kcan::decode_button_event(frame, decoded_button));

    const kcan::ActionGroupEvent action_group = {
        250, kcan::ButtonState::Pressed, 0xBEEF,
    };
    assert(kcan::encode_action_group_event(action_group, frame));
    assert(frame.length == 3);
    assert(kcan::decode_identifier(frame.id, identifier));
    assert(identifier.type == kcan::MessageType::ActionGroupEvent);
    assert(identifier.signal_id == 250);
    kcan::ActionGroupEvent decoded_action_group = {};
    assert(kcan::decode_action_group_event(frame, decoded_action_group));
    assert(decoded_action_group.group_id == action_group.group_id);
    assert(decoded_action_group.state == action_group.state);
    assert(decoded_action_group.sequence == action_group.sequence);
    assert(kcan::encode_action_group_event(
        {0, kcan::ButtonState::Released, 0}, frame));
    assert(kcan::decode_action_group_event(frame, decoded_action_group));
    assert(decoded_action_group.group_id == 0);
    assert(!kcan::encode_action_group_event(
        {251, kcan::ButtonState::Pressed, 0}, frame));
    frame.data[0] = 2;
    assert(!kcan::decode_action_group_event(frame, decoded_action_group));

    const kcan::JoystickEvent joystick = {
        kcan::Joystick::Translation, -1.0f, 0.5f, 0.0f, 0x1234,
    };
    assert(kcan::encode_joystick_event(joystick, frame));
    assert(frame.length == 8);
    assert(kcan::decode_identifier(frame.id, identifier));
    assert(identifier.type == kcan::MessageType::JoystickEvent);
    assert(identifier.signal_id ==
           static_cast<std::uint16_t>(kcan::Joystick::Translation));
    kcan::JoystickEvent decoded_joystick = {};
    assert(kcan::decode_joystick_event(frame, decoded_joystick));
    assert(decoded_joystick.joystick == joystick.joystick);
    assert(std::fabs(decoded_joystick.x - joystick.x) < 0.0001f);
    assert(std::fabs(decoded_joystick.y - joystick.y) < 0.0001f);
    assert(std::fabs(decoded_joystick.z - joystick.z) < 0.0001f);
    assert(decoded_joystick.sequence == joystick.sequence);
    assert(!kcan::encode_joystick_event(
        {static_cast<kcan::Joystick>(2), 0.0f, 0.0f, 0.0f, 0}, frame));
    assert(!kcan::encode_joystick_event(
        {kcan::Joystick::Rotation, 1.01f, 0.0f, 0.0f, 0}, frame));
    assert(!kcan::encode_joystick_event(
        {kcan::Joystick::Rotation, std::nanf(""), 0.0f, 0.0f, 0}, frame));
    assert(kcan::encode_joystick_event(
        {kcan::Joystick::Rotation, 0.0f, 0.0f, 0.0f, 1}, frame));
    frame.id = (frame.id & 0x1FFF0000UL) | 2;
    assert(!kcan::decode_joystick_event(frame, decoded_joystick));
    assert(kcan::encode_joystick_event(
        {kcan::Joystick::Rotation, 0.0f, 0.0f, 0.0f, 1}, frame));
    frame.length = 7;
    assert(!kcan::decode_joystick_event(frame, decoded_joystick));

    const kcan::EncoderEvent encoder = {3, -32768, 0x1234};
    assert(kcan::encode_encoder_event(encoder, frame));
    assert(frame.length == 4);
    assert(frame.data[0] == 0x00 && frame.data[1] == 0x80);
    kcan::EncoderEvent decoded_encoder = {};
    assert(kcan::decode_encoder_event(frame, decoded_encoder));
    assert(kcan::decode_identifier(frame.id, identifier));
    assert(identifier.signal_id == encoder.encoder_id);
    assert(decoded_encoder.encoder_id == encoder.encoder_id);
    assert(decoded_encoder.delta == encoder.delta);
    assert(decoded_encoder.sequence == encoder.sequence);

    const kcan::SceneStatus flight_scene = {kcan::Scene::Flight};
    assert(kcan::encode_scene_status(flight_scene, frame));
    assert(frame.length == 1);
    assert(frame.data[0] == 1);
    kcan::SceneStatus decoded_scene = {};
    assert(kcan::decode_scene_status(frame, decoded_scene));
    assert(kcan::is_flight_scene(decoded_scene.scene));
    assert(kcan::decode_identifier(frame.id, identifier));
    assert(identifier.priority ==
           static_cast<std::uint8_t>(kcan::Priority::Telemetry));
    assert(identifier.type == kcan::MessageType::Telemetry);
    assert(identifier.signal_id == kcan::kSceneStatusSignalId);

    frame.data[0] = 10;
    assert(!kcan::decode_scene_status(frame, decoded_scene));
    const kcan::SceneStatus invalid_scene = {
        static_cast<kcan::Scene>(10),
    };
    assert(!kcan::encode_scene_status(invalid_scene, frame));

    const kcan::ResourceCatalogBegin catalog = {0x1234, 2};
    assert(kcan::encode_resource_catalog_begin(catalog, frame));
    assert(frame.length == 5 && frame.data[0] == 0);
    kcan::ResourceCatalogBegin decoded_catalog = {};
    assert(kcan::decode_resource_catalog_begin(frame, decoded_catalog));
    assert(decoded_catalog.generation == catalog.generation);
    assert(decoded_catalog.resource_count == catalog.resource_count);

    const kcan::ResourceNameFragment name_fragment = {
        0x1234, 2, 8, 3, 3, {'F', 'u', 'e'},
    };
    assert(kcan::encode_resource_name_fragment(name_fragment, frame));
    assert(frame.length == 8);
    kcan::ResourceNameFragment decoded_fragment = {};
    assert(kcan::decode_resource_name_fragment(frame, decoded_fragment));
    assert(decoded_fragment.generation == name_fragment.generation);
    assert(decoded_fragment.resource_id == name_fragment.resource_id);
    assert(decoded_fragment.total_length == name_fragment.total_length);
    assert(decoded_fragment.offset == name_fragment.offset);
    assert(decoded_fragment.length == name_fragment.length);
    assert(decoded_fragment.bytes[0] == 'F');
    assert(decoded_fragment.bytes[1] == 'u');
    assert(decoded_fragment.bytes[2] == 'e');
    frame.data[4] = 7;
    assert(!kcan::decode_resource_name_fragment(frame, decoded_fragment));
    const kcan::ResourceNameFragment invalid_fragment = {
        1, 0, 3, 0, 1, {'x', 0, 0},
    };
    assert(!kcan::encode_resource_name_fragment(invalid_fragment, frame));

    const kcan::ResourceValue resource_value = {2, 123.5f, 250.0f};
    assert(kcan::encode_resource_value(resource_value, frame));
    assert(frame.length == 8);
    assert(frame.data[0] == 0x00 && frame.data[1] == 0x00 &&
           frame.data[2] == 0xF7 && frame.data[3] == 0x42);
    kcan::ResourceValue decoded_resource_value = {};
    assert(kcan::decode_resource_value(frame, decoded_resource_value));
    assert(decoded_resource_value.resource_id == resource_value.resource_id);
    assert(decoded_resource_value.amount == resource_value.amount);
    assert(decoded_resource_value.capacity == resource_value.capacity);
    frame.data[0] = 0x00;
    frame.data[1] = 0x00;
    frame.data[2] = 0xC0;
    frame.data[3] = 0x7F;
    assert(!kcan::decode_resource_value(frame, decoded_resource_value));
    assert(!kcan::encode_resource_value(
        {0, 1.0f, 2.0f}, frame));
    assert(!kcan::encode_resource_value(
        {1, std::nanf(""), 2.0f}, frame));

    assert(kcan::encode_navball_flight_readout(flight_readout, frame));
    frame.length = 7;
    assert(!kcan::decode_navball_flight_readout(frame, decoded_flight_readout));
    frame.length = 8;
    frame.id = 0x20000000UL;
    assert(!kcan::decode_navball_flight_readout(frame, decoded_flight_readout));
    std::uint32_t invalid_id = 0;
    assert(!kcan::make_identifier(
        32, kcan::MessageType::Telemetry, 1, invalid_id));
    assert(!kcan::make_identifier(
        1, static_cast<kcan::MessageType>(12), 1, invalid_id));
    assert(kcan::make_identifier(
        1, kcan::MessageType::SnapshotRequest, 1, invalid_id));
    assert(kcan::make_identifier(
        1, kcan::MessageType::JoystickEvent, 1, invalid_id));
    assert(kcan::make_identifier(
        31, kcan::MessageType::EncoderEvent, 0xBEEF, invalid_id));
    assert(kcan::decode_identifier(invalid_id, identifier));
    assert(identifier.priority == 31);
    assert(identifier.signal_id == 0xBEEF);
    return 0;
}
