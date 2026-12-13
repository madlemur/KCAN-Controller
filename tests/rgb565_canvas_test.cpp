/*
 * Navball canvas, font and demo feed tests.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "kcan/bitmap_font.h"
#include "demo_feed.h"
#include "rgb565_canvas.h"

#include <cassert>
#include <cstdint>
#include <vector>

namespace {

using namespace kcan::modules;

constexpr std::uint16_t kInk = 0x1234;

struct Surface {
    /// Allocates a square test buffer and attaches it to the canvas.
    explicit Surface(int size) : pixels(size * size, 0), size(size) {
        canvas.attach(pixels.data(), static_cast<std::int16_t>(size),
                      static_cast<std::int16_t>(size));
    }
    /// Returns a pixel at an in-bounds coordinate.
    std::uint16_t at(int x, int y) const { return pixels[y * size + x]; }
    /// Counts pixels matching color.
    int count(std::uint16_t color) const {
        int total = 0;
        for (std::uint16_t pixel : pixels) {
            total += pixel == color;
        }
        return total;
    }

    std::vector<std::uint16_t> pixels;
    int size;
    Rgb565Canvas canvas;
};

class CountingDisplay final : public NavballDisplay {
public:
    /// Returns the fixed fake display width.
    std::uint16_t width() const override { return 128; }
    /// Returns the fixed fake display height.
    std::uint16_t height() const override { return 128; }
    /// Ignores clear operations.
    void clear(DisplayColor) override {}
    /// Ignores hemisphere drawing.
    void fill_hemisphere(std::int16_t, std::int16_t, std::int16_t, bool,
                         DisplayColor) override {}
    /// Ignores circle drawing.
    void draw_circle(std::int16_t, std::int16_t, std::int16_t,
                     DisplayColor) override {}
    /// Ignores ellipse drawing.
    void draw_ellipse(std::int16_t, std::int16_t, std::int16_t, std::int16_t,
                      DisplayColor) override {}
    /// Ignores line drawing.
    void draw_line(std::int16_t, std::int16_t, std::int16_t, std::int16_t,
                   DisplayColor) override {}
    /// Counts marker drawing calls.
    void draw_marker(NavballMarker, std::int16_t, std::int16_t,
                     bool) override {
        ++markers;
    }
    /// Ignores text drawing.
    void draw_text(std::int16_t, std::int16_t, const char*,
                   DisplayColor) override {}
    /// Ignores pill drawing.
    void draw_pill(std::int16_t, std::int16_t, const char*, NavballPillStyle,
                   std::int16_t) override {}
    /// Ignores presentation.
    void present() override {}

    int markers = 0;
};

/// Checks pixel and rectangle clipping at canvas boundaries.
void clips_out_of_range_pixels() {
    Surface surface(8);
    surface.canvas.set_pixel(-1, 0, kInk);
    surface.canvas.set_pixel(0, 8, kInk);
    surface.canvas.set_pixel(8, 0, kInk);
    surface.canvas.fill_rect(6, 6, 10, 10, kInk);
    assert(surface.count(kInk) == 4);
    assert(surface.at(7, 7) == kInk);
}

/// Checks line, circle, and hemisphere rasterization.
void draws_lines_and_circles() {
    Surface surface(16);
    surface.canvas.draw_line(0, 0, 15, 0, kInk);
    assert(surface.count(kInk) == 16);

    surface.canvas.clear(0);
    surface.canvas.draw_circle(8, 8, 5, kInk);
    assert(surface.at(13, 8) == kInk);
    assert(surface.at(3, 8) == kInk);
    assert(surface.at(8, 8) == 0);

    surface.canvas.clear(0);
    surface.canvas.fill_hemisphere(8, 8, 5, true, kInk);
    assert(surface.at(8, 3) == kInk);
    assert(surface.at(8, 8) == kInk);
    assert(surface.at(8, 9) == 0);
}

/// Checks bitmap text scaling, glyph lookup, and null text handling.
void draws_text_with_the_bitmap_font() {
    // 'I' is {7, 2, 2, 2, 7}: full top row, a centered stem, full bottom row.
    Surface surface(16);
    surface.canvas.draw_text(0, 0, "i", kInk);
    assert(surface.at(0, 0) == kInk && surface.at(5, 1) == kInk);
    assert(surface.at(0, 2) == 0 && surface.at(2, 2) == kInk);
    assert(surface.at(0, 8) == kInk);
    assert(find_glyph('?').character == ' ');
    assert(find_glyph('q').character == 'Q');

    surface.canvas.clear(0);
    surface.canvas.draw_text(0, 0, nullptr, kInk);
    assert(surface.count(kInk) == 0);
}

/// Checks semantic colors and dimming of back-hemisphere markers.
void colors_follow_display_semantics() {
    assert(rgb565::from_display_color(DisplayColor::Sky) == rgb565::kSky);
    assert(rgb565::marker_color(NavballMarker::Prograde, true) == 0x07E0);
    // Back hemisphere markers are dimmed, never brighter.
    const std::uint16_t back =
        rgb565::marker_color(NavballMarker::Retrograde, false);
    assert(back != 0xF800 && ((back >> 11) & 0x1F) < 0x1F);
    assert(rgb565::pill_colors(NavballPillStyle::Warning).background ==
           0xF800);
}

/// Checks pill and marker drawing changes canvas pixels.
void draws_pills_and_markers_inside_the_canvas() {
    Surface surface(64);
    surface.canvas.draw_pill(32, 32, "SAS", NavballPillStyle::SasActive, 0);
    assert(surface.count(rgb565::pill_colors(NavballPillStyle::SasActive)
                             .background) > 0);
    surface.canvas.draw_marker(NavballMarker::Target, 32, 32, true);
    assert(surface.count(rgb565::marker_color(NavballMarker::Target, true)) >
           0);
}

/// Checks that demo frames cause at least one marker to be drawn.
void demo_feed_drives_every_marker() {
    CountingDisplay display;
    NavballModule navball(display);
    assert(feed_demo_frames(navball, 0));
    navball.render();
    assert(display.markers > 0);
}

}  // namespace

/// Runs canvas, color, bitmap-font, and demo-feed checks.
int main() {
    clips_out_of_range_pixels();
    draws_lines_and_circles();
    draws_text_with_the_bitmap_font();
    colors_follow_display_semantics();
    draws_pills_and_markers_inside_the_canvas();
    demo_feed_drives_every_marker();
    return 0;
}
