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

std::uint16_t from_display_color(DisplayColor color);
// Markers on the back hemisphere are drawn at three quarters brightness.
std::uint16_t marker_color(NavballMarker marker, bool front_hemisphere);

struct PillColors {
    std::uint16_t background;
    std::uint16_t foreground;
};
PillColors pill_colors(NavballPillStyle style);

}  // namespace rgb565

// Draws into a caller-owned width*height pixel buffer. Out-of-range pixels are
// clipped.
class Rgb565Canvas {
public:
    Rgb565Canvas() = default;
    Rgb565Canvas(std::uint16_t* pixels, std::int16_t width,
                 std::int16_t height)
        : pixels_(pixels), width_(width), height_(height) {}

    void attach(std::uint16_t* pixels, std::int16_t width,
                std::int16_t height) {
        pixels_ = pixels;
        width_ = width;
        height_ = height;
    }

    std::int16_t width() const { return width_; }
    std::int16_t height() const { return height_; }
    const std::uint16_t* pixels() const { return pixels_; }

    void clear(std::uint16_t color);
    void set_pixel(int x, int y, std::uint16_t color);
    void fill_rect(int x, int y, int width, int height, std::uint16_t color);
    void draw_line(int x0, int y0, int x1, int y1, std::uint16_t color);
    void draw_circle(int cx, int cy, int radius, std::uint16_t color);
    void draw_ellipse(int cx, int cy, int radius_x, int radius_y,
                      std::uint16_t color);
    void fill_hemisphere(int cx, int cy, int radius, bool upper,
                         std::uint16_t color);
    void draw_marker(NavballMarker marker, int x, int y,
                     bool front_hemisphere);
    void draw_text(int x, int y, const char* text, std::uint16_t color);
    void draw_text_rotated(int x, int y, const char* text,
                           std::uint16_t color, int angle_degrees);
    void draw_pill(int center_x, int center_y, const char* text,
                   NavballPillStyle style, int angle_degrees);

private:
    std::uint16_t* pixels_ = nullptr;
    std::int16_t width_ = 0;
    std::int16_t height_ = 0;
};

}  // namespace kcan::modules
