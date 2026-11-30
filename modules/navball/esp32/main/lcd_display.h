/*
 * ESP-IDF SPD2010 QSPI/SPI display adapter.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "navball_module.h"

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
    esp_err_t init();

    std::uint16_t width() const override;
    std::uint16_t height() const override;
    void clear(kcan::modules::DisplayColor color) override;
    void fill_hemisphere(std::int16_t x, std::int16_t y,
                         std::int16_t radius, bool upper,
                         kcan::modules::DisplayColor color) override;
    void draw_circle(std::int16_t x, std::int16_t y, std::int16_t radius,
                     kcan::modules::DisplayColor color) override;
    void draw_ellipse(std::int16_t x, std::int16_t y,
                      std::int16_t radius_x, std::int16_t radius_y,
                      kcan::modules::DisplayColor color) override;
    void draw_line(std::int16_t x0, std::int16_t y0, std::int16_t x1,
                   std::int16_t y1,
                   kcan::modules::DisplayColor color) override;
    void draw_marker(kcan::modules::NavballMarker marker, std::int16_t x,
                     std::int16_t y, bool front_hemisphere) override;
    void draw_text(std::int16_t x, std::int16_t y, const char* text,
                   kcan::modules::DisplayColor color) override;
    void draw_pill(std::int16_t center_x, std::int16_t center_y,
                   const char* text,
                   kcan::modules::NavballPillStyle style,
                   std::int16_t angle_degrees) override;
    void present() override;

private:
    static bool color_transfer_done(esp_lcd_panel_io_handle_t panel_io,
                                    esp_lcd_panel_io_event_data_t* event_data,
                                    void* user_context);
    void draw_circle_rgb565(std::int16_t x, std::int16_t y,
                            std::int16_t radius, std::uint16_t color);
    void draw_line_rgb565(std::int16_t x0, std::int16_t y0, std::int16_t x1,
                          std::int16_t y1, std::uint16_t color);
    void draw_text_rgb565(std::int16_t x, std::int16_t y, const char* text,
                          std::uint16_t color);
    void draw_text_rotated_rgb565(std::int16_t x, std::int16_t y,
                                  const char* text, std::uint16_t color,
                                  std::int16_t angle_degrees);
    void set_pixel(std::int16_t x, std::int16_t y, std::uint16_t color);
    void fill_rect(std::int16_t x, std::int16_t y, std::int16_t width,
                   std::int16_t height, std::uint16_t color);

    esp_lcd_panel_io_handle_t panel_io_ = nullptr;
    esp_lcd_panel_handle_t panel_ = nullptr;
    SemaphoreHandle_t transfer_done_ = nullptr;
    std::uint16_t* framebuffer_ = nullptr;
    std::uint16_t* dma_chunk_ = nullptr;
};
