/*
 * MCU-independent KCAN system status module.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "status_module.h"

namespace kcan::modules {

const char* scene_name(Scene scene) {
    switch (scene) {
        case Scene::SpaceCenter: return "Space Center";
        case Scene::Flight: return "Flight";
        case Scene::TrackingStation: return "Tracking Station";
        case Scene::EditorVAB: return "VAB";
        case Scene::EditorSPH: return "SPH";
        case Scene::MissionBuilder: return "Mission Builder";
        case Scene::AstronautComplex: return "Astronaut Complex";
        case Scene::MissionControl: return "Mission Control";
        case Scene::ResearchAndDevelopment: return "R&D";
        case Scene::Administration: return "Administration";
    }
    return "Unknown";
}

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

    kcan::SceneChange change = {};
    if (kcan::decode_scene_change(frame, change)) {
        scene_known_ = true;
        scene_ = change.scene;
        return true;
    }
    kcan::ControllerStatus status = {};
    if (kcan::decode_controller_status(frame, status)) {
        heartbeat_.mark(now_ms_);
        last_heartbeat_ms_ = now_ms_;
        // The heartbeat also says whether the controller knows the scene; it
        // cannot tell us which one, so only a scene change sets it.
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
    out.heartbeat_age_ms = heartbeat_.seen() ? now_ms_ - last_heartbeat_ms_ : 0;
    out.frames_per_second = frames_per_second_;
    out.bus = bus_;
    return out;
}

}  // namespace kcan::modules
