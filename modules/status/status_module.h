/*
 * MCU-independent KCAN system status module. Receive-only: it tracks the
 * current scene and the health of the CAN bus, and never shows flight data.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/freshness.h"
#include "kcan/protocol.h"

#include <cstdint>

namespace kcan::modules {

// Error state of the local CAN peripheral, supplied by the hardware driver.
enum class BusState : std::uint8_t {
    Unknown,  // The driver has not reported yet.
    Active,
    ErrorPassive,
    BusOff,
};

struct BusCounters {
    BusState state = BusState::Unknown;
    std::uint16_t tx_errors = 0;
    std::uint16_t rx_errors = 0;
    std::uint32_t rx_missed = 0;  // Frames lost to a full receive buffer.
};

struct StatusSnapshot {
    bool scene_known = false;
    Scene scene = Scene::SpaceCenter;
    // Heartbeat from the controller's periodic status frame.
    Freshness heartbeat = Freshness::Alarm;
    bool heartbeat_seen = false;
    std::uint32_t heartbeat_age_ms = 0;  // Valid once a heartbeat was seen.
    std::uint32_t frames_per_second = 0;  // All frames in the last full second.
    BusCounters bus;
};

/// Return a static display name, using "Unknown" for unrecognized values.
const char* bus_state_name(BusState state);

class StatusModule {
public:
    /// Count a frame and update the scene and heartbeat if it decodes as a
    /// scene-status frame. Returns false for malformed or unrelated frames.
    /// The heartbeat timestamp is taken from the most recent tick.
    bool on_frame(const kcan::Frame& frame);

    /// Count a frame that the caller cannot pass to on_frame.
    void on_ignored_frame();

    /// Update the clock and, after at least one second, publish the average
    /// frame rate since the previous window. Call before on_frame and snapshot.
    /// The first call starts the window; rate division truncates.
    void tick(std::uint32_t now_ms);

    /// Replace the externally supplied local CAN state and counters.
    void set_bus_counters(const BusCounters& counters);

    /// Copy the current scene, heartbeat age, last completed rate, and counters.
    /// An expired heartbeat does not clear the last known scene.
    StatusSnapshot snapshot() const;

    // The controller sends its status once per second.
    static constexpr std::uint32_t kHeartbeatFreshMs = 2500;
    static constexpr std::uint32_t kHeartbeatAlarmMs = 5000;

private:
    static constexpr std::uint32_t kRateWindowMs = 1000;

    bool scene_known_ = false;
    Scene scene_ = Scene::SpaceCenter;
    kcan::SignalFreshness heartbeat_{kHeartbeatFreshMs, kHeartbeatAlarmMs};
    std::uint32_t now_ms_ = 0;
    std::uint32_t window_start_ms_ = 0;
    std::uint32_t window_frames_ = 0;
    std::uint32_t frames_per_second_ = 0;
    bool clock_started_ = false;
    BusCounters bus_;
};

}  // namespace kcan::modules
