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
    /// Borrow an SSD1306-layout buffer that outlives the canvas.
    /// It must hold width * height / 8 bytes; height must be a multiple of 8.
    /// Dimensions, buffer capacity, and null pointers are not validated.
    MonoCanvas(int width, int height, std::uint8_t* buffer)
        : width_(width), height_(height), buffer_(buffer) {}

    /// Return the configured width in pixels.
    int width() const { return width_; }
    /// Return the configured height in pixels.
    int height() const { return height_; }
    /// Return the expected buffer size in bytes.
    std::size_t buffer_size() const {
        return static_cast<std::size_t>(width_) * height_ / 8;
    }
    /// Return the borrowed pixel buffer in page layout.
    const std::uint8_t* pixels() const { return buffer_; }

    /// Clear the entire borrowed buffer to off.
    void clear();
    /// Set or clear one pixel; ignore coordinates outside the canvas.
    void set_pixel(int x, int y, bool on);
    /// Return a pixel's state, or false outside the canvas.
    bool pixel(int x, int y) const;
    /// Set or clear a rectangle, clipping individual pixels to the canvas.
    void fill_rect(int x, int y, int width, int height, bool on);

    /// Draw a null-terminated string at an integer scale and return the next
    /// character origin, including final spacing. Lowercase folds to uppercase;
    /// unknown glyphs are blank. Only foreground pixels are set, and drawing
    /// clips to the canvas. The text pointer and scale are not validated.
    int draw_text(int x, int y, const char* text, int scale = 1);

    /// Return the width of length characters, excluding final spacing.
    /// The length and scale are not range-checked.
    static int text_width(std::size_t length, int scale);

private:
    int width_;
    int height_;
    std::uint8_t* buffer_;
};

}  // namespace kcan::modules
