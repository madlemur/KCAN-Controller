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
constexpr std::uint16_t kSky = 0x001F;
constexpr std::uint16_t kGround = 0xAB67;
constexpr std::uint16_t kWhite = 0xFFFF;
constexpr std::uint16_t kGrid = 0xC618;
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
    {' ', {0, 0, 0, 0, 0}}, {'+', {0, 2, 7, 2, 0}},
    {'-', {0, 0, 7, 0, 0}}, {'/', {1, 1, 2, 4, 4}},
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
        case kcan::modules::DisplayColor::Sky:
            return kSky;
        case kcan::modules::DisplayColor::Ground:
            return kGround;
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
    if (front_hemisphere) {
        return color;
    }

    const std::uint16_t red =
        static_cast<std::uint16_t>(((color >> 11) & 0x1F) * 3 / 4);
    const std::uint16_t green =
        static_cast<std::uint16_t>(((color >> 5) & 0x3F) * 3 / 4);
    const std::uint16_t blue =
        static_cast<std::uint16_t>((color & 0x1F) * 3 / 4);
    return static_cast<std::uint16_t>((red << 11) | (green << 5) | blue);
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
    bus_config.sclk_io_num =
        static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_LCD_CLK_GPIO);
    bus_config.mosi_io_num =
        qspi ? GPIO_NUM_NC
             : static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_LCD_DATA0_GPIO);
    bus_config.miso_io_num = -1;
    bus_config.quadhd_io_num = -1;
    bus_config.quadwp_io_num = -1;
    bus_config.data0_io_num = -1;
    bus_config.data1_io_num = -1;
    bus_config.data2_io_num = -1;
    bus_config.data3_io_num = -1;
    bus_config.max_transfer_sz = static_cast<int>(kDmaChunkBytes);
    if (qspi) {
        bus_config.data0_io_num =
            static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_LCD_DATA0_GPIO);
        bus_config.data1_io_num =
            static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_LCD_DATA1_GPIO);
        bus_config.data2_io_num =
            static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_LCD_DATA2_GPIO);
        bus_config.data3_io_num =
            static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_LCD_DATA3_GPIO);
    }
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &bus_config,
                                           SPI_DMA_CH_AUTO),
                        kTag, "Failed to initialize LCD SPI bus");

    esp_lcd_panel_io_spi_config_t io_config{};
    io_config.cs_gpio_num =
        static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_LCD_CS_GPIO);
    io_config.dc_gpio_num =
        qspi ? GPIO_NUM_NC
             : static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_LCD_DC_GPIO);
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
    panel_config.reset_gpio_num =
        static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_LCD_RESET_GPIO);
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

    volatile const int backlight_gpio =
        CONFIG_KCAN_NAVBALL_LCD_BACKLIGHT_GPIO;
    if (backlight_gpio >= 0 && backlight_gpio < 64) {
        gpio_config_t backlight_config{};
        backlight_config.pin_bit_mask =
            1ULL << static_cast<unsigned>(backlight_gpio);
        backlight_config.mode = GPIO_MODE_OUTPUT;
        backlight_config.pull_up_en = GPIO_PULLUP_DISABLE;
        backlight_config.pull_down_en = GPIO_PULLDOWN_DISABLE;
        backlight_config.intr_type = GPIO_INTR_DISABLE;
        ESP_RETURN_ON_ERROR(gpio_config(&backlight_config), kTag,
                            "Failed to configure backlight GPIO");
        ESP_RETURN_ON_ERROR(
            gpio_set_level(static_cast<gpio_num_t>(backlight_gpio), 1),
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

void LcdDisplay::fill_hemisphere(std::int16_t center_x,
                                 std::int16_t center_y,
                                 std::int16_t radius, bool upper,
                                 kcan::modules::DisplayColor color) {
    const std::uint16_t pixel_color = display_color(color);
    for (std::int16_t offset_y = -radius; offset_y <= radius; ++offset_y) {
        if ((upper && offset_y > 0) || (!upper && offset_y < 0)) {
            continue;
        }
        const auto square = static_cast<std::int32_t>(radius) * radius -
                            static_cast<std::int32_t>(offset_y) * offset_y;
        const auto half_width =
            static_cast<std::int16_t>(std::sqrt(static_cast<float>(square)));
        const std::int16_t y =
            static_cast<std::int16_t>(center_y + offset_y);
        draw_line_rgb565(static_cast<std::int16_t>(center_x - half_width), y,
                         static_cast<std::int16_t>(center_x + half_width), y,
                         pixel_color);
    }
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
    const auto draw_symbol = [this, marker, x, y](std::uint16_t symbol_color,
                                                  std::int16_t size) {
        switch (marker) {
            case kcan::modules::NavballMarker::Prograde:
                draw_line_rgb565(x, y - size, x - size, y + size, symbol_color);
                draw_line_rgb565(x - size, y + size, x + size, y + size,
                                 symbol_color);
                draw_line_rgb565(x + size, y + size, x, y - size,
                                 symbol_color);
                break;
            case kcan::modules::NavballMarker::Retrograde:
                draw_line_rgb565(x, y + size, x - size, y - size, symbol_color);
                draw_line_rgb565(x - size, y - size, x + size, y - size,
                                 symbol_color);
                draw_line_rgb565(x + size, y - size, x, y + size,
                                 symbol_color);
                break;
            case kcan::modules::NavballMarker::Target:
                draw_circle_rgb565(x, y, size, symbol_color);
                draw_line_rgb565(x - size - 2, y, x + size + 2, y,
                                 symbol_color);
                draw_line_rgb565(x, y - size - 2, x, y + size + 2,
                                 symbol_color);
                break;
            case kcan::modules::NavballMarker::AntiTarget:
                draw_line_rgb565(x - size, y - size, x + size, y + size,
                                 symbol_color);
                draw_line_rgb565(x - size, y + size, x + size, y - size,
                                 symbol_color);
                break;
            case kcan::modules::NavballMarker::Maneuver:
                draw_line_rgb565(x, y - size, x + size, y, symbol_color);
                draw_line_rgb565(x + size, y, x, y + size, symbol_color);
                draw_line_rgb565(x, y + size, x - size, y, symbol_color);
                draw_line_rgb565(x - size, y, x, y - size, symbol_color);
                break;
        }
    };

    draw_symbol(kBlack, 9);
    draw_symbol(color, 7);
    fill_rect(x - 3, y - 3, 7, 7, color);
}

void LcdDisplay::draw_text(std::int16_t x, std::int16_t y, const char* text,
                           kcan::modules::DisplayColor color) {
    draw_text_rgb565(x, y, text, display_color(color));
}

void LcdDisplay::draw_pill(
    std::int16_t center_x, std::int16_t center_y, const char* text,
    kcan::modules::NavballPillStyle style, std::int16_t angle_degrees) {
    if (text == nullptr) {
        return;
    }

    std::uint16_t background = 0x4208;
    std::uint16_t foreground = kGrid;
    switch (style) {
        case kcan::modules::NavballPillStyle::Inactive:
            break;
        case kcan::modules::NavballPillStyle::SasActive:
            background = 0x07E0;
            foreground = kBlack;
            break;
        case kcan::modules::NavballPillStyle::RcsActive:
            background = 0x07FF;
            foreground = kBlack;
            break;
        case kcan::modules::NavballPillStyle::Target:
            background = 0xFFE0;
            foreground = kBlack;
            break;
        case kcan::modules::NavballPillStyle::Warning:
            background = 0xF800;
            foreground = kWhite;
            break;
    }

    std::int16_t text_length = 0;
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        ++text_length;
    }
    const std::int16_t pill_width =
        static_cast<std::int16_t>(text_length * 8 + 12);
    constexpr std::int16_t kPillHeight = 20;
    constexpr std::int16_t kRadius = kPillHeight / 2;
    constexpr float kDegreesToRadians = 0.017453292519943295f;
    const float angle = angle_degrees * kDegreesToRadians;
    const float cosine = std::cos(angle);
    const float sine = std::sin(angle);
    for (std::int16_t row = 0; row < kPillHeight; ++row) {
        const std::int16_t offset_y = row - kRadius;
        const auto half_width = static_cast<std::int16_t>(std::sqrt(
            static_cast<float>(kRadius * kRadius - offset_y * offset_y)));
        for (std::int16_t column = kRadius - half_width;
             column <= pill_width - kRadius + half_width; ++column) {
            const float local_x = column - pill_width / 2.0f;
            const float local_y = offset_y;
            set_pixel(
                static_cast<std::int16_t>(std::lround(
                    center_x + local_x * cosine - local_y * sine)),
                static_cast<std::int16_t>(std::lround(
                    center_y + local_x * sine + local_y * cosine)),
                background);
        }
    }

    const float text_local_x = 6.0f - pill_width / 2.0f;
    const float text_local_y = 5.0f - kPillHeight / 2.0f;
    draw_text_rotated_rgb565(
        static_cast<std::int16_t>(std::lround(
            center_x + text_local_x * cosine - text_local_y * sine)),
        static_cast<std::int16_t>(std::lround(
            center_y + text_local_x * sine + text_local_y * cosine)),
        text, foreground, angle_degrees);
}

void LcdDisplay::draw_text_rgb565(std::int16_t x, std::int16_t y,
                                  const char* text, std::uint16_t color) {
    if (text == nullptr) {
        return;
    }
    constexpr std::int16_t kScale = 2;
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        const Glyph* glyph = find_glyph(*cursor);
        for (std::int16_t row = 0; row < 5; ++row) {
            for (std::int16_t column = 0; column < 3; ++column) {
                if ((glyph->rows[row] & (1U << (2 - column))) != 0) {
                    fill_rect(x + column * kScale, y + row * kScale,
                              kScale, kScale, color);
                }
            }
        }
        x += 4 * kScale;
    }
}

