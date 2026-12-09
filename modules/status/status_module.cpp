/*
 * MCU-independent KCAN system status module.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "status_module.h"

namespace kcan::modules {

const char* bus_state_name(BusState state) {
    switch (state) {
        case BusState::Unknown: return "Unknown";
        case BusState::Active: return "Active";
        case BusState::ErrorPassive: return "Error passive";
        case BusState::BusOff: return "Bus off";
    }
    return "Unknown";
}

bool StatusModule::on_frame(const kcan::Frame& frame) {
    ++window_frames_;

    kcan::SceneStatus status = {};
    if (kcan::decode_scene_status(frame, status)) {
        heartbeat_.mark(now_ms_);
        scene_known_ = status.scene != kcan::Scene::Unknown;
        scene_ = status.scene;
        return true;
    }
    return false;
}

void StatusModule::on_ignored_frame() {
    ++window_frames_;
}

void StatusModule::tick(std::uint32_t now_ms) {
    now_ms_ = now_ms;
    if (!clock_started_) {
        clock_started_ = true;
        window_start_ms_ = now_ms;
        return;
    }
    if (now_ms - window_start_ms_ >= kRateWindowMs) {
        // Scale in case ticks are slower than the window.
        const std::uint32_t elapsed = now_ms - window_start_ms_;
        frames_per_second_ = static_cast<std::uint32_t>(
            static_cast<std::uint64_t>(window_frames_) * 1000U / elapsed);
        window_frames_ = 0;
        window_start_ms_ = now_ms;
    }
}

void StatusModule::set_bus_counters(const BusCounters& counters) {
    bus_ = counters;
}

StatusSnapshot StatusModule::snapshot() const {
    StatusSnapshot out;
    out.scene_known = scene_known_;
    out.scene = scene_;
    out.heartbeat = heartbeat_.state(now_ms_);
    out.heartbeat_seen = heartbeat_.seen();
    out.heartbeat_age_ms = heartbeat_.age(now_ms_);
    out.frames_per_second = frames_per_second_;
    out.bus = bus_;
    return out;
}

}  // namespace kcan::modules
