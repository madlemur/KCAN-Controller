/*
 * Hardware-independent RGB565 drawing surface for the navball display.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "navball_module.h"

#include <cstddef>
#include <cstdint>

namespace kcan::modules {

namespace rgb565 {

inline constexpr std::uint16_t kBlack = 0x0000;
inline constexpr std::uint16_t kSky = 0x001F;
inline constexpr std::uint16_t kGround = 0xAB67;
inline constexpr std::uint16_t kWhite = 0xFFFF;
inline constexpr std::uint16_t kGrid = 0xC618;

/// Maps a semantic display color to RGB565; unknown colors map to white.
std::uint16_t from_display_color(DisplayColor color);
/// Returns a marker color, dimmed to three quarters per channel on the back.
std::uint16_t marker_color(NavballMarker marker, bool front_hemisphere);

struct PillColors {
    std::uint16_t background;
    std::uint16_t foreground;
};
/// Returns background and foreground colors for a pill style.
PillColors pill_colors(NavballPillStyle style);

}  // namespace rgb565

// Draws into a caller-owned width*height pixel buffer. Out-of-range pixels are
// clipped.
class Rgb565Canvas {
public:
    /// Creates an unattached canvas; attach a valid buffer before drawing.
    Rgb565Canvas() = default;
    /// Borrows a width-by-height pixel buffer; caller owns its lifetime.
    Rgb565Canvas(std::uint16_t* pixels, std::int16_t width,
                 std::int16_t height)
        : pixels_(pixels), width_(width), height_(height) {}

    /// Replaces the borrowed buffer and dimensions without validating them.
    void attach(std::uint16_t* pixels, std::int16_t width,
                std::int16_t height) {
        pixels_ = pixels;
        width_ = width;
        height_ = height;
    }

    /// Returns the attached width.
    std::int16_t width() const { return width_; }
    /// Returns the attached height.
    std::int16_t height() const { return height_; }
    /// Returns the borrowed pixel buffer.
    const std::uint16_t* pixels() const { return pixels_; }

    /// Fills the entire attached buffer; requires valid nonnegative dimensions.
    void clear(std::uint16_t color);
    /// Writes one pixel if it is inside the canvas.
    void set_pixel(int x, int y, std::uint16_t color);
    /// Fills a rectangle, clipping individual pixels to the canvas.
    void fill_rect(int x, int y, int width, int height, std::uint16_t color);
    /// Draws a line with per-pixel clipping.
    void draw_line(int x0, int y0, int x1, int y1, std::uint16_t color);
    /// Draws a circle outline with per-pixel clipping.
    void draw_circle(int cx, int cy, int radius, std::uint16_t color);
    /// Draws an ellipse using two-degree samples; nonpositive radii draw nothing.
    void draw_ellipse(int cx, int cy, int radius_x, int radius_y,
                      std::uint16_t color);
    /// Fills the upper or lower half of a circle, including its center row.
    void fill_hemisphere(int cx, int cy, int radius, bool upper,
                         std::uint16_t color);
    /// Fills a tilted circular horizon from pitch and roll angles.
    void fill_horizon(int cx, int cy, int radius, float pitch,
                      float roll);
    /// Draws an outlined marker with color indicating its hemisphere.
    void draw_marker(NavballMarker marker, int x, int y,
                     bool front_hemisphere);
    /// Draws scaled bitmap text; a null text pointer draws nothing.
    void draw_text(int x, int y, const char* text, std::uint16_t color);
    /// Draws scaled bitmap text rotated around its starting point; ignores null text.
    void draw_text_rotated(int x, int y, const char* text,
                           std::uint16_t color, int angle_degrees);
    /// Draws a rotated colored pill and label; a null text pointer draws nothing.
    void draw_pill(int center_x, int center_y, const char* text,
                   NavballPillStyle style, int angle_degrees);

private:
    std::uint16_t* pixels_ = nullptr;
    std::int16_t width_ = 0;
    std::int16_t height_ = 0;
};

}  // namespace kcan::modules
