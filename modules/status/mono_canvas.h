/*
 * 1-bit canvas in SSD1306 page layout, with scaled 3x5 text. No hardware
 * dependencies; the caller owns the pixel buffer.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace kcan::modules {

// Byte (page * width + x) holds eight vertically stacked pixels of column x,
// least significant bit on top. This is the SSD1306 GDDRAM format, so the
// buffer can be sent to the panel one page at a time.
class MonoCanvas {
public:
    // `buffer` must hold width * height / 8 bytes; height must be a multiple
    // of 8.
    MonoCanvas(int width, int height, std::uint8_t* buffer)
        : width_(width), height_(height), buffer_(buffer) {}

    int width() const { return width_; }
    int height() const { return height_; }
    std::size_t buffer_size() const {
        return static_cast<std::size_t>(width_) * height_ / 8;
    }
    const std::uint8_t* pixels() const { return buffer_; }

    void clear();
    void set_pixel(int x, int y, bool on);
    bool pixel(int x, int y) const;
    void fill_rect(int x, int y, int width, int height, bool on);

    // Draws upper-case text (lower case is folded) at an integer scale and
    // returns the x just past the last character. Pixels outside the canvas
    // are clipped.
    int draw_text(int x, int y, const char* text, int scale = 1);

    // Width in pixels of `length` characters at `scale`, without the blank
    // column after the last one.
    static int text_width(std::size_t length, int scale);

private:
    int width_;
    int height_;
    std::uint8_t* buffer_;
};

}  // namespace kcan::modules
