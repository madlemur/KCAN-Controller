/*
 * Hardware-independent RGB565 drawing surface for the navball display.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "rgb565_canvas.h"

#include "kcan/bitmap_font.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace kcan::modules {

namespace {

constexpr float kDegreesToRadians = 0.017453292519943295f;
constexpr int kTextScale = 2;
constexpr int kPillHeight = 20;
constexpr int kPillRadius = kPillHeight / 2;

}  // namespace

namespace rgb565 {

std::uint16_t from_display_color(DisplayColor color) {
    switch (color) {
        case DisplayColor::Background:
            return kBlack;
        case DisplayColor::Sky:
            return kSky;
        case DisplayColor::Ground:
            return kGround;
        case DisplayColor::Sphere:
            return kWhite;
        case DisplayColor::Grid:
            return kGrid;
        case DisplayColor::Text:
            return kWhite;
    }
    return kWhite;
}

std::uint16_t marker_color(NavballMarker marker, bool front_hemisphere) {
    std::uint16_t color = kWhite;
    switch (marker) {
        case NavballMarker::Prograde:
            color = 0x07E0;
            break;
        case NavballMarker::Retrograde:
            color = 0xF800;
            break;
        case NavballMarker::Target:
            color = 0xFFE0;
            break;
        case NavballMarker::AntiTarget:
            color = 0x07FF;
            break;
        case NavballMarker::Maneuver:
            color = 0xF81F;
            break;
    }
    if (front_hemisphere) {
        return color;
    }

    const auto red = static_cast<std::uint16_t>(((color >> 11) & 0x1F) * 3 / 4);
    const auto green = static_cast<std::uint16_t>(((color >> 5) & 0x3F) * 3 / 4);
    const auto blue = static_cast<std::uint16_t>((color & 0x1F) * 3 / 4);
    return static_cast<std::uint16_t>((red << 11) | (green << 5) | blue);
}

PillColors pill_colors(NavballPillStyle style) {
    switch (style) {
        case NavballPillStyle::Inactive:
            break;
        case NavballPillStyle::SasActive:
            return {0x07E0, kBlack};
        case NavballPillStyle::RcsActive:
            return {0x07FF, kBlack};
        case NavballPillStyle::Target:
            return {0xFFE0, kBlack};
        case NavballPillStyle::Warning:
            return {0xF800, kWhite};
    }
    return {0x4208, kGrid};
}

}  // namespace rgb565

void Rgb565Canvas::clear(std::uint16_t color) {
    std::fill_n(pixels_, static_cast<std::size_t>(width_) * height_, color);
}

void Rgb565Canvas::set_pixel(int x, int y, std::uint16_t color) {
    if (x >= 0 && x < width_ && y >= 0 && y < height_) {
        pixels_[static_cast<std::size_t>(y) * width_ + x] = color;
    }
}

void Rgb565Canvas::fill_rect(int x, int y, int width, int height,
                             std::uint16_t color) {
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column) {
            set_pixel(x + column, y + row, color);
        }
    }
}

void Rgb565Canvas::draw_line(int x0, int y0, int x1, int y1,
                             std::uint16_t color) {
    const int dx = std::abs(x1 - x0);
    const int sx = x0 < x1 ? 1 : -1;
    const int dy = -std::abs(y1 - y0);
    const int sy = y0 < y1 ? 1 : -1;
    int error = dx + dy;

    while (true) {
        set_pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        const int doubled_error = 2 * error;
        if (doubled_error >= dy) {
            error += dy;
            x0 += sx;
        }
        if (doubled_error <= dx) {
            error += dx;
            y0 += sy;
        }
    }
}

void Rgb565Canvas::draw_circle(int cx, int cy, int radius,
                               std::uint16_t color) {
    int x = radius;
    int y = 0;
    int error = 1 - radius;
    while (x >= y) {
        set_pixel(cx + x, cy + y, color);
        set_pixel(cx + y, cy + x, color);
        set_pixel(cx - y, cy + x, color);
        set_pixel(cx - x, cy + y, color);
        set_pixel(cx - x, cy - y, color);
        set_pixel(cx - y, cy - x, color);
        set_pixel(cx + y, cy - x, color);
        set_pixel(cx + x, cy - y, color);
        ++y;
        if (error < 0) {
            error += 2 * y + 1;
        } else {
            --x;
            error += 2 * (y - x) + 1;
        }
    }
}

void Rgb565Canvas::draw_ellipse(int cx, int cy, int radius_x, int radius_y,
                                std::uint16_t color) {
    if (radius_x <= 0 || radius_y <= 0) {
        return;
    }
    for (int angle = 0; angle < 360; angle += 2) {
        const float radians = angle * kDegreesToRadians;
        set_pixel(static_cast<int>(cx + std::lround(radius_x * std::cos(radians))),
                  static_cast<int>(cy + std::lround(radius_y * std::sin(radians))),
                  color);
    }
}

void Rgb565Canvas::fill_hemisphere(int cx, int cy, int radius, bool upper,
                                   std::uint16_t color) {
    for (int offset_y = -radius; offset_y <= radius; ++offset_y) {
        if ((upper && offset_y > 0) || (!upper && offset_y < 0)) {
            continue;
        }
        const int square = radius * radius - offset_y * offset_y;
        const int half_width =
            static_cast<int>(std::sqrt(static_cast<float>(square)));
        draw_line(cx - half_width, cy + offset_y, cx + half_width,
                  cy + offset_y, color);
    }
}

void Rgb565Canvas::fill_horizon(int cx, int cy, int radius, float pitch,
                                float roll) {
    const float pitch_offset = std::clamp(
        -std::sin(pitch) * static_cast<float>(radius) * 1.35f,
        static_cast<float>(-radius),
        static_cast<float>(radius));
    const float roll_slope = std::clamp(std::tan(roll), -1.0f, 1.0f);
    for (int offset_y = -radius; offset_y <= radius; ++offset_y) {
        const int square = radius * radius - offset_y * offset_y;
        if (square < 0) {
            continue;
        }
        const int half_width =
            static_cast<int>(std::sqrt(static_cast<float>(square)));
        for (int offset_x = -half_width; offset_x <= half_width; ++offset_x) {
            const float boundary = pitch_offset +
                                   roll_slope * static_cast<float>(offset_x);
            const std::uint16_t color =
                static_cast<float>(offset_y) < boundary
                    ? rgb565::kSky
                    : rgb565::kGround;
            set_pixel(cx + offset_x, cy + offset_y, color);
        }
    }
}

void Rgb565Canvas::draw_marker(NavballMarker marker, int x, int y,
                               bool front_hemisphere) {
    const std::uint16_t color = rgb565::marker_color(marker, front_hemisphere);
    /// Draws the selected marker outline at the given size and color.
    const auto draw_symbol = [this, marker, x, y](std::uint16_t symbol_color,
                                                  int size) {
        switch (marker) {
            case NavballMarker::Prograde:
                draw_line(x, y - size, x - size, y + size, symbol_color);
                draw_line(x - size, y + size, x + size, y + size, symbol_color);
                draw_line(x + size, y + size, x, y - size, symbol_color);
                break;
            case NavballMarker::Retrograde:
                draw_line(x, y + size, x - size, y - size, symbol_color);
                draw_line(x - size, y - size, x + size, y - size, symbol_color);
                draw_line(x + size, y - size, x, y + size, symbol_color);
                break;
            case NavballMarker::Target:
                draw_circle(x, y, size, symbol_color);
                draw_line(x - size - 2, y, x + size + 2, y, symbol_color);
                draw_line(x, y - size - 2, x, y + size + 2, symbol_color);
                break;
            case NavballMarker::AntiTarget:
                draw_line(x - size, y - size, x + size, y + size, symbol_color);
                draw_line(x - size, y + size, x + size, y - size, symbol_color);
                break;
            case NavballMarker::Maneuver:
                draw_line(x, y - size, x + size, y, symbol_color);
                draw_line(x + size, y, x, y + size, symbol_color);
                draw_line(x, y + size, x - size, y, symbol_color);
                draw_line(x - size, y, x, y - size, symbol_color);
                break;
        }
    };

    draw_symbol(rgb565::kBlack, 9);
    draw_symbol(color, 7);
    fill_rect(x - 3, y - 3, 7, 7, color);
}

void Rgb565Canvas::draw_text(int x, int y, const char* text,
                             std::uint16_t color) {
    if (text == nullptr) {
        return;
    }
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        const Glyph& glyph = find_glyph(*cursor);
        for (int row = 0; row < kGlyphHeight; ++row) {
            for (int column = 0; column < kGlyphWidth; ++column) {
                if (glyph_pixel(glyph, row, column)) {
                    fill_rect(x + column * kTextScale, y + row * kTextScale,
                              kTextScale, kTextScale, color);
                }
            }
        }
        x += kGlyphAdvance * kTextScale;
    }
}

void Rgb565Canvas::draw_text_rotated(int x, int y, const char* text,
                                     std::uint16_t color, int angle_degrees) {
    if (text == nullptr) {
        return;
    }
    const float angle = angle_degrees * kDegreesToRadians;
    const float cosine = std::cos(angle);
    const float sine = std::sin(angle);
    int character_offset = 0;
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        const Glyph& glyph = find_glyph(*cursor);
        for (int row = 0; row < kGlyphHeight; ++row) {
            for (int column = 0; column < kGlyphWidth; ++column) {
                if (!glyph_pixel(glyph, row, column)) {
                    continue;
                }
                for (int pixel_y = 0; pixel_y < kTextScale; ++pixel_y) {
                    for (int pixel_x = 0; pixel_x < kTextScale; ++pixel_x) {
                        const float local_x = static_cast<float>(
                            character_offset + column * kTextScale + pixel_x);
                        const float local_y =
                            static_cast<float>(row * kTextScale + pixel_y);
                        set_pixel(static_cast<int>(std::lround(
                                      x + local_x * cosine - local_y * sine)),
                                  static_cast<int>(std::lround(
                                      y + local_x * sine + local_y * cosine)),
                                  color);
                    }
                }
            }
        }
        character_offset += kGlyphAdvance * kTextScale;
    }
}

void Rgb565Canvas::draw_pill(int center_x, int center_y, const char* text,
                             NavballPillStyle style, int angle_degrees) {
    if (text == nullptr) {
        return;
    }
    const rgb565::PillColors colors = rgb565::pill_colors(style);

    int text_length = 0;
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        ++text_length;
    }
    const int pill_width = text_length * 8 + 12;
    const float angle = angle_degrees * kDegreesToRadians;
    const float cosine = std::cos(angle);
    const float sine = std::sin(angle);
    for (int row = 0; row < kPillHeight; ++row) {
        const int offset_y = row - kPillRadius;
        const int half_width = static_cast<int>(std::sqrt(
            static_cast<float>(kPillRadius * kPillRadius -
                               offset_y * offset_y)));
        for (int column = kPillRadius - half_width;
             column <= pill_width - kPillRadius + half_width; ++column) {
            const float local_x = column - pill_width / 2.0f;
            const float local_y = static_cast<float>(offset_y);
            set_pixel(static_cast<int>(std::lround(
                          center_x + local_x * cosine - local_y * sine)),
                      static_cast<int>(std::lround(
                          center_y + local_x * sine + local_y * cosine)),
                      colors.background);
        }
    }

    const float text_local_x = 6.0f - pill_width / 2.0f;
    const float text_local_y = 5.0f - kPillHeight / 2.0f;
    draw_text_rotated(
        static_cast<int>(std::lround(center_x + text_local_x * cosine -
                                     text_local_y * sine)),
        static_cast<int>(std::lround(center_y + text_local_x * sine +
                                     text_local_y * cosine)),
        text, colors.foreground, angle_degrees);
}

}  // namespace kcan::modules
