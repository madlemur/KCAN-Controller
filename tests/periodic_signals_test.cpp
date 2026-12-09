#include "can/periodic_signals.h"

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

int main() {
    FlightState state;
    PeriodicSignalSender sender;
    std::vector<Frame> frames;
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
    state.set_speed(500, 1000);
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
    state.set_speed(1, late);
    state.set_vertical_speed(1, late);
    frames.clear();
    CHECK(PeriodicSignalSender::send_group(state.load(late), SnapshotGroup::Flight, emit));
    CHECK(!frames.empty());
    return 0;
}
