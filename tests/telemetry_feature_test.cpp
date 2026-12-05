/*
 * KCAN Controller flight and maneuver feature tests.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/flight_telemetry.h"
#include "features/maneuver.h"
#include "krpc/wire.h"
#include "can_controller.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

class FakeStreamOperations final : public kcan::StreamOperations {
public:
    bool add_stream(
        const char*,
        const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments,
        std::uint64_t& stream_id) override {
        stream_id = ++last_stream_id;
        ++add_count;
        procedures.emplace_back(procedure);
        arguments_by_stream.push_back(arguments);
        return true;
    }
    bool remove_stream(std::uint64_t) override { return true; }
    bool set_stream_rate(std::uint64_t, float) override { return true; }

    std::uint64_t last_stream_id = 300;
    std::uint32_t add_count = 0;
    std::vector<std::string> procedures;
    std::vector<std::vector<std::vector<std::uint8_t>>> arguments_by_stream;
};

std::vector<std::uint8_t> encode_double(double value) {
    std::vector<std::uint8_t> bytes(sizeof(value));
    std::memcpy(bytes.data(), &value, sizeof(value));
    return bytes;
}

}  // namespace

void can_set_flight_value(CanFlightValue, std::int64_t) {}
void can_clear_flight_value(CanFlightValue) {}
bool can_clear_readout_value(kcan::ReadoutValue) { return true; }
bool can_clear_navball_direction(std::uint16_t) { return true; }

int main() {
    kcan::VesselSession vessel;
    vessel.navball_reference_frame_id = 77;
    FakeStreamOperations operations;
    kcan::features::FlightTelemetryFeature flight;

    bool rollback = true;
    assert(flight.configure(100, 101, 42, vessel, operations, &rollback));
    assert(rollback);
    assert(operations.add_count == 3);
    assert(operations.procedures[0] == "Flight_get_MeanAltitude");
    assert(operations.arguments_by_stream[0][0] ==
           std::vector<std::uint8_t>{100});
    assert(operations.arguments_by_stream[1][0] ==
           std::vector<std::uint8_t>{101});
    assert(vessel.flight_streams_added);
    assert(vessel.active_vessel_id == 42);

    const kcan::features::FlightTelemetryUpdate altitude =
        flight.decode(kcan::FeatureKind::FlightAltitude,
                      encode_double(1234.5), false);
    assert(altitude.valid &&
           altitude.kind ==
               kcan::features::FlightTelemetryUpdate::Kind::Altitude &&
           altitude.value == 1234.5);

    kcan::features::ManeuverFeature maneuver;
    assert(maneuver.configure(88, vessel, operations));
    assert(vessel.flight_streams.route(304) ==
           kcan::FeatureKind::ControlStage);
    assert(vessel.flight_streams.route(305) ==
           kcan::FeatureKind::ControlNodes);

    std::vector<std::uint8_t> node;
    krpc::append_varint(node, 123);
    std::vector<std::uint8_t> node_list;
    krpc::append_bytes(node_list, 1, node);
    assert(maneuver.handle(
        kcan::FeatureKind::ControlNodes, node_list, false,
        vessel, operations));
    assert(operations.procedures[5] == "Node_get_DeltaV");
    const kcan::features::ManeuverUpdate delta_v =
        maneuver.decode(kcan::FeatureKind::ManeuverDeltaV,
                        encode_double(123.5), false);
    assert(delta_v.valid && delta_v.delta_v == 123.5);
#ifdef KCAN_FEATURE_NAVBALL
    const std::uint64_t maneuver_direction_stream =
        vessel.flight_streams.find(
            kcan::FeatureKind::NavballManeuverDirection);
    assert(maneuver_direction_stream != kcan::kInvalidStreamId);
    assert(vessel.flight_streams.route(maneuver_direction_stream) ==
           kcan::FeatureKind::NavballManeuverDirection);
    const std::size_t direction_index =
#ifdef KCAN_FEATURE_READOUT
        operations.procedures.size() - 2;
#else
        operations.procedures.size() - 1;
#endif
    assert(operations.procedures[direction_index] == "Node_Direction");
    assert((operations.arguments_by_stream[direction_index] ==
            std::vector<std::vector<std::uint8_t>>{
                std::vector<std::uint8_t>{123},
                std::vector<std::uint8_t>{77}}));

    kcan::VesselSession readouts_disabled;
    readouts_disabled.navball_reference_frame_id = 77;
    assert(maneuver.configure(
        90, readouts_disabled, operations, false));
    assert(!readouts_disabled.maneuver_telemetry_enabled);
    assert(readouts_disabled.flight_streams.find(
               kcan::FeatureKind::ControlStage) ==
           kcan::kInvalidStreamId);
    assert(maneuver.handle(
        kcan::FeatureKind::ControlNodes, node_list, false,
        readouts_disabled, operations));
    assert(readouts_disabled.flight_streams.find(
               kcan::FeatureKind::ManeuverDeltaV) ==
           kcan::kInvalidStreamId);
#ifdef KCAN_FEATURE_READOUT
    assert(readouts_disabled.flight_streams.find(
               kcan::FeatureKind::ReadoutManeuverTime) !=
           kcan::kInvalidStreamId);
#endif
    assert(readouts_disabled.flight_streams.find(
               kcan::FeatureKind::NavballManeuverDirection) !=
           kcan::kInvalidStreamId);
#ifdef KCAN_FEATURE_READOUT
    assert(operations.procedures[operations.procedures.size() - 2] ==
           "Node_Direction");
#else
    assert(operations.procedures.back() == "Node_Direction");
#endif
#endif
#ifdef KCAN_FEATURE_READOUT
    {
        kcan::VesselSession readout_only;
        assert(maneuver.configure(90, readout_only, operations, false));
        assert(maneuver.handle(kcan::FeatureKind::ControlNodes, node_list,
                               false, readout_only, operations));
        assert(readout_only.flight_streams.find(
                   kcan::FeatureKind::ReadoutManeuverTime) !=
               kcan::kInvalidStreamId);
        assert(operations.procedures.back() == "Node_get_TimeTo");
        assert(maneuver.handle(kcan::FeatureKind::ControlNodes, {}, true,
                               readout_only, operations));
        assert(readout_only.flight_streams.find(
                   kcan::FeatureKind::ReadoutManeuverTime) ==
               kcan::kInvalidStreamId);
    }
#endif

    std::vector<std::uint8_t> stage;
    krpc::append_varint(stage, 6);
    const kcan::features::ManeuverUpdate stage_update =
        maneuver.decode(kcan::FeatureKind::ControlStage, stage, false);
    assert(stage_update.valid && stage_update.stage == 3);
    assert(!maneuver.decode(kcan::FeatureKind::ControlStage, {1}, false).valid);
    assert(maneuver.decode(kcan::FeatureKind::ControlStage, {0xfe, 0x03},
                           false).stage == 255);
    assert(!maneuver.decode(kcan::FeatureKind::ControlStage, {0x80, 0x04},
                            false).valid);
    assert(!maneuver.decode(kcan::FeatureKind::ControlStage, {6, 0},
                            false).valid);
    assert(maneuver.decode(kcan::FeatureKind::ControlNodes, node_list,
                           false).node_id == 123);
    assert(!maneuver.decode(kcan::FeatureKind::ControlNodes, {0x0a, 0x01, 0x80},
                            false).valid);
    auto invalid_list = node_list;
    krpc::append_bytes(invalid_list, 1, std::vector<std::uint8_t>{0x80});
    assert(!maneuver.decode(kcan::FeatureKind::ControlNodes, invalid_list,
                            false).valid);
}
