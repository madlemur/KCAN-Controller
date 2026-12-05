/*
 * Host tests for vessel stream setup and rollback.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/vessel_stream_manager.h"
#include "session/vessel_stream_configurator.h"
#include "can_controller.h"
#include "krpc/wire.h"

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
        added_streams.emplace_back(service, procedure);
        argument_counts.push_back(arguments.size());
        arguments_by_stream.push_back(arguments);
        if (procedure == failed_add_procedure) {
            return false;
        }
        stream_id = next_stream_id++;
        return true;
    }

    bool remove_stream(std::uint64_t stream_id) override {
        removed_streams.push_back(stream_id);
        return stream_id != failed_remove_id;
    }

    bool set_stream_rate(std::uint64_t stream_id, float) override {
        rated_streams.push_back(stream_id);
        return stream_id != failed_rate_id;
    }

    std::string failed_add_procedure;
    std::uint64_t next_stream_id = 100;
    std::uint64_t failed_rate_id = 0;
    std::uint64_t failed_remove_id = 0;
    std::vector<std::pair<std::string, std::string>> added_streams;
    std::vector<std::size_t> argument_counts;
    std::vector<std::vector<std::vector<std::uint8_t>>> arguments_by_stream;
    std::vector<std::uint64_t> removed_streams;
    std::vector<std::uint64_t> rated_streams;
};

class FakeVesselConfigurationOperations final
    : public kcan::VesselConfigurationOperations {
public:
    bool invoke(
        const char*, const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments,
        std::vector<std::uint8_t>& result) override {
        invoked_procedures.emplace_back(procedure);
        invoked_arguments.push_back(arguments);
        if (std::string(procedure) == "Vessel_get_ReferenceFrame") {
            krpc::append_varint(result, 88);
            return true;
        }
        if (std::string(procedure) == "Vessel_get_SurfaceSpeedReferenceFrame") {
            krpc::append_varint(result, 90);
            return true;
        }
        if (std::string(procedure) == "Vessel_get_TargetSpeedReferenceFrame") {
            krpc::append_varint(result, 93);
            return true;
        }
        if (std::string(procedure) == "Vessel_get_Orbit") {
            krpc::append_varint(result, 94);
            return true;
        }
        if (std::string(procedure) == "ReferenceFrame_static_CreateHybrid") {
            krpc::append_varint(result, arguments[2] ==
                                            std::vector<std::uint8_t>{93}
                                        ? 95 : 92);
            return true;
        }
        if (std::string(procedure) == "ReferenceFrame_Remove") {
            return true;
        }
        if (std::string(procedure) == "Vessel_Flight") {
            krpc::append_varint(result, arguments.size() == 2 &&
                                            arguments[1] ==
                                                std::vector<std::uint8_t>{92}
                                        ? 91
                                        : arguments.size() == 2 &&
                                                  arguments[1] ==
                                                      std::vector<std::uint8_t>{95}
                                              ? 96 : 89);
            return true;
        }
        if (std::string(procedure) == "Vessel_get_Control") {
            krpc::append_varint(result, 77);
            return true;
        }
        return std::string(procedure) == "Control_GetActionGroup";
    }

    bool publish_resource_catalog(
        const std::vector<std::string>& names,
        std::uint16_t generation) override {
        published_names = names;
        published_generation = generation;
        ++publish_count;
        return true;
    }

    std::vector<std::string> invoked_procedures;
    std::vector<std::vector<std::vector<std::uint8_t>>> invoked_arguments;
    std::vector<std::string> published_names;
    std::uint16_t published_generation = 0;
    std::size_t publish_count = 0;
};

void test_required_and_optional_flight_streams() {
    kcan::VesselSession session;
    kcan::VesselStreamManager manager;
    FakeStreamOperations operations;

    operations.failed_add_procedure = "Flight_get_Speed";
    const kcan::StreamSetupResult failed =
        manager.add_required_flight_streams(
            session, 42, 99, operations);
    assert(!failed.ready);
    assert(failed.rollback_succeeded);
    assert((operations.removed_streams ==
            std::vector<std::uint64_t>{100}));
    assert(session.flight_streams.size() == 0);
    assert(!session.flight_streams_added);

    operations = FakeStreamOperations{};
    const kcan::StreamSetupResult ready =
        manager.add_required_flight_streams(
            session, 42, 99, operations);
    assert(ready.ready);
    assert(ready.rollback_succeeded);
    assert(session.active_vessel_id == 42);
    assert(session.flight_streams_added);
    assert(session.flight_streams.find(kcan::FeatureKind::FlightAltitude) == 100);
    assert(session.flight_streams.find(kcan::FeatureKind::FlightSpeed) == 101);
    assert((operations.arguments_by_stream[0][0] ==
            std::vector<std::uint8_t>{99}));

    operations.failed_add_procedure = "Flight_get_VerticalSpeed";
    std::uint64_t vertical_speed_stream = kcan::kInvalidStreamId;
    assert(!manager.add_optional_stream(
        session, "Flight_get_VerticalSpeed", 99,
        vertical_speed_stream, operations));
    assert(vertical_speed_stream == kcan::kInvalidStreamId);

    operations.failed_add_procedure.clear();
    std::uint64_t sas_stream = kcan::kInvalidStreamId;
    assert(manager.add_optional_stream(
        session, "Control_get_SAS", 88,
        sas_stream, operations));
    assert(sas_stream == 102);
}

void test_resource_stream_rollback() {
    kcan::VesselSession session;
    kcan::VesselStreamManager manager;
    FakeStreamOperations operations;
    session.resource_catalog.resources_id = 7;
    session.resource_catalog.set_names({"Ore"});
    operations.failed_rate_id = 101;
    operations.failed_remove_id = 101;

    const kcan::StreamSetupResult failed =
        manager.add_resource_streams(session, operations);
    assert(!failed.ready);
    assert(!failed.rollback_succeeded);
    assert((operations.removed_streams ==
            std::vector<std::uint64_t>{101, 100}));
    assert(session.resource_catalog.streams.empty());
    assert(session.resource_catalog.readings.empty());
    assert(session.resource_catalog.names.size() == 1);
    assert(session.resource_streams.size() == 0);
}

void test_resource_stream_setup() {
    kcan::VesselSession session;
    kcan::VesselStreamManager manager;
    FakeStreamOperations operations;
    session.resource_catalog.resources_id = 7;
    session.resource_catalog.set_names({"Ore", "Water"});

    const kcan::StreamSetupResult result =
        manager.add_resource_streams(session, operations);
    assert(result.ready);
    assert(result.rollback_succeeded);
    assert(session.resource_catalog.streams.size() == 4);
    assert(session.resource_streams.size() == 4);
    assert((operations.rated_streams ==
            std::vector<std::uint64_t>{100, 101, 102, 103}));
    assert(operations.argument_counts.size() == 4);
    for (std::size_t count : operations.argument_counts) {
        assert(count == 2);
    }
    assert(operations.added_streams[0] ==
           std::make_pair(std::string("SpaceCenter"),
                          std::string("Resources_Amount")));
    assert(operations.added_streams[1] ==
           std::make_pair(std::string("SpaceCenter"),
                          std::string("Resources_Max")));
    assert((operations.arguments_by_stream[0][0] ==
            std::vector<std::uint8_t>{7}));
    assert((operations.arguments_by_stream[0][1] ==
            std::vector<std::uint8_t>{3, 'O', 'r', 'e'}));
}

void test_zero_stream_id_lifecycle() {
    kcan::VesselSession session;
    kcan::VesselStreamManager manager;
    FakeStreamOperations operations;
    operations.next_stream_id = 0;
    operations.failed_remove_id = kcan::kInvalidStreamId;

    const kcan::StreamSetupResult setup =
        manager.add_required_flight_streams(
            session, 42, 99, operations);
    assert(setup.ready);
    assert(session.flight_streams.find(kcan::FeatureKind::FlightAltitude) == 0);
    assert(session.flight_streams.find(kcan::FeatureKind::FlightSpeed) == 1);

    assert(session.remove_vessel_streams(operations));
    assert((operations.removed_streams ==
            std::vector<std::uint64_t>{0, 1}));
}

void test_vessel_stream_configuration() {
    kcan::VesselSession session;
    kcan::VesselStreamManager manager;
    FakeStreamOperations stream_operations;
    FakeVesselConfigurationOperations configuration_operations;

    assert(kcan::configure_vessel(
        session, 42, stream_operations, manager,
        configuration_operations));
    assert(session.active_vessel_id == 42);
    assert(session.flight_streams_added);
    assert(session.control_bridge.control_object_id == 77);
#ifdef KCAN_FEATURE_NAVBALL
    assert(session.navball_reference_frame_id == 88);
    assert(session.navball_streams.size() == 10);
#else
    assert(session.navball_reference_frame_id == 0);
    assert(session.navball_streams.size() == 0);
#endif
    // Steps run in list order; each one invokes only its own procedures.
    std::vector<std::string> expected_procedures;
#if defined(KCAN_FEATURE_FLIGHT_TELEMETRY) || defined(KCAN_FEATURE_READOUT)
    expected_procedures.push_back("Vessel_Flight");
    expected_procedures.push_back("Vessel_get_SurfaceSpeedReferenceFrame");
    expected_procedures.push_back("Vessel_get_ReferenceFrame");
    expected_procedures.push_back("ReferenceFrame_static_CreateHybrid");
    const std::size_t hybrid_call = expected_procedures.size() - 1;
    expected_procedures.push_back("Vessel_Flight");
    const std::size_t surface_flight_call = expected_procedures.size() - 1;
#endif
#ifdef KCAN_FEATURE_READOUT
    expected_procedures.push_back("Vessel_get_Orbit");
    expected_procedures.push_back("Vessel_get_TargetSpeedReferenceFrame");
    expected_procedures.push_back("ReferenceFrame_static_CreateHybrid");
    const std::size_t target_hybrid_call = expected_procedures.size() - 1;
    expected_procedures.push_back("Vessel_Flight");
    assert(session.readout_hybrid_frame_id == 95);
    assert(session.readout_target_flight_id == 96);
    assert(session.readout_streams.size() == 10);
#endif
    expected_procedures.push_back("Vessel_get_Control");
    expected_procedures.push_back("Control_GetActionGroup");
#ifdef KCAN_FEATURE_NAVBALL
    expected_procedures.push_back("Vessel_get_ReferenceFrame");
    expected_procedures.push_back("Vessel_Flight");
    const std::size_t navball_flight_call = expected_procedures.size() - 1;
#endif
#ifdef KCAN_FEATURE_RESOURCE_STREAMS
    // The fake cannot list resources, so the catalog stays empty.
    expected_procedures.push_back("Vessel_get_Resources");
#endif
    assert(configuration_operations.invoked_procedures ==
           expected_procedures);
#ifdef KCAN_FEATURE_FLIGHT_TELEMETRY
    assert((configuration_operations.invoked_arguments[hybrid_call] ==
            std::vector<std::vector<std::uint8_t>>{{88}, {88}, {90}}));
    assert(session.surface_hybrid_frame_id == 92);
    assert((configuration_operations.invoked_arguments[surface_flight_call] ==
            std::vector<std::vector<std::uint8_t>>{
                std::vector<std::uint8_t>{42},
                std::vector<std::uint8_t>{92}}));
    assert((stream_operations.arguments_by_stream[0] ==
            std::vector<std::vector<std::uint8_t>>{
                std::vector<std::uint8_t>{89}}));
    assert((stream_operations.arguments_by_stream[1] ==
            std::vector<std::vector<std::uint8_t>>{
                std::vector<std::uint8_t>{91}}));
#endif
#ifdef KCAN_FEATURE_READOUT
    assert((configuration_operations.invoked_arguments[target_hybrid_call] ==
            std::vector<std::vector<std::uint8_t>>{{88}, {88}, {93}}));
#endif
#ifdef KCAN_FEATURE_NAVBALL
    assert((configuration_operations.invoked_arguments[navball_flight_call] ==
            std::vector<std::vector<std::uint8_t>>{
                std::vector<std::uint8_t>{42},
                std::vector<std::uint8_t>{88}}));
#endif
    assert(configuration_operations.publish_count == 1);
    assert(configuration_operations.published_names.empty());
    assert(configuration_operations.published_generation == 1);
}

void test_hybrid_frame_cleanup_on_setup_failure() {
#ifdef KCAN_FEATURE_FLIGHT_TELEMETRY
    kcan::VesselSession session;
    kcan::VesselStreamManager manager;
    FakeStreamOperations streams;
    FakeVesselConfigurationOperations config;
    streams.failed_add_procedure = "Flight_get_MeanAltitude";
    assert(!kcan::configure_vessel(session, 42, streams, manager, config));
    assert(config.invoked_procedures.back() == "ReferenceFrame_Remove");
    assert((config.invoked_arguments.back() ==
            std::vector<std::vector<std::uint8_t>>{{92}}));
    assert(session.surface_hybrid_frame_id == 0);
#endif
}

}  // namespace

void can_set_flight_value(CanFlightValue, std::int64_t) {}
void can_clear_flight_value(CanFlightValue) {}
bool can_set_readout_value(kcan::ReadoutValue, double) { return true; }
bool can_clear_readout_value(kcan::ReadoutValue) { return true; }
bool can_publish_resource_value(const kcan::ResourceValue&) { return true; }
void can_set_navball_status(
    const kcan::NavballStatus&, kcan::NavballStatusField) {}
void can_clear_navball_status(kcan::NavballStatusField) {}
bool can_set_navball_direction(
    std::uint16_t, const kcan::NormalizedVector3&) { return true; }
bool can_clear_navball_direction(std::uint16_t) { return true; }

int main() {
    test_hybrid_frame_cleanup_on_setup_failure();
    test_required_and_optional_flight_streams();
    test_resource_stream_rollback();
    test_zero_stream_id_lifecycle();
    test_resource_stream_setup();
    test_vessel_stream_configuration();
}
