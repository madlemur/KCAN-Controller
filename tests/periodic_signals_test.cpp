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
#ifndef KCAN_FEATURE_FLIGHT_TELEMETRY
    // Without flight telemetry the combined flight frames are not built.
    PeriodicSignalSender only_other_rows;
    FlightState empty_state;
    std::vector<Frame> sent;
    only_other_rows.send_due(
        empty_state.load(0), 0,
        [&](const Frame& frame, const char*) { sent.push_back(frame); });
    CHECK(sent.empty());
    return 0;
#else
    FlightState state;
    PeriodicSignalSender sender;
    std::vector<Frame> frames;
    auto emit = [&](const Frame& frame, const char*) { frames.push_back(frame); };

    // Nothing fresh: rows are due but all skip.
    CHECK(sender.any_due(0));
    CHECK(sender.send_due(state.load(0), 0, emit));
    CHECK(frames.empty());
    CHECK(!sender.any_due(periodic_signals_detail::kFlightPeriodMs - 1));
    CHECK(sender.any_due(periodic_signals_detail::kFlightPeriodMs));

    // A combined frame needs all of its fields fresh.
    state.set_altitude(1000, 1000);
    state.set_speed(500, 1000);
    CHECK(sender.send_due(state.load(1000), 1000, emit));
    const std::size_t partial = frames.size();
    state.set_vertical_speed(-20, 1000);
    CHECK(sender.send_due(state.load(1000), 1000 + periodic_signals_detail::kFlightPeriodMs, emit));
    CHECK(frames.size() > partial);

    // Values expire after the freshness window.
    frames.clear();
    const std::uint32_t late = 1000 + FlightState::kFreshnessTimeoutMs + 1;
    CHECK(sender.send_due(state.load(late), late, emit));
    CHECK(frames.empty());

    // Snapshot replies send immediately and ignore timing.
    state.set_altitude(1, late);
    state.set_speed(1, late);
    state.set_vertical_speed(1, late);
    frames.clear();
    CHECK(PeriodicSignalSender::send_group(state.load(late), SnapshotGroup::Flight, emit));
    CHECK(!frames.empty());
    return 0;
#endif
}
