/*
 * KCAN status display tests: mono canvas and screen layout.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "mono_canvas.h"
#include "status_screen.h"

#include <cassert>
#include <cstdint>
#include <cstring>

namespace {

using kcan::Freshness;
using kcan::modules::BusState;
using kcan::modules::MonoCanvas;
using kcan::modules::StatusSnapshot;

constexpr int kWidth = 128;
constexpr int kHeight = 64;

struct Surface {
    std::uint8_t buffer[kWidth * kHeight / 8] = {};
    MonoCanvas canvas{kWidth, kHeight, buffer};
};

// True when rows [y, y + height) of the two canvases are identical.
bool same_rows(const MonoCanvas& a, const MonoCanvas& b, int y, int height) {
    for (int row = y; row < y + height; ++row) {
        for (int x = 0; x < kWidth; ++x) {
            if (a.pixel(x, row) != b.pixel(x, row)) {
                return false;
            }
        }
    }
    return true;
}

void pixels_use_ssd1306_page_layout() {
    Surface surface;
    surface.canvas.set_pixel(5, 10, true);
    // Row 10 is page 1, bit 2.
    assert(surface.buffer[1 * kWidth + 5] == (1U << 2));
    assert(surface.canvas.pixel(5, 10));
    surface.canvas.set_pixel(5, 10, false);
    assert(surface.buffer[1 * kWidth + 5] == 0);
}

void out_of_range_pixels_are_clipped() {
    Surface surface;
    surface.canvas.set_pixel(-1, 0, true);
    surface.canvas.set_pixel(kWidth, 0, true);
    surface.canvas.set_pixel(0, kHeight, true);
    surface.canvas.draw_text(kWidth - 2, kHeight - 2, "WWW", 3);
    assert(!surface.canvas.pixel(-1, 0));
    assert(!surface.canvas.pixel(kWidth, 0));
}

void text_scales_glyph_pixels() {
    Surface surface;
    // '-' is a middle bar: row 2, all three columns.
    const int end = surface.canvas.draw_text(0, 0, "-", 2);
    assert(end == 8);
    for (int x = 0; x < 6; ++x) {
        assert(surface.canvas.pixel(x, 4) && surface.canvas.pixel(x, 5));
        assert(!surface.canvas.pixel(x, 3) && !surface.canvas.pixel(x, 6));
    }
    assert(!surface.canvas.pixel(6, 4));
    assert(MonoCanvas::text_width(0, 2) == 0);
    assert(MonoCanvas::text_width(3, 2) == 22);
}

void scene_is_drawn_large_when_it_fits_and_small_otherwise() {
    StatusSnapshot snapshot;
    snapshot.scene_known = true;

    Surface actual;
    Surface expected;
    snapshot.scene = kcan::Scene::Flight;
    kcan::modules::render_status(snapshot, actual.canvas);
    expected.canvas.draw_text(0, 0, "Flight", 2);
    assert(same_rows(actual.canvas, expected.canvas, 0, 11));

    Surface long_name;
    Surface long_expected;
    snapshot.scene = kcan::Scene::AstronautComplex;
    kcan::modules::render_status(snapshot, long_name.canvas);
    long_expected.canvas.draw_text(0, 0, "Astronaut Complex", 1);
    assert(same_rows(long_name.canvas, long_expected.canvas, 0, 11));
}

void unknown_scene_shows_a_placeholder() {
    StatusSnapshot snapshot;
    Surface actual;
    Surface expected;
    kcan::modules::render_status(snapshot, actual.canvas);
    expected.canvas.draw_text(0, 0, "SCENE ?", 2);
    assert(same_rows(actual.canvas, expected.canvas, 0, 11));
}

void heartbeat_line_reflects_state() {
    struct Case {
        bool seen;
        Freshness freshness;
        std::uint32_t age_ms;
        const char* text;
    };
    const Case cases[] = {
        {false, Freshness::Alarm, 0, "CTRL NONE"},
        {true, Freshness::Fresh, 400, "CTRL OK 0.4S"},
        {true, Freshness::Stale, 3200, "CTRL STALE 3.2S"},
        {true, Freshness::Alarm, 6000, "CTRL LOST 6.0S"},
        {true, Freshness::Alarm, 200000, "CTRL LOST"},
    };
    for (const Case& c : cases) {
        StatusSnapshot snapshot;
        snapshot.heartbeat_seen = c.seen;
        snapshot.heartbeat = c.freshness;
        snapshot.heartbeat_age_ms = c.age_ms;
        Surface actual;
        Surface expected;
        kcan::modules::render_status(snapshot, actual.canvas);
        expected.canvas.draw_text(0, 14, c.text, 2);
        assert(same_rows(actual.canvas, expected.canvas, 14, 11));
    }
}

void bus_lines_show_counters_and_clamp_missed_frames() {
    StatusSnapshot snapshot;
    snapshot.bus.state = BusState::ErrorPassive;
    snapshot.frames_per_second = 123;
    snapshot.bus.tx_errors = 130;
    snapshot.bus.rx_errors = 7;
    snapshot.bus.rx_missed = 4000000;

    Surface actual;
    Surface expected;
    kcan::modules::render_status(snapshot, actual.canvas);
    expected.canvas.draw_text(0, 30, "BUS Error passive", 1);
    expected.canvas.draw_text(0, 38, "FRAMES/S 123", 1);
    expected.canvas.draw_text(0, 46, "ERR TX 130 RX 7 MISS 9999", 1);
    assert(same_rows(actual.canvas, expected.canvas, 30, 21));
}

}  // namespace

int main() {
    pixels_use_ssd1306_page_layout();
    out_of_range_pixels_are_clipped();
    text_scales_glyph_pixels();
    scene_is_drawn_large_when_it_fits_and_small_otherwise();
    unknown_scene_shows_a_placeholder();
    heartbeat_line_reflects_state();
    bus_lines_show_counters_and_clamp_missed_frames();
    return 0;
}