void LcdDisplay::draw_text_rotated_rgb565(
    std::int16_t x, std::int16_t y, const char* text, std::uint16_t color,
    std::int16_t angle_degrees) {
    if (text == nullptr) {
        return;
    }

    constexpr float kDegreesToRadians = 0.017453292519943295f;
    constexpr std::int16_t kScale = 2;
    const float angle = angle_degrees * kDegreesToRadians;
    const float cosine = std::cos(angle);
    const float sine = std::sin(angle);
    std::int16_t character_offset = 0;
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        const Glyph* glyph = find_glyph(*cursor);
        for (std::int16_t row = 0; row < 5; ++row) {
            for (std::int16_t column = 0; column < 3; ++column) {
                if ((glyph->rows[row] & (1U << (2 - column))) == 0) {
                    continue;
                }
                for (std::int16_t pixel_y = 0; pixel_y < kScale; ++pixel_y) {
                    for (std::int16_t pixel_x = 0; pixel_x < kScale;
                         ++pixel_x) {
                        const float local_x =
                            character_offset + column * kScale + pixel_x;
                        const float local_y = row * kScale + pixel_y;
                        set_pixel(
                            static_cast<std::int16_t>(std::lround(
                                x + local_x * cosine - local_y * sine)),
                            static_cast<std::int16_t>(std::lround(
                                y + local_x * sine + local_y * cosine)),
                            color);
                    }
                }
            }
        }
        character_offset += 4 * kScale;
    }
}

void LcdDisplay::present() {
    for (std::int16_t y = 0; y < kHeight; y += kFlushRows) {
        const std::int16_t rows = std::min<std::int16_t>(
            kFlushRows, static_cast<std::int16_t>(kHeight - y));
        const std::size_t pixels = static_cast<std::size_t>(kWidth) * rows;
        const std::uint16_t* source =
            framebuffer_ + static_cast<std::size_t>(y) * kWidth;
        for (std::size_t pixel = 0; pixel < pixels; ++pixel) {
            dma_chunk_[pixel] = static_cast<std::uint16_t>(
                (source[pixel] << 8) | (source[pixel] >> 8));
        }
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
