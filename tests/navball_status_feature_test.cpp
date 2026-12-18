/*
 * Host tests for the navball-status kRPC feature.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/navball_status.h"
#include "features/navball_direction.h"
#include "features/resource_stream.h"
#include "features/readout_telemetry.h"
#include "features/maneuver.h"
#include "session/feature_host.h"
#include "session/stream_update_processor.h"

#include "krpc/messages.h"
#include "krpc/wire.h"
#include "can_controller.h"
#include "can/flight_state.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

std::vector<std::pair<std::uint16_t, kcan::NormalizedVector3>>
    captured_directions;
kcan::FlightState captured_flight_state;
std::uint32_t captured_now_ms = 0;
std::size_t published_target_status_count = 0;
std::size_t captured_attitudes = 0;
kcan::UnitQuaternion captured_attitude{};

namespace {

class FakeStreamOperations final : public kcan::StreamOperations {
public:
    /// Records a stream and assigns an ID, unless its procedure is set to fail once.
    bool add_stream(
        const char* service, const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments,
        std::uint64_t& stream_id) override {
        if (failed_procedure == procedure) {
            failed_procedure.clear();
            return false;
        }
        added.emplace_back(service, procedure);
        argument_counts.push_back(arguments.size());
        arguments_by_stream.push_back(arguments);
        stream_id = next_stream_id++;
        return true;
    }

    /// Records a stream removal and reports success.
    bool remove_stream(std::uint64_t stream_id) override {
        removed.push_back(stream_id);
        return true;
    }

    /// Accepts any requested rate without recording it.
    bool set_stream_rate(std::uint64_t, float) override {
        return true;
    }

    std::uint64_t next_stream_id = 200;
    std::string failed_procedure;
    std::vector<std::pair<std::string, std::string>> added;
    std::vector<std::size_t> argument_counts;
    std::vector<std::vector<std::vector<std::uint8_t>>> arguments_by_stream;
    std::vector<std::uint64_t> removed;
};

class FakeUpdateHooks final : public kcan::StreamUpdateHooks {
public:
    /// Records the published scene and reports success.
    bool publish_scene_change(std::uint32_t scene) override {
        published_scenes.push_back(scene);
        return true;
    }

    /// Counts the clear and removes vessel streams, asserting successful removal.
    void clear_vessel_streams(
        kcan::VesselSession& session,
        kcan::StreamOperations& operations) override {
        ++clear_count;
        assert(session.remove_vessel_streams(operations));
    }

    /// Records the vessel and marks its flight streams configured.
    bool configure_vessel(
        kcan::VesselSession& session,
        std::uint64_t vessel_id,
        kcan::StreamOperations&) override {
        configured_vessels.push_back(vessel_id);
        if (!configure_succeed) {
            session.active_vessel_id = 0;
            return false;
        }
        session.active_vessel_id = vessel_id;
        session.flight_streams_added = true;
        return true;
    }

    /// Records the invalidated feature and clears captured altitude or speed.
    void invalidate_feature(kcan::FeatureKind feature,
                            kcan::VesselSession&,
                            kcan::StreamOperations&) override {
        invalidated.push_back(feature);
        if (feature == kcan::FeatureKind::FlightAltitude) {
            captured_flight_state.clear_altitude();
            captured_flight_state.clear_readout(kcan::ReadoutValue::SeaLevelAltitude);
        } else if (feature == kcan::FeatureKind::FlightVerticalSpeed) {
            captured_flight_state.clear_vertical_speed();
        }
    }

    std::vector<std::uint32_t> published_scenes;
    std::vector<std::uint64_t> configured_vessels;
    std::size_t clear_count = 0;
    std::vector<kcan::FeatureKind> invalidated;
    bool configure_succeed = true;
};

/// Encodes one stream value in an update envelope.
std::vector<std::uint8_t> make_stream_update(
    std::uint64_t stream_id, const std::vector<std::uint8_t>& value) {
    std::vector<std::uint8_t> procedure_result;
    krpc::append_bytes(procedure_result, 2, value);

    std::vector<std::uint8_t> result;
    krpc::append_u64_field(result, 1, stream_id);
    krpc::append_bytes(result, 2, procedure_result);

    std::vector<std::uint8_t> stream_update;
    krpc::append_bytes(stream_update, 1, result);

    std::vector<std::uint8_t> update;
    krpc::append_bytes(update, 3, stream_update);
    return update;
}

void test_attitude_stream_wire_format() {
    kcan::VesselSession session;
    session.last_scene = static_cast<std::uint32_t>(kcan::Scene::Flight);
    session.flight_streams_added = true;
    kcan::FeatureHost host;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;
    assert(session.navball_streams.add(
        {kcan::FeatureKind::NavballAttitude, "SpaceCenter",
         "Vessel_Rotation", 0.0f}, {}, operations));
    std::vector<std::uint8_t> value;
    const double components[] = {0.0, 0.0, 0.0, 1.0};
    for (double component : components) {
        std::vector<std::uint8_t> bytes(sizeof(component));
        std::memcpy(bytes.data(), &component, sizeof(component));
        krpc::append_bytes(value, 1, bytes);
    }
    captured_attitudes = 0;
    assert(kcan::process_stream_update(
        make_stream_update(200, value), session, operations, host, hooks));
    assert(captured_attitudes == 1);
    assert(captured_attitude.w == 1.0f && captured_attitude.x == 0.0f &&
           captured_attitude.y == 0.0f && captured_attitude.z == 0.0f);
    assert(hooks.invalidated.empty());

    value = {};
    const double nonidentity[] = {1.0, 2.0, 3.0, 4.0};
    for (double component : nonidentity) {
        std::vector<std::uint8_t> bytes(sizeof(component));
        std::memcpy(bytes.data(), &component, sizeof(component));
        krpc::append_bytes(value, 1, bytes);
    }
    assert(kcan::process_stream_update(
        make_stream_update(200, value), session, operations, host, hooks));
    assert(captured_attitudes == 2);
    assert(std::fabs(captured_attitude.x - 1.0f / std::sqrt(30.0f)) < 0.0001f);
    assert(std::fabs(captured_attitude.w - 4.0f / std::sqrt(30.0f)) < 0.0001f);
    value.pop_back();
    assert(kcan::process_stream_update(
        make_stream_update(200, value), session, operations, host, hooks));
    assert(captured_attitudes == 2);
    assert(hooks.invalidated.back() == kcan::FeatureKind::NavballAttitude);
}

/// Checks that an error on the scene stream fails update processing.
void test_stream_error() {
    kcan::VesselSession session;

    kcan::FeatureHost host;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;
    assert(session.session_streams.add(
        {kcan::FeatureKind::Scene, "KRPC", "get_GameScene", 0.0f},
        {}, operations));

    std::vector<std::uint8_t> error;
    krpc::append_string(error, 1, "KRPC");
    krpc::append_string(error, 2, "InvalidOperationException");
    krpc::append_string(error, 3, "stream ended");
    std::vector<std::uint8_t> procedure_result;
    krpc::append_bytes(procedure_result, 1, error);
    std::vector<std::uint8_t> result;
    krpc::append_u64_field(result, 1, 200);
    krpc::append_bytes(result, 2, procedure_result);
    std::vector<std::uint8_t> stream_update;
    krpc::append_bytes(stream_update, 1, result);
    std::vector<std::uint8_t> update;
    krpc::append_bytes(update, 3, stream_update);
    assert(!kcan::process_stream_update(
        update, session, operations, host, hooks));
    assert(hooks.published_scenes.empty());
}

/// Checks maneuver-node error handling, refresh recovery, and a later time error.
void test_node_stream_error_and_poll_recovery() {
    kcan::VesselSession session;
    session.last_scene = static_cast<std::uint32_t>(kcan::Scene::Flight);
    session.flight_streams_added = true;

    kcan::FeatureHost host;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;
    kcan::features::ManeuverFeature feature;
    assert(feature.configure(42, session, operations));
    const auto nodes = session.flight_streams.find(kcan::FeatureKind::ControlNodes);
    std::vector<std::uint8_t> node_list;
    krpc::append_bytes(node_list, 1, std::vector<std::uint8_t>{21});
    assert(kcan::process_stream_update(
        make_stream_update(nodes, node_list), session, operations,
        host, hooks));
    assert(session.maneuver_node_id == 21);
    const auto time_stream =
        session.flight_streams.find(kcan::FeatureKind::ReadoutManeuverTime);
    assert(time_stream != kcan::kInvalidStreamId);
    const double negative_time = -12.5;
    std::vector<std::uint8_t> time_bytes(sizeof(negative_time));
    std::memcpy(time_bytes.data(), &negative_time, sizeof(negative_time));
    captured_flight_state.clear();
    captured_now_ms = 100;
    assert(kcan::process_stream_update(
        make_stream_update(time_stream, time_bytes), session, operations,
        host, hooks));
    const auto time_index = static_cast<std::size_t>(kcan::ReadoutValue::ManeuverTime);
    assert(captured_flight_state.load(100).readout[time_index].measurement == -12.5);

    std::vector<std::uint8_t> error;
    krpc::append_string(error, 1, "SpaceCenter");
    krpc::append_string(error, 2, "InvalidOperationException");
    krpc::append_string(error, 3, "Maneuver node editing is not available. Either the vessel is in a situation where maneuver nodes cannot be used, or the tracking station has not been upgraded to support them.");
    std::vector<std::uint8_t> procedure_result;
    krpc::append_bytes(procedure_result, 1, error);
    std::vector<std::uint8_t> result;
    krpc::append_u64_field(result, 1, nodes);
    krpc::append_bytes(result, 2, procedure_result);
    std::vector<std::uint8_t> update_content;
    krpc::append_bytes(update_content, 1, result);
    std::vector<std::uint8_t> update;
    krpc::append_bytes(update, 3, update_content);
    assert(kcan::process_stream_update(
        update, session, operations, host, hooks));
    assert(session.maneuver_node_id == 0);
    assert(session.maneuver_nodes_unavailable);
    assert(!captured_flight_state.load(100).readout[time_index].available);
    assert(session.flight_streams.find(kcan::FeatureKind::ReadoutManeuverTime) ==
           kcan::kInvalidStreamId);

    const auto bindings = kcan::telemetry_refresh_bindings(session);
    assert(bindings.size() == 2);
    std::vector<std::uint8_t> rpc;
    for (const auto& binding : bindings) {
        std::vector<std::uint8_t> success;
        if (binding.spec.feature == kcan::FeatureKind::ControlStage) {
            krpc::append_bytes(success, 2, std::vector<std::uint8_t>{0});
        } else {
            assert(binding.spec.feature == kcan::FeatureKind::ControlNodes);
            std::vector<std::uint8_t> recovered;
            krpc::append_bytes(recovered, 1, std::vector<std::uint8_t>{22});
            krpc::append_bytes(success, 2, recovered);
        }
        krpc::append_bytes(rpc, 2, success);
    }
    std::vector<std::uint8_t> response;
    krpc::append_bytes(response, 2, rpc);
    assert(kcan::process_telemetry_refresh(
        response, bindings, session, operations, host, hooks));
    assert(session.maneuver_node_id == 22);
    assert(!session.maneuver_nodes_unavailable);
}

/// Checks that scene and active-vessel results in one update are both dispatched.
void test_multiple_stream_results() {
    kcan::VesselSession session;

    kcan::FeatureHost host;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;
    assert(session.session_streams.add(
        {kcan::FeatureKind::Scene, "KRPC", "get_GameScene", 0.0f},
        {}, operations));
    assert(session.session_streams.add(
        {kcan::FeatureKind::ActiveVessel, "SpaceCenter",
         "get_ActiveVessel", 0.0f}, {}, operations));
    const auto scene = make_stream_update(200, {2});
    const auto vessel = make_stream_update(201, {42});
    const std::uint8_t* bytes = nullptr;
    std::size_t length = 0;
    std::vector<std::uint8_t> batch;
    assert(krpc::find_nested_field(scene, 3, bytes, length));
    batch.insert(batch.end(), bytes, bytes + length);
    assert(krpc::find_nested_field(vessel, 3, bytes, length));
    batch.insert(batch.end(), bytes, bytes + length);
    std::vector<std::uint8_t> update;
    krpc::append_bytes(update, 3, batch);
    assert(kcan::process_stream_update(
        update, session, operations, host, hooks));
    assert(session.is_flight_scene());
    assert(session.active_vessel_id == 42);
}

/// Checks refresh dispatch, invalidation, recovery, malformed results, and stale bindings.
void test_telemetry_refresh() {
    kcan::VesselSession session;
    session.last_scene = static_cast<std::uint32_t>(kcan::Scene::Flight);
    session.flight_streams_added = true;
    kcan::FeatureHost host;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;
    assert(session.flight_streams.add(
        {kcan::FeatureKind::FlightAltitude, "SpaceCenter",
         "Flight_get_MeanAltitude", 0.0f},
        {{42}}, operations));
    assert(session.flight_streams.add(
        {kcan::FeatureKind::FlightVerticalSpeed, "SpaceCenter",
         "Flight_get_VerticalSpeed", 0.0f},
        {{43}}, operations));
    assert(session.flight_streams.add(
        {kcan::FeatureKind::Unknown, "SpaceCenter", "unused", 0.0f},
        {{44}}, operations));
    const auto bindings = kcan::telemetry_refresh_bindings(session);
    assert(bindings.size() == 2);
    assert(bindings[0].arguments == std::vector<std::vector<std::uint8_t>>{{42}});

    /// Encodes the host representation of a double for a test result.
    auto number_value = [](double number) {
        std::vector<std::uint8_t> bytes(sizeof(number));
        std::memcpy(bytes.data(), &number, sizeof(number));
        return bytes;
    };
    /// Wraps a double value as an encoded procedure result.
    auto procedure_value = [&](double number) {
        std::vector<std::uint8_t> result;
        krpc::append_bytes(result, 2, number_value(number));
        return result;
    };
    /// Builds a response containing the supplied altitude and a fixed vertical speed.
    auto response_with = [&](const std::vector<std::uint8_t>& altitude) {
        std::vector<std::uint8_t> rpc;
        krpc::append_bytes(rpc, 2, altitude);
        krpc::append_bytes(rpc, 2, procedure_value(5.0));
        std::vector<std::uint8_t> response;
        krpc::append_bytes(response, 2, rpc);
        return response;
    };
    const auto response = response_with(procedure_value(100.0));
    captured_flight_state.clear();
    captured_now_ms = 100;
    assert(kcan::process_telemetry_refresh(
        response, bindings, session, operations, host, hooks));
    captured_now_ms = 1600;
    assert(kcan::process_telemetry_refresh(
        response, bindings, session, operations, host, hooks));
    const auto fresh = captured_flight_state.load(3000);
    assert(fresh.altitude_fresh && fresh.vertical_speed_fresh);
    assert(fresh.altitude_cm == 10000 && fresh.vertical_speed_cm_per_s == 500);
    const auto altitude_index = static_cast<std::size_t>(
        kcan::ReadoutValue::SeaLevelAltitude);
    assert(fresh.readout[altitude_index].available);
    assert(fresh.readout[altitude_index].measurement == 100.0);

    captured_now_ms = 3050;
    assert(kcan::process_telemetry_refresh(
        response_with(procedure_value(-25.0)), bindings, session, operations,
        host, hooks));
    const auto negative = captured_flight_state.load(3050);
    assert(!negative.altitude_fresh);
    assert(negative.readout[altitude_index].available);
    assert(negative.readout[altitude_index].measurement == -25.0);

    captured_now_ms = 3070;
    assert(kcan::process_stream_update(
        make_stream_update(bindings[0].stream_id, number_value(43000000.0)),
        session, operations, host, hooks));
    const auto large = captured_flight_state.load(3070);
    assert(!large.altitude_fresh);
    assert(large.readout[altitude_index].available);
    assert(large.readout[altitude_index].measurement == 43000000.0);

    std::vector<std::uint8_t> error;
    krpc::append_string(error, 1, "KRPC");
    krpc::append_string(error, 2, "ObjectNotLoadedException");
    std::vector<std::uint8_t> failed_result;
    krpc::append_bytes(failed_result, 1, error);
    captured_now_ms = 3100;
    assert(kcan::process_telemetry_refresh(
        response_with(failed_result), bindings, session, operations, host, hooks));
    const auto unavailable = captured_flight_state.load(3100);
    assert(!unavailable.altitude_fresh && unavailable.vertical_speed_fresh);
    assert(!unavailable.readout[altitude_index].available);
    assert(hooks.invalidated.back() == kcan::FeatureKind::FlightAltitude);
    captured_now_ms = 3150;
    assert(kcan::process_telemetry_refresh(
        response, bindings, session, operations, host, hooks));
    assert(captured_flight_state.load(3150).altitude_fresh);

    assert(!kcan::process_telemetry_refresh(
        {0x12, 0x02, 0x12, 0x80}, bindings, session, operations, host, hooks));
    auto malformed_result = failed_result;
    malformed_result.push_back(0x80);
    captured_now_ms = 3190;
    assert(!kcan::process_telemetry_refresh(
        response_with(malformed_result), bindings, session, operations,
        host, hooks));
    assert(captured_flight_state.load(3190).altitude_fresh);
    assert(session.flight_streams.remove_feature(
        kcan::FeatureKind::FlightAltitude, operations));
    captured_flight_state.clear_altitude();
    captured_now_ms = 3200;
    assert(kcan::process_telemetry_refresh(
        response, bindings, session, operations, host, hooks));
    assert(!captured_flight_state.load(3200).altitude_fresh);
}

/// Checks scene changes configure and clear vessel state through the hooks.
void test_session_stream_update_processing() {
    kcan::VesselSession session;

    kcan::FeatureHost feature_host;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;

    assert(session.session_streams.add(
        {kcan::FeatureKind::Scene, "KRPC", "get_GameScene", 0.0f},
        {}, operations));
    assert(session.session_streams.add(
        {kcan::FeatureKind::ActiveVessel, "SpaceCenter",
         "get_ActiveVessel", 0.0f},
        {}, operations));

    const std::vector<std::uint8_t> flight_scene = {2};
    kcan::process_stream_update(
        make_stream_update(200, flight_scene), session, operations,
        feature_host, hooks);
    kcan::process_stream_update(
        make_stream_update(200, flight_scene), session, operations,
        feature_host, hooks);
    assert(session.is_flight_scene());
    assert((hooks.published_scenes ==
            std::vector<std::uint32_t>{
                static_cast<std::uint32_t>(kcan::Scene::Flight)}));

    std::vector<std::uint8_t> vessel_id;
    krpc::append_varint(vessel_id, 42);
    kcan::process_stream_update(
        make_stream_update(201, vessel_id), session, operations,
        feature_host, hooks);
    assert(session.active_vessel_id == 42);
    assert((hooks.configured_vessels == std::vector<std::uint64_t>{42}));
    assert(hooks.clear_count == 1);

    hooks.configure_succeed = false;
    std::vector<std::uint8_t> retry_vessel_id;
    krpc::append_varint(retry_vessel_id, 43);
    assert(kcan::process_stream_update(
        make_stream_update(201, retry_vessel_id), session, operations,
        feature_host, hooks));
    assert(session.active_vessel_id == 0);

    hooks.configure_succeed = true;
    assert(kcan::process_session_value(
        kcan::FeatureKind::ActiveVessel, retry_vessel_id, false, session,
        operations, hooks, true));
    assert(session.active_vessel_id == 43);

    const std::vector<std::uint8_t> space_center_scene = {0};
    kcan::process_stream_update(
        make_stream_update(200, space_center_scene), session, operations,
        feature_host, hooks);
    assert(!session.is_flight_scene());
    assert(hooks.clear_count == 4);
}

/// Checks cached vessel IDs, retries without another stream event, and null teardown.
void test_flight_vessel_reconciliation() {
    kcan::VesselSession session;
    kcan::FeatureHost host;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;
    assert(session.session_streams.add(
        {kcan::FeatureKind::Scene, "KRPC", "get_GameScene", 0.0f},
        {}, operations));
    assert(session.session_streams.add(
        {kcan::FeatureKind::ActiveVessel, "SpaceCenter",
         "get_ActiveVessel", 0.0f}, {}, operations));

    assert(kcan::process_stream_update(
        make_stream_update(201, {42}), session, operations, host, hooks));
    assert(session.observed_active_vessel_id == 42);
    assert(session.active_vessel_id == 0);
    assert(hooks.configured_vessels.empty());
    hooks.configure_succeed = false;
    assert(kcan::process_stream_update(
        make_stream_update(200, {2}), session, operations, host, hooks));
    assert(!session.needs_vessel_configuration());
    assert(hooks.configured_vessels == std::vector<std::uint64_t>{42});
    assert(session.active_vessel_refresh_pending);
    assert(kcan::process_session_value(
        kcan::FeatureKind::Scene, {2}, false, session, operations, hooks));
    assert(hooks.configured_vessels.size() == 1);
    assert(kcan::reconcile_active_vessel(session, operations, hooks));
    assert(hooks.configured_vessels.size() == 1);

    hooks.configure_succeed = true;
    assert(kcan::process_session_value(
        kcan::FeatureKind::ActiveVessel, {42}, false, session, operations, hooks, true));
    assert(session.active_vessel_id == 42);
    assert(!session.needs_vessel_configuration());
    assert(kcan::reconcile_active_vessel(session, operations, hooks));
    assert(hooks.configured_vessels.size() == 2);

    assert(kcan::process_session_value(
        kcan::FeatureKind::ActiveVessel, {}, true, session, operations, hooks));
    assert(session.observed_active_vessel_id == 0);
    assert(session.active_vessel_id == 0);
    assert(!session.needs_vessel_configuration());
    assert(hooks.clear_count == 3);
    assert(kcan::process_session_value(
        kcan::FeatureKind::ActiveVessel, {0}, false, session, operations, hooks));
    assert(hooks.clear_count == 3);

    assert(kcan::process_session_value(
        kcan::FeatureKind::ActiveVessel, {43}, false, session, operations, hooks));
    assert(session.active_vessel_id == 43);
    assert(kcan::process_session_value(
        kcan::FeatureKind::Scene, {0}, false, session, operations, hooks));
    assert(session.observed_active_vessel_id == 0);
    assert(session.active_vessel_id == 0);
    assert(kcan::process_session_value(
        kcan::FeatureKind::Scene, {2}, false, session, operations, hooks));
    assert(session.active_vessel_refresh_pending);
    assert(kcan::process_session_value(
        kcan::FeatureKind::ActiveVessel, {43}, false, session, operations, hooks, true));
    assert(session.active_vessel_id == 43);
}

void test_editor_vessel_is_not_reused_in_flight() {
    kcan::VesselSession session;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;
    assert(kcan::process_session_value(
        kcan::FeatureKind::Scene, {6}, false, session, operations, hooks));
    assert(kcan::process_session_value(
        kcan::FeatureKind::ActiveVessel, {1}, false, session, operations, hooks));
    assert(session.observed_active_vessel_id == 0);
    assert(kcan::process_session_value(
        kcan::FeatureKind::Scene, {2}, false, session, operations, hooks));
    assert(session.active_vessel_refresh_pending);
    assert(!session.needs_vessel_configuration());
    assert(hooks.configured_vessels.empty());
    assert(kcan::process_session_value(
        kcan::FeatureKind::ActiveVessel, {}, true, session, operations, hooks, true));
    assert(!session.active_vessel_refresh_pending);
    assert(hooks.configured_vessels.empty());
    assert(kcan::process_session_value(
        kcan::FeatureKind::ActiveVessel, {2}, false, session, operations, hooks, true));
    assert(session.active_vessel_id == 2);
}

/// Checks an ended active-vessel stream is replaced without reconnecting.
void test_active_vessel_stream_error_recovery() {
    kcan::VesselSession session;
    kcan::FeatureHost host;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;
    assert(session.session_streams.add(
        {kcan::FeatureKind::ActiveVessel, "SpaceCenter",
         "get_ActiveVessel", 0.0f}, {}, operations));
    std::vector<std::uint8_t> error;
    krpc::append_string(error, 1, "KRPC");
    krpc::append_string(error, 2, "ObjectNotLoadedException");
    std::vector<std::uint8_t> procedure;
    krpc::append_bytes(procedure, 1, error);
    std::vector<std::uint8_t> result;
    krpc::append_u64_field(result, 1, 200);
    krpc::append_bytes(result, 2, procedure);
    std::vector<std::uint8_t> updates;
    krpc::append_bytes(updates, 1, result);
    std::vector<std::uint8_t> message;
    krpc::append_bytes(message, 3, updates);
    assert(kcan::process_stream_update(message, session, operations, host, hooks));
    assert(operations.removed == std::vector<std::uint64_t>{200});
    assert(session.session_streams.find(kcan::FeatureKind::ActiveVessel) == 201);
    assert(kcan::process_session_value(
        kcan::FeatureKind::Scene, {2}, false, session, operations, hooks));
    assert(kcan::process_stream_update(
        make_stream_update(201, {42}), session, operations, host, hooks));
    assert(session.active_vessel_id == 42);
    assert(kcan::process_stream_update(
        make_stream_update(200, {43}), session, operations, host, hooks));
    assert(session.active_vessel_id == 42);

    result.clear();
    krpc::append_u64_field(result, 1, 201);
    krpc::append_bytes(result, 2, procedure);
    updates.clear();
    krpc::append_bytes(updates, 1, result);
    message.clear();
    krpc::append_bytes(message, 3, updates);
    operations.failed_procedure = "get_ActiveVessel";
    assert(kcan::process_stream_update(message, session, operations, host, hooks));
    assert(session.session_streams.find(kcan::FeatureKind::ActiveVessel) ==
           kcan::kInvalidStreamId);
    assert(kcan::ensure_active_vessel_stream(session, operations));
    assert(session.session_streams.find(kcan::FeatureKind::ActiveVessel) == 202);
    assert(kcan::ensure_active_vessel_stream(session, operations));
    assert(operations.added.size() == 3);
}

/// Checks supported scene wire values and rejects invalid encodings.
void test_scene_enum_wire_values() {
    kcan::VesselSession session;

    kcan::FeatureHost feature_host;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;
    assert(session.session_streams.add(
        {kcan::FeatureKind::Scene, "KRPC", "get_GameScene", 0.0f},
        {}, operations));

    struct SceneCase {
        std::uint8_t wire_value;
        kcan::Scene scene;
    };
    const SceneCase cases[] = {
        {0, kcan::Scene::SpaceCenter},
        {2, kcan::Scene::Flight},
        {4, kcan::Scene::TrackingStation},
        {6, kcan::Scene::EditorVAB},
        {8, kcan::Scene::EditorSPH},
        {10, kcan::Scene::MissionBuilder},
        {12, kcan::Scene::AstronautComplex},
        {14, kcan::Scene::MissionControl},
        {16, kcan::Scene::ResearchAndDevelopment},
        {18, kcan::Scene::Administration},
    };
    for (const SceneCase& c : cases) {
        kcan::process_stream_update(
            make_stream_update(200, {c.wire_value}), session, operations,
            feature_host, hooks);
        assert(session.last_scene == static_cast<std::uint32_t>(c.scene));
        assert(hooks.published_scenes.back() ==
               static_cast<std::uint32_t>(c.scene));
        assert(session.is_flight_scene() == (c.scene == kcan::Scene::Flight));
    }
    assert(hooks.published_scenes.size() == 10);

    kcan::process_stream_update(
        make_stream_update(200, {2}), session, operations,
        feature_host, hooks);
    session.flight_streams_added = true;
    const std::vector<std::vector<std::uint8_t>> invalid_values = {
        {1}, {20}, {0x80}, {2, 0}, {0x80, 0x80, 0x80, 0x80, 0x80, 0x00},
    };
    for (const auto& value : invalid_values) {
        kcan::process_stream_update(
            make_stream_update(200, value), session, operations,
            feature_host, hooks);
        assert(session.is_flight_scene());
        assert(session.flight_streams_added);
        assert(hooks.clear_count == 0);
        assert(hooks.published_scenes.size() == 11);
    }
}

/// Checks navball status stream configuration, removal, and session routing.
void test_configuration_and_routing() {
    kcan::StreamRegistry registry;
    FakeStreamOperations operations;
    kcan::features::NavballStatusFeature feature;
    kcan::VesselSession session;
    kcan::FeatureHost host;

    assert(feature.configure(88, registry, operations));
    assert(registry.size() == 5);
    assert(registry.route(200) == kcan::FeatureKind::NavballSAS);
    assert(registry.route(201) == kcan::FeatureKind::NavballRCS);
    assert(registry.route(202) == kcan::FeatureKind::NavballStatusTargetVessel);
    assert(registry.route(999) == kcan::FeatureKind::Unknown);
    const std::vector<std::size_t> expected_counts{1, 1, 0, 0, 0};
    assert(operations.argument_counts == expected_counts);
    assert(operations.added[0].second == "Control_get_SAS");
    assert(operations.added[1].second == "Control_get_RCS");
    assert(operations.added[2].second == "get_TargetVessel");
    assert(operations.added[3].second == "get_TargetBody");
    assert(operations.added[4].second == "get_TargetDockingPort");

    assert(registry.remove_all(operations));
    const std::vector<std::uint64_t> expected_removed{200, 201, 202, 203, 204};
    assert(operations.removed == expected_removed);
    assert(registry.size() == 0);

    operations.next_stream_id = 300;
    assert(session.session_streams.add(
        {kcan::FeatureKind::Scene, "KRPC", "get_GameScene", 0.0f},
        {}, operations));
    assert(session.session_streams.add(
        {kcan::FeatureKind::ActiveVessel, "SpaceCenter",
         "get_ActiveVessel", 0.0f},
        {}, operations));
    assert(host.route(300, session) == kcan::FeatureKind::Scene);
    assert(host.route(301, session) ==
           kcan::FeatureKind::ActiveVessel);
}

/// Checks status decoding and target-state changes, including null values.
void test_decoding() {
    kcan::features::NavballStatusFeature feature;

    const kcan::features::NavballStatusUpdate enabled =
        feature.decode(kcan::FeatureKind::NavballSAS, {1}, false);
    assert(enabled.valid && enabled.active);

    const kcan::features::NavballStatusUpdate disabled =
        feature.decode(kcan::FeatureKind::NavballRCS, {0}, false);
    assert(disabled.valid && !disabled.active);

    const kcan::features::NavballStatusUpdate nulled =
        feature.decode(kcan::FeatureKind::NavballStatusTargetVessel, {}, true);
    assert(nulled.valid && !nulled.active);
    const auto zero_target =
        feature.decode(kcan::FeatureKind::NavballStatusTargetVessel, {0}, false);
    assert(zero_target.valid && !zero_target.active);
    assert(!feature.decode(kcan::FeatureKind::NavballSAS, {2}, false).valid);
    assert(!feature.decode(kcan::FeatureKind::NavballSAS, {}, true).valid);

    std::vector<std::uint8_t> vector;
    const double components[] = {3.0, 4.0, 0.0};
    for (std::size_t index = 0; index < 3; ++index) {
        const double component = components[index];
        std::vector<std::uint8_t> bytes(
            reinterpret_cast<const std::uint8_t*>(&component),
            reinterpret_cast<const std::uint8_t*>(&component) +
                sizeof(component));
        krpc::append_bytes(
            vector,
            static_cast<std::uint32_t>(index + 1),
            bytes);
    }
    double magnitude = 0.0;
    assert(krpc::decode_vector_magnitude(vector, magnitude));
    assert(magnitude == 5.0);
    assert(!feature.decode(kcan::FeatureKind::NavballStatusTargetVessel,
                           {0x80}, false).valid);

    kcan::VesselSession session;
    published_target_status_count = 0;
    assert(feature.handle(kcan::FeatureKind::NavballStatusTargetVessel,
                          {123}, false, session));
    assert(session.has_target);
    assert(feature.handle(kcan::FeatureKind::NavballStatusTargetBody,
                          {4}, false, session));
    assert(feature.handle(kcan::FeatureKind::NavballStatusTargetVessel,
                          {}, true, session));
    assert(session.has_target);
    assert(feature.handle(kcan::FeatureKind::NavballStatusTargetBody,
                          {}, true, session));
    assert(!session.has_target);
    assert(published_target_status_count == 0);
    assert(feature.handle(kcan::FeatureKind::NavballStatusTargetDockingPort,
                          {3}, false, session));
    assert(session.has_target);
    assert(published_target_status_count == 1);
    assert(feature.handle(kcan::FeatureKind::NavballStatusTargetDockingPort,
                          {}, true, session));
    assert(!session.has_target);
}

/// Checks rollback removes bindings and requests remote stream removal.
void test_registry_rollback() {
    kcan::StreamRegistry registry;
    FakeStreamOperations operations;

    const std::size_t checkpoint = registry.checkpoint();
    assert(registry.add(
        {kcan::FeatureKind::NavballSAS, "SpaceCenter", "Control_get_SAS", 0.0f},
        {}, operations));
    assert(registry.rollback(checkpoint, operations));
    assert(registry.size() == 0);
    assert(operations.removed == std::vector<std::uint64_t>{200});
}

/// Checks resource amount and capacity streams are configured and routed.
void test_resource_feature() {
    kcan::ResourceCatalog catalog;
    kcan::StreamRegistry registry;
    kcan::features::ResourceStreamFeature feature;
    FakeStreamOperations operations;
    catalog.resources_id = 7;
    catalog.set_names({"Ore", "Water"});

    assert(feature.configure(catalog, registry, operations));
    assert(catalog.streams.size() == 4);
    assert(registry.size() == 4);
    assert(registry.route(200) == kcan::FeatureKind::ResourceAmount);
    assert(registry.route(201) == kcan::FeatureKind::ResourceCapacity);
    assert(registry.route(202) == kcan::FeatureKind::ResourceAmount);
    assert(registry.route(203) == kcan::FeatureKind::ResourceCapacity);
}

/// Encodes three double components as a kRPC vector value.
std::vector<std::uint8_t> encode_vector3(
    double x, double y, double z) {
    std::vector<std::uint8_t> value;
    const double components[] = {x, y, z};
    for (std::uint32_t index = 0; index < 3; ++index) {
        std::uint64_t bits = 0;
        static_assert(sizeof(bits) == sizeof(components[index]));
        std::memcpy(&bits, &components[index], sizeof(bits));
        std::vector<std::uint8_t> component;
        for (unsigned int byte = 0; byte < sizeof(bits); ++byte) {
            component.push_back(
                static_cast<std::uint8_t>(bits >> (byte * 8)));
        }

        krpc::append_bytes(value, 1, component);
    }
    return value;
}

/// Checks target readout setup, failure recovery, values, and target replacement.
void test_readout_target_lifecycle() {
    kcan::VesselSession session;
    session.last_scene = static_cast<std::uint32_t>(kcan::Scene::Flight);
    session.flight_streams_added = true;
    session.active_vessel_id = 42;
    session.flight_object_id = 10;
    session.surface_flight_object_id = 11;
    session.vessel_reference_frame_id = 12;
    session.readout_target_flight_id = 13;
    FakeStreamOperations operations;
    kcan::features::ReadoutTelemetryFeature feature;
    assert(feature.configure(14, session, operations));
    const std::vector<std::string> expected = {
        "Flight_get_SurfaceAltitude", "Flight_get_Speed", "Vessel_get_MET", "Orbit_get_Speed",
        "Orbit_get_ApoapsisAltitude", "Orbit_get_PeriapsisAltitude",
        "get_TargetVessel", "get_TargetBody", "get_TargetDockingPort"};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        assert(operations.added[i].second == expected[i]);
    }

    captured_flight_state.clear();
    captured_now_ms = 100;
    operations.failed_procedure = "Flight_get_Speed";
    assert(!feature.handle(kcan::FeatureKind::ReadoutTargetVessel,
                           {21}, false, session, operations));
    assert(session.readout_target_id == 0);
    assert(session.readout_streams.find(kcan::FeatureKind::ReadoutTargetDistance) ==
           kcan::kInvalidStreamId);
    assert(feature.handle(kcan::FeatureKind::ReadoutTargetVessel,
                          {21}, false, session, operations));
    assert(operations.added[operations.added.size() - 2].second == "Vessel_Position");
    assert((operations.arguments_by_stream[operations.arguments_by_stream.size() - 2] ==
            std::vector<std::vector<std::uint8_t>>{{21}, {12}}));
    assert(feature.handle(kcan::FeatureKind::ReadoutTargetDistance,
                          encode_vector3(3, 4, 0), false, session, operations));
    const double zero = 0;
    std::vector<std::uint8_t> bytes(sizeof(zero));
    std::memcpy(bytes.data(), &zero, sizeof(zero));
    assert(feature.handle(kcan::FeatureKind::ReadoutTargetSpeed,
                          bytes, false, session, operations));
    auto snapshot = captured_flight_state.load(100);
    const auto distance = static_cast<std::size_t>(kcan::ReadoutValue::TargetDistance);
    const auto speed = static_cast<std::size_t>(kcan::ReadoutValue::TargetSpeed);
    assert(snapshot.readout[distance].measurement == 5);
    assert(snapshot.readout[speed].available);
    assert(feature.handle(kcan::FeatureKind::ReadoutTargetBody,
                          {22}, false, session, operations));
    assert(operations.added[operations.added.size() - 2].second == "CelestialBody_Position");
    snapshot = captured_flight_state.load(100);
    assert(!snapshot.readout[distance].available);
    assert(feature.handle(kcan::FeatureKind::ReadoutTargetVessel,
                          {}, true, session, operations));
    assert(session.readout_target_id == 22);
    assert(feature.handle(kcan::FeatureKind::ReadoutTargetDockingPort,
                          {23}, false, session, operations));
    assert(operations.added[operations.added.size() - 2].second == "DockingPort_Position");
    assert(feature.handle(kcan::FeatureKind::ReadoutTargetDockingPort,
                          {}, true, session, operations));
    assert(session.readout_target_id == 0);
}

/// Checks direction routing, normalization, and target stream replacement.
void test_direction_feature_routing_and_targets() {
    kcan::VesselSession session;
    session.last_scene =
        static_cast<std::uint32_t>(kcan::Scene::Flight);
    session.flight_streams_added = true;
    session.navball_reference_frame_id = 99;
    kcan::FeatureHost host;
    FakeStreamOperations operations;
    kcan::features::NavballDirectionFeature feature;

    assert(host.route(999, session) == kcan::FeatureKind::Unknown);
    assert(!host.handle(kcan::FeatureKind::Unknown, 999, {}, false,
                        session, operations));
    captured_directions.clear();
    assert(feature.configure(88, session, operations));
    assert(session.navball_streams.size() == 5);
    assert(session.navball_streams.route(200) ==
           kcan::FeatureKind::NavballProgradeDirection);
    assert(host.handle(
        host.route(200, session), 200, encode_vector3(3.0, 4.0, 0.0), false,
        session, operations));
    assert(!captured_directions.empty());
    assert(captured_directions.back().first ==
           kcan::kNavballProgradeSignalId);
    assert(std::fabs(captured_directions.back().second.x - 0.6f) < 0.001f);
    assert(std::fabs(captured_directions.back().second.y - 0.8f) < 0.001f);
    assert(!host.handle(host.route(200, session), 200, {0}, false, session, operations));

    std::vector<std::uint8_t> target_vessel;
    krpc::append_varint(target_vessel, 123);
    assert(host.handle(host.route(202, session), 202, target_vessel, false, session, operations));
    assert(operations.added.back().second == "Vessel_Position");
    const std::uint64_t vessel_position_stream =
        operations.next_stream_id - 1;
    assert(session.navball_streams.route(vessel_position_stream) ==
           kcan::FeatureKind::NavballTargetDirection);
    assert(operations.arguments_by_stream.back().size() == 2);
    assert(operations.arguments_by_stream.back()[0] ==
           std::vector<std::uint8_t>{123});
    assert(operations.arguments_by_stream.back()[1] ==
           std::vector<std::uint8_t>{99});

    assert(host.handle(
        host.route(vessel_position_stream, session), vessel_position_stream,
        encode_vector3(0.0, 0.0, -2.0), false,
        session, operations));
    assert(captured_directions.back().first ==
           kcan::kNavballAntiTargetSignalId);
    assert(captured_directions.back().second.z == 1.0f);

    std::vector<std::uint8_t> target_body;
    krpc::append_varint(target_body, 456);
    assert(host.handle(host.route(203, session), 203, target_body, false, session, operations));
    assert(operations.added.back().second ==
           "CelestialBody_get_ReferenceFrame");
    std::vector<std::uint8_t> body_reference_frame;
    krpc::append_varint(body_reference_frame, 789);
    const std::uint64_t body_frame_stream =
        operations.next_stream_id - 1;
    assert(host.handle(
        host.route(body_frame_stream, session), body_frame_stream, body_reference_frame, false,
        session, operations));
    assert(operations.added.back().second == "TransformPosition");
    const std::uint64_t transformed_position_stream =
        operations.next_stream_id - 1;
    assert(session.navball_streams.route(transformed_position_stream) ==
           kcan::FeatureKind::NavballTargetDirection);
    assert(operations.arguments_by_stream.back().size() == 3);
    assert(operations.arguments_by_stream.back()[0] ==
           encode_vector3(0.0, 0.0, 0.0));
    std::vector<std::uint8_t> expected_body_frame;
    krpc::append_varint(expected_body_frame, 789);
    assert(operations.arguments_by_stream.back()[1] ==
           expected_body_frame);
    assert(operations.arguments_by_stream.back()[2] ==
           std::vector<std::uint8_t>{99});

    std::vector<std::uint8_t> target_port;
    krpc::append_varint(target_port, 654);
    assert(host.handle(host.route(204, session), 204, target_port, false, session, operations));
    assert(operations.added.back().second == "DockingPort_Position");
    assert(std::find(
        operations.removed.begin(), operations.removed.end(),
        transformed_position_stream) != operations.removed.end());
    assert(host.handle(host.route(204, session), 204, {}, true, session, operations));
    assert(session.navball_target_source == kcan::FeatureKind::Unknown);
}

}  // namespace

/// Stores a fake altitude or vertical speed with the simulated timestamp.
void can_set_flight_value(CanFlightValue value, std::int64_t amount) {
    if (value == CanFlightValue::Altitude) {
        captured_flight_state.set_altitude(
            static_cast<std::uint32_t>(amount), captured_now_ms);
    } else if (value == CanFlightValue::VerticalSpeed) {
        captured_flight_state.set_vertical_speed(
            static_cast<std::int32_t>(amount), captured_now_ms);
    }
}
/// Clears the captured altitude or vertical speed.
void can_clear_flight_value(CanFlightValue value) {
    if (value == CanFlightValue::Altitude) captured_flight_state.clear_altitude();
    if (value == CanFlightValue::VerticalSpeed) captured_flight_state.clear_vertical_speed();
}
/// Stores a readout measurement in the captured flight state.
bool can_set_readout_value(kcan::ReadoutValue value, double measurement) {
    return captured_flight_state.set_readout(value, measurement, captured_now_ms);
}
/// Clears a readout measurement in the captured flight state.
bool can_clear_readout_value(kcan::ReadoutValue value) {
    return captured_flight_state.clear_readout(value);
}
/// Counts target-status publications and ignores other status fields.
void can_set_navball_status(
    const kcan::NavballStatus&, kcan::NavballStatusField field) {
    if (field == kcan::NavballStatusField::Target) {
        ++published_target_status_count;
    }
}
/// Ignores status-clear requests in this fake.
void can_clear_navball_status(kcan::NavballStatusField) {}
/// Accepts resource publications without recording them.
bool can_publish_resource_value(const kcan::ResourceValue&) { return true; }
/// Records a published navball direction.
bool can_set_navball_direction(
    std::uint16_t signal_id, const kcan::NormalizedVector3& direction) {
    captured_directions.emplace_back(signal_id, direction);
    return true;
}
/// Accepts direction-clear requests without recording them.
bool can_clear_navball_direction(std::uint16_t) { return true; }
/// Accepts attitude publications and clears in the fake CAN state.
bool can_set_navball_attitude(const kcan::UnitQuaternion& attitude) {
    captured_attitude = attitude;
    ++captured_attitudes;
    return true;
}
void can_clear_navball_attitude() {}

/// Runs the feature, routing, update, and registry checks.
int main() {
    test_attitude_stream_wire_format();
    test_readout_target_lifecycle();
    test_node_stream_error_and_poll_recovery();
    test_stream_error();
    test_multiple_stream_results();
    test_telemetry_refresh();
    test_session_stream_update_processing();
    test_flight_vessel_reconciliation();
    test_editor_vessel_is_not_reused_in_flight();
    test_active_vessel_stream_error_recovery();
    test_scene_enum_wire_values();
    test_configuration_and_routing();
    test_decoding();
    test_registry_rollback();
    test_resource_feature();
    test_direction_feature_routing_and_targets();
}
