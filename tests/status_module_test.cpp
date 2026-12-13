/*
 * KCAN status module tests.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "status_module.h"

#include <cassert>
#include <cstdint>
#include <cstring>

namespace {

using kcan::Freshness;
using kcan::modules::BusCounters;
using kcan::modules::BusState;
using kcan::modules::StatusModule;

/// Encode a scene frame, asserting that the requested scene is encodable.
kcan::Frame scene_frame(kcan::Scene scene) {
    kcan::Frame frame = {};
    bool ok = kcan::encode_scene_status({scene}, frame);
    assert(ok);
    (void)ok;
    return frame;
}

/// Encode a Flight or Unknown scene-status heartbeat.
kcan::Frame heartbeat_frame(bool scene_known = true) {
    kcan::Frame frame = {};
    bool ok = kcan::encode_scene_status(
        {scene_known ? kcan::Scene::Flight : kcan::Scene::Unknown}, frame);
    assert(ok);
    (void)ok;
    return frame;
}

/// Check initial scene uncertainty and subsequent scene updates.
void scene_is_unknown_until_a_scene_change() {
    StatusModule module;
    module.tick(0);
    assert(!module.snapshot().scene_known);

    assert(module.on_frame(scene_frame(kcan::Scene::Flight)));
    auto snapshot = module.snapshot();
    assert(snapshot.scene_known);
    assert(snapshot.scene == kcan::Scene::Flight);

    assert(module.on_frame(scene_frame(kcan::Scene::EditorVAB)));
    assert(module.snapshot().scene == kcan::Scene::EditorVAB);
}

/// Check unseen, fresh, stale, and alarm heartbeat states at their boundaries.
void heartbeat_ages_from_fresh_to_alarm() {
    StatusModule module;
    module.tick(0);
    assert(module.snapshot().heartbeat == Freshness::Alarm);

    module.tick(100);
    assert(module.on_frame(heartbeat_frame()));
    assert(module.snapshot().heartbeat == Freshness::Fresh);

    module.tick(100 + StatusModule::kHeartbeatFreshMs);
    auto snapshot = module.snapshot();
    assert(snapshot.heartbeat == Freshness::Stale);
    assert(snapshot.heartbeat_age_ms == StatusModule::kHeartbeatFreshMs);

    module.tick(100 + StatusModule::kHeartbeatAlarmMs);
    assert(module.snapshot().heartbeat == Freshness::Alarm);
}

/// Check that a heartbeat also supplies the current scene.
void heartbeat_sets_the_scene() {
    StatusModule module;
    module.tick(0);
    assert(module.on_frame(heartbeat_frame()));
    assert(module.snapshot().scene_known);
    assert(module.snapshot().scene == kcan::Scene::Flight);
}

/// Check that an Unknown heartbeat clears scene availability.
void unknown_scene_heartbeat_clears_the_previous_scene() {
    StatusModule module;
    module.tick(0);
    assert(module.on_frame(scene_frame(kcan::Scene::SpaceCenter)));
    assert(module.snapshot().scene_known);
    assert(module.on_frame(heartbeat_frame(false)));
    assert(!module.snapshot().scene_known);

    assert(module.on_frame(heartbeat_frame(true)));
    assert(module.snapshot().scene_known);
    assert(module.snapshot().scene == kcan::Scene::Flight);
}

/// Check that unrelated frames count and completed windows replace the rate.
void frame_rate_counts_every_frame_per_window() {
    StatusModule module;
    module.tick(1000);

    kcan::Frame unrelated = {};
    unrelated.id = 0x1FFFFFFF;
    for (int i = 0; i < 40; ++i) {
        assert(!module.on_frame(unrelated));
    }
    assert(module.snapshot().frames_per_second == 0);

    module.tick(2000);
    assert(module.snapshot().frames_per_second == 40);

    module.tick(3000);
    assert(module.snapshot().frames_per_second == 0);
}

/// Check that explicitly ignored frames contribute to the rate.
void ignored_frames_count_toward_the_rate() {
    StatusModule module;
    module.tick(0);
    for (int i = 0; i < 5; ++i) {
        module.on_ignored_frame();
    }
    module.tick(1000);
    assert(module.snapshot().frames_per_second == 5);
}

/// Check that long rate windows scale counts by elapsed time.
void frame_rate_scales_when_ticks_are_slow() {
    StatusModule module;
    module.tick(0);
    kcan::Frame unrelated = {};
    for (int i = 0; i < 30; ++i) {
        module.on_frame(unrelated);
    }
    module.tick(2000);
    assert(module.snapshot().frames_per_second == 15);
}

/// Check heartbeat age and freshness across a 32-bit clock wrap.
void rate_and_heartbeat_survive_clock_wrap() {
    StatusModule module;
    module.tick(0xFFFFFF00U);
    module.on_frame(heartbeat_frame());
    module.tick(0x00000100U);
    auto snapshot = module.snapshot();
    assert(snapshot.heartbeat == Freshness::Fresh);
    assert(snapshot.heartbeat_age_ms == 0x200U);
}

/// Check that supplied bus status and counters appear in snapshots.
void bus_counters_pass_through() {
    StatusModule module;
    assert(module.snapshot().bus.state == BusState::Unknown);

    BusCounters counters;
    counters.state = BusState::ErrorPassive;
    counters.tx_errors = 130;
    counters.rx_errors = 7;
    counters.rx_missed = 3;
    module.set_bus_counters(counters);

    auto snapshot = module.snapshot();
    assert(snapshot.bus.state == BusState::ErrorPassive);
    assert(snapshot.bus.tx_errors == 130);
    assert(snapshot.bus.rx_errors == 7);
    assert(snapshot.bus.rx_missed == 3);
}

/// Check that each enumerated scene through Administration has a known name.
void names_cover_every_scene() {
    for (std::uint8_t i = 0;
         i <= static_cast<std::uint8_t>(kcan::Scene::Administration); ++i) {
        const char* name =
            kcan::scene_name(static_cast<kcan::Scene>(i));
        assert(name != nullptr && std::strcmp(name, "Unknown") != 0);
    }
}

}  // namespace

/// Run the status module host checks.
int main() {
    scene_is_unknown_until_a_scene_change();
    heartbeat_ages_from_fresh_to_alarm();
    heartbeat_sets_the_scene();
    unknown_scene_heartbeat_clears_the_previous_scene();
    frame_rate_counts_every_frame_per_window();
    ignored_frames_count_toward_the_rate();
    frame_rate_scales_when_ticks_are_slow();
    rate_and_heartbeat_survive_clock_wrap();
    bus_counters_pass_through();
    names_cover_every_scene();
    return 0;
}
