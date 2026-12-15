/*
 * ESP-IDF SPD2010 QSPI/SPI display adapter.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "navball_module.h"
#include "rgb565_canvas.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_io.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <cstddef>
#include <cstdint>

class LcdDisplay final : public kcan::modules::NavballDisplay {
public:
    /// Allocate the framebuffer and DMA resources, then initialize the panel.
    /// Returns a configuration, allocation, or driver error; resources already
    /// allocated on failure are not cleaned up. No shutdown path is provided.
    esp_err_t init();

    /// Return the fixed display width in pixels.
    std::uint16_t width() const override;
    /// Return the fixed display height in pixels.
    std::uint16_t height() const override;
    /// Clear the in-memory framebuffer to the mapped color.
    void clear(kcan::modules::DisplayColor color) override;
    /// Draw a filled hemisphere into the framebuffer.
    void fill_hemisphere(std::int16_t x, std::int16_t y,
                         std::int16_t radius, bool upper,
                         kcan::modules::DisplayColor color) override;
    void fill_horizon(std::int16_t x, std::int16_t y,
                      std::int16_t radius, float pitch,
                      float roll) override;
    /// Draw a circle outline into the framebuffer.
    void draw_circle(std::int16_t x, std::int16_t y, std::int16_t radius,
                     kcan::modules::DisplayColor color) override;
    /// Draw an ellipse outline into the framebuffer.
    void draw_ellipse(std::int16_t x, std::int16_t y,
                      std::int16_t radius_x, std::int16_t radius_y,
                      kcan::modules::DisplayColor color) override;
    /// Draw a line into the framebuffer.
    void draw_line(std::int16_t x0, std::int16_t y0, std::int16_t x1,
                   std::int16_t y1,
                   kcan::modules::DisplayColor color) override;
    /// Draw a marker with color indicating its hemisphere.
    void draw_marker(kcan::modules::NavballMarker marker, std::int16_t x,
                     std::int16_t y, bool front_hemisphere) override;
    /// Draw text into the framebuffer using the mapped color.
    void draw_text(std::int16_t x, std::int16_t y, const char* text,
                   kcan::modules::DisplayColor color) override;
    /// Draw a styled, rotated text pill into the framebuffer.
    void draw_pill(std::int16_t center_x, std::int16_t center_y,
                   const char* text,
                   kcan::modules::NavballPillStyle style,
                   std::int16_t angle_degrees) override;
    /// Flush the framebuffer to the panel in byte-swapped DMA chunks.
    /// Blocks for each transfer without a timeout; a submission error or
    /// failed semaphore wait aborts, possibly after a partial refresh.
    void present() override;

private:
    /// ISR callback: release the transfer semaphore and report task wakeup.
    static bool color_transfer_done(esp_lcd_panel_io_handle_t panel_io,
                                    esp_lcd_panel_io_event_data_t* event_data,
                                    void* user_context);

    esp_lcd_panel_io_handle_t panel_io_ = nullptr;
    esp_lcd_panel_handle_t panel_ = nullptr;
    SemaphoreHandle_t transfer_done_ = nullptr;
    kcan::modules::Rgb565Canvas canvas_;
    std::uint16_t* dma_chunk_ = nullptr;
};
