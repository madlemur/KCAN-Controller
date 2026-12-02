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
#include <vector>

namespace {

class FakeStreamOperations final : public kcan::StreamOperations {
public:
    bool add_stream(
        const char*,
        const char*,
        const std::vector<std::vector<std::uint8_t>>&,
        std::uint64_t& stream_id) override {
        stream_id = ++last_stream_id;
        ++add_count;
        return true;
    }
    bool remove_stream(std::uint64_t) override { return true; }
    bool set_stream_rate(std::uint64_t, float) override { return true; }

    std::uint64_t last_stream_id = 300;
    std::uint32_t add_count = 0;
};

std::vector<std::uint8_t> encode_double(double value) {
    std::vector<std::uint8_t> bytes(sizeof(value));
    std::memcpy(bytes.data(), &value, sizeof(value));
    return bytes;
}

}  // namespace

void can_set_flight_altitude(std::uint32_t) {}
void can_set_flight_speed(std::uint32_t) {}
void can_set_flight_vertical_speed(std::int32_t) {}
void can_set_maneuver_delta_v_cm_per_s(std::uint32_t) {}
void can_set_current_stage(std::uint8_t) {}

int main() {
    kcan::VesselSession vessel;
    FakeStreamOperations operations;
    kcan::features::FlightTelemetryFeature flight;

    bool rollback = true;
    assert(flight.configure(100, 42, vessel, operations, &rollback));
    assert(rollback);
    assert(operations.add_count == 3);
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

    std::vector<std::uint8_t> stage;
    krpc::append_varint(stage, 3);
    const kcan::features::ManeuverUpdate stage_update =
        maneuver.decode(kcan::FeatureKind::ControlStage, stage, false);
    assert(stage_update.valid && stage_update.stage == 3);
}
