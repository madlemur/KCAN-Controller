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

const char* scene_name(Scene scene);
const char* bus_state_name(BusState state);

class StatusModule {
public:
    // Counts every frame toward the bus rate; returns true only when the frame
    // updated the scene or the heartbeat.
    bool on_frame(const kcan::Frame& frame);

    // Counts a frame this module cannot use (standard-ID or remote frames).
    void on_ignored_frame();

    // Call with the current millisecond time before on_frame() and snapshot().
    void tick(std::uint32_t now_ms);

    void set_bus_counters(const BusCounters& counters);

    StatusSnapshot snapshot() const;

    // The controller sends its status once per second.
    static constexpr std::uint32_t kHeartbeatFreshMs = 2500;
    static constexpr std::uint32_t kHeartbeatAlarmMs = 5000;

private:
    static constexpr std::uint32_t kRateWindowMs = 1000;

    bool scene_known_ = false;
    Scene scene_ = Scene::SpaceCenter;
    kcan::SignalFreshness heartbeat_{kHeartbeatFreshMs, kHeartbeatAlarmMs};
    std::uint32_t last_heartbeat_ms_ = 0;
    std::uint32_t now_ms_ = 0;
    std::uint32_t window_start_ms_ = 0;
    std::uint32_t window_frames_ = 0;
    std::uint32_t frames_per_second_ = 0;
    bool clock_started_ = false;
    BusCounters bus_;
};

}  // namespace kcan::modules
