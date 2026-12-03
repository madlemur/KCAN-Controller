/*
 * 1-bit canvas in SSD1306 page layout.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "mono_canvas.h"

#include "kcan/bitmap_font.h"

#include <cstring>

namespace kcan::modules {

void MonoCanvas::clear() {
    std::memset(buffer_, 0, buffer_size());
}

void MonoCanvas::set_pixel(int x, int y, bool on) {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) {
        return;
    }
    std::uint8_t& cell = buffer_[(y / 8) * width_ + x];
    const std::uint8_t mask = static_cast<std::uint8_t>(1U << (y % 8));
    cell = on ? static_cast<std::uint8_t>(cell | mask)
              : static_cast<std::uint8_t>(cell & ~mask);
}

bool MonoCanvas::pixel(int x, int y) const {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) {
        return false;
    }
    return (buffer_[(y / 8) * width_ + x] & (1U << (y % 8))) != 0;
}

void MonoCanvas::fill_rect(int x, int y, int width, int height, bool on) {
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column) {
            set_pixel(x + column, y + row, on);
        }
    }
}

int MonoCanvas::draw_text(int x, int y, const char* text, int scale) {
    for (; *text != '\0'; ++text) {
        const Glyph& glyph = find_glyph(*text);
        for (int row = 0; row < kGlyphHeight; ++row) {
            for (int column = 0; column < kGlyphWidth; ++column) {
                if (glyph_pixel(glyph, row, column)) {
                    fill_rect(x + column * scale, y + row * scale, scale,
                              scale, true);
                }
            }
        }
        x += kGlyphAdvance * scale;
    }
    return x;
}

int MonoCanvas::text_width(std::size_t length, int scale) {
    if (length == 0) {
        return 0;
    }
    return static_cast<int>(length) * kGlyphAdvance * scale - scale;
}

}  // namespace kcan::modules
