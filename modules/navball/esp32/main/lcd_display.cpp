/*
 * ESP-IDF SPD2010 QSPI/SPI display adapter.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "lcd_display.h"

#include "esp_heap_caps.h"
#include "esp_check.h"
#include "esp_lcd_spd2010.h"
#include "esp_log.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {

constexpr char kTag[] = "kcan_lcd";
constexpr std::int16_t kWidth = 412;
constexpr std::int16_t kHeight = 412;
constexpr std::int16_t kFlushRows = 16;
constexpr std::size_t kFramebufferBytes =
    static_cast<std::size_t>(kWidth) * kHeight * sizeof(std::uint16_t);
constexpr std::size_t kDmaChunkBytes =
    static_cast<std::size_t>(kWidth) * kFlushRows * sizeof(std::uint16_t);
constexpr std::uint16_t kBlack = 0x0000;
constexpr std::uint16_t kWhite = 0xFFFF;
constexpr std::uint16_t kGrid = 0x4208;
#if CONFIG_KCAN_NAVBALL_LCD_USE_QSPI
constexpr bool kUseQspi = true;
#else
constexpr bool kUseQspi = false;
#endif

struct Glyph {
    char character;
    std::uint8_t rows[5];
};

constexpr Glyph kGlyphs[] = {
    {' ', {0, 0, 0, 0, 0}}, {'/', {1, 1, 2, 4, 4}},
    {'0', {7, 5, 5, 5, 7}}, {'1', {2, 6, 2, 2, 7}},
    {'2', {6, 1, 7, 4, 7}}, {'3', {6, 1, 3, 1, 6}},
    {'4', {5, 5, 7, 1, 1}}, {'5', {7, 4, 6, 1, 6}},
    {'6', {3, 4, 7, 5, 7}}, {'7', {7, 1, 2, 2, 2}},
    {'8', {7, 5, 7, 5, 7}}, {'9', {7, 5, 7, 1, 6}},
    {'A', {2, 5, 7, 5, 5}}, {'B', {6, 5, 6, 5, 6}},
    {'C', {3, 4, 4, 4, 3}}, {'D', {6, 5, 5, 5, 6}},
    {'E', {7, 4, 6, 4, 7}}, {'F', {7, 4, 6, 4, 4}},
    {'G', {3, 4, 5, 5, 3}}, {'H', {5, 5, 7, 5, 5}},
    {'I', {7, 2, 2, 2, 7}}, {'J', {1, 1, 1, 5, 2}},
    {'K', {5, 5, 6, 5, 5}}, {'L', {4, 4, 4, 4, 7}},
    {'M', {5, 7, 7, 5, 5}}, {'N', {5, 7, 7, 7, 5}},
    {'O', {2, 5, 5, 5, 2}}, {'P', {6, 5, 6, 4, 4}},
    {'Q', {2, 5, 5, 3, 1}}, {'R', {6, 5, 6, 5, 5}},
    {'S', {3, 4, 2, 1, 6}}, {'T', {7, 2, 2, 2, 2}},
    {'U', {5, 5, 5, 5, 7}}, {'V', {5, 5, 5, 5, 2}},
    {'W', {5, 5, 7, 7, 5}}, {'X', {5, 5, 2, 5, 5}},
    {'Y', {5, 5, 2, 2, 2}}, {'Z', {7, 1, 2, 4, 7}},
};

std::uint16_t display_color(kcan::modules::DisplayColor color) {
    switch (color) {
        case kcan::modules::DisplayColor::Background:
            return kBlack;
        case kcan::modules::DisplayColor::Sphere:
            return kWhite;
        case kcan::modules::DisplayColor::Grid:
            return kGrid;
        case kcan::modules::DisplayColor::Text:
            return kWhite;
    }
    return kWhite;
}

std::uint16_t marker_color(kcan::modules::NavballMarker marker,
                           bool front_hemisphere) {
    std::uint16_t color = kWhite;
    switch (marker) {
        case kcan::modules::NavballMarker::Prograde:
            color = 0x07E0;
            break;
        case kcan::modules::NavballMarker::Retrograde:
            color = 0xF800;
            break;
        case kcan::modules::NavballMarker::Target:
            color = 0xFFE0;
            break;
        case kcan::modules::NavballMarker::AntiTarget:
            color = 0x07FF;
            break;
        case kcan::modules::NavballMarker::Maneuver:
            color = 0xF81F;
            break;
    }
    return front_hemisphere
               ? color
               : static_cast<std::uint16_t>((color & 0xF7DE) >> 1);
}

const Glyph* find_glyph(char character) {
    if (character >= 'a' && character <= 'z') {
        character = static_cast<char>(character - 'a' + 'A');
    }
    for (const Glyph& glyph : kGlyphs) {
        if (glyph.character == character) {
            return &glyph;
        }
    }
    return &kGlyphs[0];
}

}  // namespace

esp_err_t LcdDisplay::init() {
    constexpr bool qspi = kUseQspi;
    if (CONFIG_KCAN_NAVBALL_LCD_CLK_GPIO < 0 ||
        CONFIG_KCAN_NAVBALL_LCD_CS_GPIO < 0 ||
        CONFIG_KCAN_NAVBALL_LCD_DATA0_GPIO < 0 ||
        (qspi && (CONFIG_KCAN_NAVBALL_LCD_DATA1_GPIO < 0 ||
                  CONFIG_KCAN_NAVBALL_LCD_DATA2_GPIO < 0 ||
                  CONFIG_KCAN_NAVBALL_LCD_DATA3_GPIO < 0)) ||
        (!qspi && CONFIG_KCAN_NAVBALL_LCD_DC_GPIO < 0)) {
        ESP_LOGE(kTag, "Set all required LCD GPIOs in menuconfig");
        return ESP_ERR_INVALID_ARG;
    }

    framebuffer_ = static_cast<std::uint16_t*>(
        heap_caps_malloc(kFramebufferBytes,
                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    dma_chunk_ = static_cast<std::uint16_t*>(
        heap_caps_malloc(kDmaChunkBytes,
                         MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    transfer_done_ = xSemaphoreCreateBinary();
    if (framebuffer_ == nullptr || dma_chunk_ == nullptr ||
        transfer_done_ == nullptr) {
        ESP_LOGE(kTag, "Unable to allocate framebuffer or DMA resources");
        return ESP_ERR_NO_MEM;
    }
    std::fill_n(framebuffer_, static_cast<std::size_t>(kWidth) * kHeight,
                kBlack);

    spi_bus_config_t bus_config{};
    bus_config.sclk_io_num = CONFIG_KCAN_NAVBALL_LCD_CLK_GPIO;
    bus_config.mosi_io_num = qspi ? -1 : CONFIG_KCAN_NAVBALL_LCD_DATA0_GPIO;
    bus_config.miso_io_num = -1;
    bus_config.quadhd_io_num = -1;
    bus_config.quadwp_io_num = -1;
    bus_config.data0_io_num = -1;
    bus_config.data1_io_num = -1;
    bus_config.data2_io_num = -1;
    bus_config.data3_io_num = -1;
    bus_config.max_transfer_sz = static_cast<int>(kDmaChunkBytes);
    if (qspi) {
        bus_config.data0_io_num = CONFIG_KCAN_NAVBALL_LCD_DATA0_GPIO;
        bus_config.data1_io_num = CONFIG_KCAN_NAVBALL_LCD_DATA1_GPIO;
        bus_config.data2_io_num = CONFIG_KCAN_NAVBALL_LCD_DATA2_GPIO;
        bus_config.data3_io_num = CONFIG_KCAN_NAVBALL_LCD_DATA3_GPIO;
    }
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &bus_config,
                                           SPI_DMA_CH_AUTO),
                        kTag, "Failed to initialize LCD SPI bus");

    esp_lcd_panel_io_spi_config_t io_config{};
    io_config.cs_gpio_num = CONFIG_KCAN_NAVBALL_LCD_CS_GPIO;
    io_config.dc_gpio_num =
        qspi ? -1 : CONFIG_KCAN_NAVBALL_LCD_DC_GPIO;
    io_config.spi_mode = 3;
    io_config.pclk_hz = qspi ? 20 * 1000 * 1000 : 80 * 1000 * 1000;
    io_config.trans_queue_depth = 1;
    io_config.on_color_trans_done = color_transfer_done;
    io_config.user_ctx = this;
    io_config.lcd_cmd_bits = qspi ? 32 : 8;
    io_config.lcd_param_bits = 8;
    io_config.flags.quad_mode = qspi;
    ESP_RETURN_ON_ERROR(
        esp_lcd_new_panel_io_spi(
            static_cast<esp_lcd_spi_bus_handle_t>(SPI2_HOST), &io_config,
            &panel_io_),
        kTag, "Failed to create SPD2010 panel IO");

    spd2010_vendor_config_t vendor_config{};
    vendor_config.flags.use_qspi_interface = qspi;
    esp_lcd_panel_dev_config_t panel_config{};
    panel_config.reset_gpio_num = CONFIG_KCAN_NAVBALL_LCD_RESET_GPIO;
    panel_config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    panel_config.bits_per_pixel = 16;
    panel_config.vendor_config = &vendor_config;
    ESP_RETURN_ON_ERROR(
        esp_lcd_new_panel_spd2010(panel_io_, &panel_config, &panel_),
        kTag, "Failed to create SPD2010 panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel_), kTag,
                        "Failed to reset SPD2010 panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel_), kTag,
                        "Failed to initialize SPD2010 panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(panel_, true), kTag,
                        "Failed to enable SPD2010 panel");

    const gpio_num_t backlight_gpio =
        static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_LCD_BACKLIGHT_GPIO);
    if (backlight_gpio >= 0) {
        gpio_config_t backlight_config{};
        backlight_config.pin_bit_mask =
            1ULL << static_cast<unsigned>(backlight_gpio);
        backlight_config.mode = GPIO_MODE_OUTPUT;
        backlight_config.pull_up_en = GPIO_PULLUP_DISABLE;
        backlight_config.pull_down_en = GPIO_PULLDOWN_DISABLE;
        backlight_config.intr_type = GPIO_INTR_DISABLE;
        ESP_RETURN_ON_ERROR(gpio_config(&backlight_config), kTag,
                            "Failed to configure backlight GPIO");
        ESP_RETURN_ON_ERROR(gpio_set_level(backlight_gpio, 1),
            kTag, "Failed to enable display backlight");
    }

    return ESP_OK;
}

std::uint16_t LcdDisplay::width() const { return kWidth; }

std::uint16_t LcdDisplay::height() const { return kHeight; }

void LcdDisplay::clear(kcan::modules::DisplayColor color) {
    std::fill_n(framebuffer_, static_cast<std::size_t>(kWidth) * kHeight,
                display_color(color));
}

void LcdDisplay::draw_circle(std::int16_t center_x, std::int16_t center_y,
                             std::int16_t radius,
                             kcan::modules::DisplayColor color) {
    draw_circle_rgb565(center_x, center_y, radius, display_color(color));
}

void LcdDisplay::draw_circle_rgb565(std::int16_t center_x,
                                    std::int16_t center_y,
                                    std::int16_t radius,
                                    std::uint16_t pixel_color) {
    std::int16_t x = radius;
    std::int16_t y = 0;
    std::int16_t error = 1 - radius;
    while (x >= y) {
        set_pixel(center_x + x, center_y + y, pixel_color);
        set_pixel(center_x + y, center_y + x, pixel_color);
        set_pixel(center_x - y, center_y + x, pixel_color);
        set_pixel(center_x - x, center_y + y, pixel_color);
        set_pixel(center_x - x, center_y - y, pixel_color);
        set_pixel(center_x - y, center_y - x, pixel_color);
        set_pixel(center_x + y, center_y - x, pixel_color);
        set_pixel(center_x + x, center_y - y, pixel_color);
        ++y;
        if (error < 0) {
            error += 2 * y + 1;
        } else {
            --x;
            error += 2 * (y - x) + 1;
        }
    }
}

void LcdDisplay::draw_ellipse(std::int16_t center_x, std::int16_t center_y,
                              std::int16_t radius_x, std::int16_t radius_y,
                              kcan::modules::DisplayColor color) {
    if (radius_x <= 0 || radius_y <= 0) {
        return;
    }
    const std::uint16_t pixel_color = display_color(color);
    constexpr float kDegreesToRadians = 0.017453292519943295f;
    for (int angle = 0; angle < 360; angle += 2) {
        const float radians = angle * kDegreesToRadians;
        const std::int16_t x = static_cast<std::int16_t>(
            center_x + std::lround(radius_x * std::cos(radians)));
        const std::int16_t y = static_cast<std::int16_t>(
            center_y + std::lround(radius_y * std::sin(radians)));
        set_pixel(x, y, pixel_color);
    }
}

void LcdDisplay::draw_line(std::int16_t x0, std::int16_t y0,
                           std::int16_t x1, std::int16_t y1,
                           kcan::modules::DisplayColor color) {
    draw_line_rgb565(x0, y0, x1, y1, display_color(color));
}

void LcdDisplay::draw_line_rgb565(std::int16_t x0, std::int16_t y0,
                                  std::int16_t x1, std::int16_t y1,
                                  std::uint16_t pixel_color) {
    const std::int16_t dx = std::abs(x1 - x0);
    const std::int16_t sx = x0 < x1 ? 1 : -1;
    const std::int16_t dy = -std::abs(y1 - y0);
    const std::int16_t sy = y0 < y1 ? 1 : -1;
    std::int16_t error = dx + dy;

    while (true) {
        set_pixel(x0, y0, pixel_color);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        const std::int16_t doubled_error = 2 * error;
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

void LcdDisplay::draw_marker(kcan::modules::NavballMarker marker,
                             std::int16_t x, std::int16_t y,
                             bool front_hemisphere) {
    const std::uint16_t color = marker_color(marker, front_hemisphere);
    switch (marker) {
        case kcan::modules::NavballMarker::Prograde:
            draw_line_rgb565(x, y - 7, x - 6, y + 5, color);
            draw_line_rgb565(x - 6, y + 5, x + 6, y + 5, color);
            draw_line_rgb565(x + 6, y + 5, x, y - 7, color);
            break;
        case kcan::modules::NavballMarker::Retrograde:
            draw_line_rgb565(x, y + 7, x - 6, y - 5, color);
            draw_line_rgb565(x - 6, y - 5, x + 6, y - 5, color);
            draw_line_rgb565(x + 6, y - 5, x, y + 7, color);
            break;
        case kcan::modules::NavballMarker::Target:
            draw_circle_rgb565(x, y, 7, color);
            draw_line_rgb565(x - 9, y, x + 9, y, color);
            draw_line_rgb565(x, y - 9, x, y + 9, color);
            break;
        case kcan::modules::NavballMarker::AntiTarget:
            draw_line_rgb565(x - 7, y - 7, x + 7, y + 7, color);
            draw_line_rgb565(x - 7, y + 7, x + 7, y - 7, color);
            break;
        case kcan::modules::NavballMarker::Maneuver:
            draw_line_rgb565(x, y - 7, x + 7, y, color);
            draw_line_rgb565(x + 7, y, x, y + 7, color);
            draw_line_rgb565(x, y + 7, x - 7, y, color);
            draw_line_rgb565(x - 7, y, x, y - 7, color);
            break;
    }

    const std::int16_t left = x - 2;
    const std::int16_t top = y - 2;
    fill_rect(left, top, 5, 5, color);
}

void LcdDisplay::draw_text(std::int16_t x, std::int16_t y, const char* text,
                           kcan::modules::DisplayColor color) {
    if (text == nullptr) {
        return;
    }
    constexpr std::int16_t kScale = 2;
    const std::uint16_t pixel_color = display_color(color);
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        const Glyph* glyph = find_glyph(*cursor);
        for (std::int16_t row = 0; row < 5; ++row) {
            for (std::int16_t column = 0; column < 3; ++column) {
                if ((glyph->rows[row] & (1U << (2 - column))) != 0) {
                    fill_rect(x + column * kScale, y + row * kScale,
                              kScale, kScale, pixel_color);
                }
            }
        }
        x += 4 * kScale;
    }
}

void LcdDisplay::present() {
    for (std::int16_t y = 0; y < kHeight; y += kFlushRows) {
        const std::int16_t rows = std::min<std::int16_t>(
            kFlushRows, static_cast<std::int16_t>(kHeight - y));
        const std::size_t bytes =
            static_cast<std::size_t>(kWidth) * rows * sizeof(std::uint16_t);
        std::memcpy(dma_chunk_,
                    framebuffer_ + static_cast<std::size_t>(y) * kWidth,
                    bytes);
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(
            panel_, 0, y, kWidth, y + rows, dma_chunk_));
        if (xSemaphoreTake(transfer_done_, portMAX_DELAY) != pdTRUE) {
            ESP_LOGE(kTag, "Timed out waiting for LCD transfer");
            abort();
        }
    }
}

bool LcdDisplay::color_transfer_done(
    esp_lcd_panel_io_handle_t panel_io,
    esp_lcd_panel_io_event_data_t* event_data, void* user_context) {
    static_cast<void>(panel_io);
    static_cast<void>(event_data);
    auto* display = static_cast<LcdDisplay*>(user_context);
    BaseType_t higher_priority_task_woken = pdFALSE;
    xSemaphoreGiveFromISR(display->transfer_done_, &higher_priority_task_woken);
    return higher_priority_task_woken == pdTRUE;
}

void LcdDisplay::set_pixel(std::int16_t x, std::int16_t y,
                           std::uint16_t color) {
    if (x >= 0 && x < kWidth && y >= 0 && y < kHeight) {
        framebuffer_[static_cast<std::size_t>(y) * kWidth + x] = color;
    }
}

void LcdDisplay::fill_rect(std::int16_t x, std::int16_t y,
                           std::int16_t width, std::int16_t height,
                           std::uint16_t color) {
    for (std::int16_t row = 0; row < height; ++row) {
        for (std::int16_t column = 0; column < width; ++column) {
            set_pixel(x + column, y + row, color);
        }
    }
}
