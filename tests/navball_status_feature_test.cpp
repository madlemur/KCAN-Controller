/*
 * Host tests for the navball-status kRPC feature.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/navball_status.h"
#include "features/resource_stream.h"
#include "session/feature_host.h"
#include "session/stream_update_processor.h"

#include "krpc/wire.h"
#include "can_controller.h"

#include <cassert>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace {

class FakeStreamOperations final : public kcan::StreamOperations {
public:
    bool add_stream(
        const char* service, const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments,
        std::uint64_t& stream_id) override {
        added.emplace_back(service, procedure);
        argument_counts.push_back(arguments.size());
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

    std::vector<std::uint8_t> flight_scene;
    krpc::append_varint(
        flight_scene, static_cast<std::uint32_t>(kcan::Scene::Flight));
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

    std::vector<std::uint8_t> space_center_scene;
    krpc::append_varint(
        space_center_scene,
        static_cast<std::uint32_t>(kcan::Scene::SpaceCenter));
    kcan::process_stream_update(
        make_stream_update(200, space_center_scene), session, operations,
        stream_manager, feature_host, hooks);
    assert(!session.is_flight_scene());
    assert(hooks.clear_count == 2);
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

}  // namespace

void can_set_navball_status(const kcan::NavballStatus&) {}
bool can_publish_resource_value(const kcan::ResourceValue&) { return true; }
void can_set_flight_altitude(std::uint32_t) {}
void can_set_flight_speed(std::uint32_t) {}
void can_set_flight_vertical_speed(std::int32_t) {}
void can_set_maneuver_delta_v_cm_per_s(std::uint32_t) {}
void can_set_current_stage(std::uint8_t) {}

int main() {
    test_session_stream_update_processing();
    test_configuration_and_routing();
    test_decoding();
    test_registry_rollback();
    test_resource_feature();
}
