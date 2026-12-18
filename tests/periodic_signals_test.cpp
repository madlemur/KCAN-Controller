#include "can/periodic_signals.h"
#include "can/heartbeat_schedule.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(cond)                                                      \
    do {                                                                 \
        if (!(cond)) {                                                   \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                \
        }                                                                \
    } while (0)

using namespace kcan;

/// Checks periodic timing, freshness filtering, and equivalent snapshot groups.
int main() {
    CHECK(select_mcp2515_tx_buffer(0, true) == 2);
    CHECK(select_mcp2515_tx_buffer(0x40, true) == -1);
    CHECK(select_mcp2515_tx_buffer(0x14, true) == 2);
    CHECK(select_mcp2515_tx_buffer(0x40, false) == 0);
    CHECK(select_mcp2515_tx_buffer(0x44, false) == 1);
    CHECK(select_mcp2515_tx_buffer(0x14, false) == -1);
    HeartbeatSchedule heartbeat;
    CHECK(heartbeat.due(Scene::Unknown, 0));
    heartbeat.attempted(Scene::Unknown, 0);
    heartbeat.sent();
    CHECK(!heartbeat.due(Scene::Unknown, 999));
    CHECK(heartbeat.due(Scene::Unknown, 1000));
    heartbeat.attempted(Scene::Unknown, 1000);
    CHECK(!heartbeat.due(Scene::Unknown, 1049));
    CHECK(heartbeat.due(Scene::Unknown, 1050));
    heartbeat.attempted(Scene::Unknown, 1050);
    heartbeat.sent();
    CHECK(!heartbeat.due(Scene::Unknown, 1100));
    CHECK(heartbeat.due(Scene::Flight, 1100));
    heartbeat.attempted(Scene::Flight, 1100);
    heartbeat.sent();
    CHECK(!heartbeat.due(Scene::Flight, 2099));
    CHECK(heartbeat.due(Scene::Flight, 2100));

    FlightState state;
    PeriodicSignalSender sender;
    std::vector<Frame> frames;
    /// Captures encoded frames without sending them to CAN hardware.
    auto emit = [&](const Frame& frame, const char*) { frames.push_back(frame); };

    // Missing readout values are sent as unavailable.
    CHECK(sender.any_due(0));
    CHECK(sender.send_due(state.load(0), 0, emit));
    CHECK(frames.size() == kReadoutValueCount);
    for (const Frame& frame : frames) {
        ReadoutTelemetry reading{};
        CHECK(decode_readout_telemetry(frame, reading));
        CHECK(!reading.available);
    }
    frames.clear();
    CHECK(!sender.any_due(periodic_signals_detail::kFlightPeriodMs - 1));
    CHECK(sender.any_due(periodic_signals_detail::kFlightPeriodMs));

    // A combined frame needs all of its fields fresh.
    state.set_altitude(1000, 1000);
    CHECK(state.set_readout(ReadoutValue::Periapsis, -200.5, 1000));
    CHECK(sender.send_due(state.load(1000), 1000, emit));
    bool found_periapsis = false;
    for (const Frame& frame : frames) {
        ReadoutTelemetry reading{};
        if (decode_readout_telemetry(frame, reading) &&
            reading.value == ReadoutValue::Periapsis) {
            CHECK(reading.available && reading.measurement == -200.5);
            found_periapsis = true;
        }
    }
    CHECK(found_periapsis);
    const std::size_t partial = frames.size();
    state.set_vertical_speed(-20, 1000);
    CHECK(sender.send_due(state.load(1000), 1000 + periodic_signals_detail::kFlightPeriodMs, emit));
    CHECK(frames.size() > partial);

    // Values expire after the freshness window.
    frames.clear();
    const std::uint32_t late = 1000 + FlightState::kFreshnessTimeoutMs + 1;
    CHECK(sender.send_due(state.load(late), late, emit));
    CHECK(frames.size() == kReadoutValueCount);
    for (const Frame& frame : frames) {
        ReadoutTelemetry reading{};
        CHECK(decode_readout_telemetry(frame, reading));
        CHECK(!reading.available);
    }

    // Snapshot replies send immediately and ignore timing.
    state.set_altitude(1, late);
    state.set_vertical_speed(1, late);
    frames.clear();
    CHECK(PeriodicSignalSender::send_group(state.load(late), SnapshotGroup::Flight, emit));
    CHECK(!frames.empty());

    // Every fresh periodic row is sent, and group replies contain the same frames.
    FlightState complete;
    complete.set_altitude(100, 100);
    complete.set_vertical_speed(-30, 100);
    complete.set_maneuver_delta_v(400, 100);
    complete.set_stage(3, 100);
    const NavballStatus status{true, false, true};
    complete.set_navball_status(status, NavballStatusField::Sas, 100);
    complete.set_navball_status(status, NavballStatusField::Rcs, 100);
    complete.set_navball_status(status, NavballStatusField::Target, 100);
    for (const auto id : kNavballMarkerSignalIds) {
        CHECK(complete.set_navball_direction(id, {1, 0, 0}, 100));
    }
    const FlightSnapshot snapshot = complete.load(100);
    PeriodicSignalSender complete_sender;
    frames.clear();
    CHECK(complete_sender.send_due(snapshot, 100, emit));
    const std::vector<Frame> periodic = frames;
    bool found_flight_readout = false;
    bool found_surface_speed = false;
    for (const Frame& frame : periodic) {
        CHECK(frame.id != 0x08010001U);
        NavballFlightReadout flight_readout{};
        if (decode_navball_flight_readout(frame, flight_readout)) {
            found_flight_readout =
                flight_readout.altitude_cm == 100 &&
                flight_readout.vertical_speed_cm_per_s == -30;
        }
        ReadoutTelemetry reading{};
        if (decode_readout_telemetry(frame, reading) &&
            reading.value == ReadoutValue::SurfaceSpeed) {
            found_surface_speed = true;
        }
    }
    CHECK(found_flight_readout && found_surface_speed);
    frames.clear();
    for (const auto group : {SnapshotGroup::Flight, SnapshotGroup::Navball,
                             SnapshotGroup::Maneuver}) {
        CHECK(PeriodicSignalSender::send_group(snapshot, group, emit));
    }
    CHECK(frames.size() == periodic.size());
    for (const Frame& expected : frames) {
        CHECK(std::find_if(periodic.begin(), periodic.end(), [&](const Frame& actual) {
            return actual.id == expected.id && actual.length == expected.length &&
                   std::equal(actual.data, actual.data + actual.length, expected.data);
        }) != periodic.end());
    }
    frames.clear();
    CHECK(complete_sender.send_due(snapshot, 100 + periodic_signals_detail::kFlightPeriodMs - 1, emit));
    CHECK(frames.empty());
    CHECK(complete_sender.send_due(snapshot, 100 + periodic_signals_detail::kFlightPeriodMs, emit));
    CHECK(frames.size() == periodic.size());
    for (std::size_t i = 0; i < frames.size(); ++i) {
        CHECK(frames[i].id == periodic[i].id);
    }
    return 0;
}
