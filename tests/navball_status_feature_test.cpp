/*
 * Host tests for the navball-status kRPC feature.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/navball_status.h"
#include "features/navball_direction.h"
#include "features/resource_stream.h"
#include "session/feature_host.h"
#include "session/stream_update_processor.h"

#include "krpc/wire.h"
#include "can_controller.h"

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

namespace {

class FakeStreamOperations final : public kcan::StreamOperations {
public:
    bool add_stream(
        const char* service, const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments,
        std::uint64_t& stream_id) override {
        added.emplace_back(service, procedure);
        argument_counts.push_back(arguments.size());
        arguments_by_stream.push_back(arguments);
        stream_id = next_stream_id++;
        return true;
    }

    bool remove_stream(std::uint64_t stream_id) override {
        removed.push_back(stream_id);
        return true;
    }

    bool set_stream_rate(std::uint64_t, float) override {
        return true;
    }

    std::uint64_t next_stream_id = 200;
    std::vector<std::pair<std::string, std::string>> added;
    std::vector<std::size_t> argument_counts;
    std::vector<std::vector<std::vector<std::uint8_t>>> arguments_by_stream;
    std::vector<std::uint64_t> removed;
};

class FakeUpdateHooks final : public kcan::StreamUpdateHooks {
public:
    bool publish_scene_change(std::uint32_t scene) override {
        published_scenes.push_back(scene);
        return true;
    }

    void clear_vessel_streams(
        kcan::VesselSession& session,
        kcan::StreamOperations& operations) override {
        ++clear_count;
        assert(session.remove_vessel_streams(operations));
    }

    bool configure_vessel(
        kcan::VesselSession& session,
        std::uint64_t vessel_id,
        kcan::StreamOperations&,
        kcan::VesselStreamManager&) override {
        configured_vessels.push_back(vessel_id);
        session.active_vessel_id = vessel_id;
        session.flight_streams_added = true;
        return true;
    }

    std::vector<std::uint32_t> published_scenes;
    std::vector<std::uint64_t> configured_vessels;
    std::size_t clear_count = 0;
};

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

void test_session_stream_update_processing() {
    kcan::VesselSession session;
    kcan::VesselStreamManager stream_manager;
    kcan::FeatureHost feature_host;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;

    assert(session.session_streams.add(
        {kcan::FeatureKind::Scene, kcan::StreamScope::Scene,
         "KRPC", "get_GameScene", 0.0f, false},
        {}, operations));
    assert(session.session_streams.add(
        {kcan::FeatureKind::ActiveVessel, kcan::StreamScope::Scene,
         "SpaceCenter", "get_ActiveVessel", 0.0f, false},
        {}, operations));

    const std::vector<std::uint8_t> flight_scene = {2};
    kcan::process_stream_update(
        make_stream_update(200, flight_scene), session, operations,
        stream_manager, feature_host, hooks);
    kcan::process_stream_update(
        make_stream_update(200, flight_scene), session, operations,
        stream_manager, feature_host, hooks);
    assert(session.is_flight_scene());
    assert((hooks.published_scenes ==
            std::vector<std::uint32_t>{
                static_cast<std::uint32_t>(kcan::Scene::Flight)}));

    std::vector<std::uint8_t> vessel_id;
    krpc::append_varint(vessel_id, 42);
    kcan::process_stream_update(
        make_stream_update(201, vessel_id), session, operations,
        stream_manager, feature_host, hooks);
    assert(session.active_vessel_id == 42);
    assert((hooks.configured_vessels == std::vector<std::uint64_t>{42}));
    assert(hooks.clear_count == 1);

    const std::vector<std::uint8_t> space_center_scene = {0};
    kcan::process_stream_update(
        make_stream_update(200, space_center_scene), session, operations,
        stream_manager, feature_host, hooks);
    assert(!session.is_flight_scene());
    assert(hooks.clear_count == 2);
}

void test_scene_enum_wire_values() {
    kcan::VesselSession session;
    kcan::VesselStreamManager stream_manager;
    kcan::FeatureHost feature_host;
    FakeStreamOperations operations;
    FakeUpdateHooks hooks;
    assert(session.session_streams.add(
        {kcan::FeatureKind::Scene, kcan::StreamScope::Scene,
         "KRPC", "get_GameScene", 0.0f, false},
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
            stream_manager, feature_host, hooks);
        assert(session.last_scene == static_cast<std::uint32_t>(c.scene));
        assert(hooks.published_scenes.back() ==
               static_cast<std::uint32_t>(c.scene));
        assert(session.is_flight_scene() == (c.scene == kcan::Scene::Flight));
    }
    assert(hooks.published_scenes.size() == 10);

    kcan::process_stream_update(
        make_stream_update(200, {2}), session, operations,
        stream_manager, feature_host, hooks);
    session.flight_streams_added = true;
    const std::vector<std::vector<std::uint8_t>> invalid_values = {
        {1}, {20}, {0x80}, {2, 0}, {0x80, 0x80, 0x80, 0x80, 0x80, 0x00},
    };
    for (const auto& value : invalid_values) {
        kcan::process_stream_update(
            make_stream_update(200, value), session, operations,
            stream_manager, feature_host, hooks);
        assert(session.is_flight_scene());
        assert(session.flight_streams_added);
        assert(hooks.clear_count == 0);
        assert(hooks.published_scenes.size() == 11);
    }
}

void test_configuration_and_routing() {
    kcan::StreamRegistry registry;
    FakeStreamOperations operations;
    kcan::features::NavballStatusFeature feature;
    kcan::VesselSession session;
    kcan::FeatureHost host;

    assert(feature.configure(88, 42, registry, operations));
    assert(registry.size() == 3);
    assert(registry.route(200) == kcan::FeatureKind::NavballSAS);
    assert(registry.route(201) == kcan::FeatureKind::NavballRCS);
    assert(registry.route(202) == kcan::FeatureKind::NavballTarget);
    assert(registry.route(999) == kcan::FeatureKind::Unknown);
    const std::vector<std::size_t> expected_counts{1, 1, 1};
    assert(operations.argument_counts == expected_counts);
    assert(operations.added[0].second == "Control_get_SAS");
    assert(operations.added[1].second == "Control_get_RCS");
    assert(operations.added[2].second == "Vessel_get_Target");

    assert(registry.remove_all(operations));
    const std::vector<std::uint64_t> expected_removed{200, 201, 202};
    assert(operations.removed == expected_removed);
    assert(registry.size() == 0);

    operations.next_stream_id = 300;
    assert(session.session_streams.add(
        {kcan::FeatureKind::Scene, kcan::StreamScope::Scene,
         "KRPC", "get_GameScene", 0.0f, false},
        {}, operations));
    assert(session.session_streams.add(
        {kcan::FeatureKind::ActiveVessel, kcan::StreamScope::Scene,
         "SpaceCenter", "get_ActiveVessel", 0.0f, false},
        {}, operations));
    assert(host.route(300, session) == kcan::FeatureKind::Scene);
    assert(host.route(301, session) ==
           kcan::FeatureKind::ActiveVessel);
}

void test_decoding() {
    kcan::features::NavballStatusFeature feature;

    const kcan::features::NavballStatusUpdate enabled =
        feature.decode(kcan::FeatureKind::NavballSAS, {1}, false);
    assert(enabled.valid && enabled.active);

    const kcan::features::NavballStatusUpdate disabled =
        feature.decode(kcan::FeatureKind::NavballRCS, {0}, false);
    assert(disabled.valid && !disabled.active);

    const kcan::features::NavballStatusUpdate nulled =
        feature.decode(kcan::FeatureKind::NavballTarget, {}, true);
    assert(nulled.valid && !nulled.active);
}

void test_registry_rollback() {
    kcan::StreamRegistry registry;
    FakeStreamOperations operations;

    const std::size_t checkpoint = registry.checkpoint();
    assert(registry.add(
        {kcan::FeatureKind::NavballSAS, kcan::StreamScope::Vessel,
         "SpaceCenter", "Control_get_SAS", 0.0f, false},
        {}, operations));
    assert(registry.rollback(checkpoint, operations));
    assert(registry.size() == 0);
    assert(operations.removed == std::vector<std::uint64_t>{200});
}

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

std::vector<std::uint8_t> encode_vector3(
    double x, double y, double z) {
    std::vector<std::uint8_t> value;
    const double components[] = {x, y, z};
    for (std::uint32_t index = 0; index < 3; ++index) {
        std::uint64_t bits = 0;
        static_assert(sizeof(bits) == sizeof(components[index]));
        std::memcpy(&bits, &components[index], sizeof(bits));
        krpc::append_key(value, index + 1, 1);
        for (unsigned int byte = 0; byte < sizeof(bits); ++byte) {
            value.push_back(
                static_cast<std::uint8_t>(bits >> (byte * 8)));
        }
    }
    return value;
}

void test_direction_feature_routing_and_targets() {
    kcan::VesselSession session;
    session.last_scene =
        static_cast<std::uint32_t>(kcan::Scene::Flight);
    session.flight_streams_added = true;
    session.navball_reference_frame_id = 99;
    kcan::FeatureHost host;
    FakeStreamOperations operations;
    kcan::features::NavballDirectionFeature feature;

    captured_directions.clear();
    assert(feature.configure(88, session, operations));
    assert(session.navball_streams.size() == 5);
    assert(session.navball_streams.route(200) ==
           kcan::FeatureKind::NavballProgradeDirection);
    assert(host.handle(
        200, encode_vector3(3.0, 4.0, 0.0), false,
        session, operations));
    assert(!captured_directions.empty());
    assert(captured_directions.back().first ==
           kcan::kNavballProgradeSignalId);
    assert(std::fabs(captured_directions.back().second.x - 0.6f) < 0.001f);
    assert(std::fabs(captured_directions.back().second.y - 0.8f) < 0.001f);
    assert(!host.handle(200, {0}, false, session, operations));

    std::vector<std::uint8_t> target_vessel;
    krpc::append_varint(target_vessel, 123);
    assert(host.handle(202, target_vessel, false, session, operations));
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
        vessel_position_stream, encode_vector3(0.0, 0.0, -2.0), false,
        session, operations));
    assert(captured_directions.back().first ==
           kcan::kNavballAntiTargetSignalId);
    assert(captured_directions.back().second.z == 1.0f);

    std::vector<std::uint8_t> target_body;
    krpc::append_varint(target_body, 456);
    assert(host.handle(203, target_body, false, session, operations));
    assert(operations.added.back().second ==
           "CelestialBody_get_ReferenceFrame");
    std::vector<std::uint8_t> body_reference_frame;
    krpc::append_varint(body_reference_frame, 789);
    const std::uint64_t body_frame_stream =
        operations.next_stream_id - 1;
    assert(host.handle(
        body_frame_stream, body_reference_frame, false,
        session, operations));
    assert(operations.added.back().second == "TransformPosition");
    const std::uint64_t transformed_position_stream =
        operations.next_stream_id - 1;
    assert(session.navball_streams.route(transformed_position_stream) ==
           kcan::FeatureKind::NavballTargetDirection);
    assert(operations.arguments_by_stream.back().size() == 3);
    assert(operations.arguments_by_stream.back()[0].size() == 27);
    std::vector<std::uint8_t> expected_body_frame;
    krpc::append_varint(expected_body_frame, 789);
    assert(operations.arguments_by_stream.back()[1] ==
           expected_body_frame);
    assert(operations.arguments_by_stream.back()[2] ==
           std::vector<std::uint8_t>{99});

    std::vector<std::uint8_t> target_port;
    krpc::append_varint(target_port, 654);
    assert(host.handle(204, target_port, false, session, operations));
    assert(operations.added.back().second == "DockingPort_Position");
    assert(std::find(
        operations.removed.begin(), operations.removed.end(),
        transformed_position_stream) != operations.removed.end());
    assert(host.handle(204, {}, true, session, operations));
    assert(session.navball_target_source == kcan::FeatureKind::Unknown);
}

}  // namespace

void can_set_flight_value(CanFlightValue, std::int64_t) {}
void can_clear_flight_value(CanFlightValue) {}
void can_set_navball_status(
    const kcan::NavballStatus&, kcan::NavballStatusField) {}
bool can_publish_resource_value(const kcan::ResourceValue&) { return true; }
bool can_set_navball_direction(
    std::uint16_t signal_id, const kcan::NormalizedVector3& direction) {
    captured_directions.emplace_back(signal_id, direction);
    return true;
}
bool can_clear_navball_direction(std::uint16_t) { return true; }

int main() {
    test_session_stream_update_processing();
    test_scene_enum_wire_values();
    test_configuration_and_routing();
    test_decoding();
    test_registry_rollback();
    test_resource_feature();
    test_direction_feature_routing_and_targets();
}
