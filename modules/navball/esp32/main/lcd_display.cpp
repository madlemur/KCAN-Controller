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
#include <cstdlib>

namespace {

using kcan::modules::rgb565::from_display_color;

constexpr char kTag[] = "kcan_lcd";
constexpr std::int16_t kWidth = 412;
constexpr std::int16_t kHeight = 412;
constexpr std::int16_t kFlushRows = 16;
constexpr std::size_t kFramebufferBytes =
    static_cast<std::size_t>(kWidth) * kHeight * sizeof(std::uint16_t);
constexpr std::size_t kDmaChunkBytes =
    static_cast<std::size_t>(kWidth) * kFlushRows * sizeof(std::uint16_t);
constexpr TickType_t kTransferTimeout = pdMS_TO_TICKS(1000);
#if CONFIG_KCAN_NAVBALL_LCD_USE_QSPI
constexpr bool kUseQspi = true;
#else
constexpr bool kUseQspi = false;
#endif

}  // namespace

esp_err_t LcdDisplay::init() {
    ESP_LOGI(kTag, "Initializing SPD2010 LCD");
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

    auto* framebuffer = static_cast<std::uint16_t*>(
        heap_caps_malloc(kFramebufferBytes,
                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    dma_chunk_ = static_cast<std::uint16_t*>(
        heap_caps_malloc(kDmaChunkBytes,
                         MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    transfer_done_ = xSemaphoreCreateBinary();
    if (framebuffer == nullptr || dma_chunk_ == nullptr ||
        transfer_done_ == nullptr) {
        ESP_LOGE(kTag, "Unable to allocate framebuffer or DMA resources");
        return ESP_ERR_NO_MEM;
    }
    canvas_.attach(framebuffer, kWidth, kHeight);
    canvas_.clear(kcan::modules::rgb565::kBlack);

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
    io_config.trans_queue_depth = 10;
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
    canvas_.clear(from_display_color(color));
}

void LcdDisplay::fill_hemisphere(std::int16_t x, std::int16_t y,
                                 std::int16_t radius, bool upper,
                                 kcan::modules::DisplayColor color) {
    canvas_.fill_hemisphere(x, y, radius, upper, from_display_color(color));
}

void LcdDisplay::fill_horizon(std::int16_t x, std::int16_t y,
                              std::int16_t radius, float pitch,
                              float roll) {
    canvas_.fill_horizon(x, y, radius, pitch, roll);
}

void LcdDisplay::draw_circle(std::int16_t x, std::int16_t y,
                             std::int16_t radius,
                             kcan::modules::DisplayColor color) {
    canvas_.draw_circle(x, y, radius, from_display_color(color));
}

void LcdDisplay::draw_ellipse(std::int16_t x, std::int16_t y,
                              std::int16_t radius_x, std::int16_t radius_y,
                              kcan::modules::DisplayColor color) {
    canvas_.draw_ellipse(x, y, radius_x, radius_y, from_display_color(color));
}

void LcdDisplay::draw_line(std::int16_t x0, std::int16_t y0,
                           std::int16_t x1, std::int16_t y1,
                           kcan::modules::DisplayColor color) {
    canvas_.draw_line(x0, y0, x1, y1, from_display_color(color));
}

void LcdDisplay::draw_marker(kcan::modules::NavballMarker marker,
                             std::int16_t x, std::int16_t y,
                             bool front_hemisphere) {
    canvas_.draw_marker(marker, x, y, front_hemisphere);
}

void LcdDisplay::draw_text(std::int16_t x, std::int16_t y, const char* text,
                           kcan::modules::DisplayColor color) {
    canvas_.draw_text(x, y, text, from_display_color(color));
}

void LcdDisplay::draw_pill(std::int16_t center_x, std::int16_t center_y,
                           const char* text,
                           kcan::modules::NavballPillStyle style,
                           std::int16_t angle_degrees) {
    canvas_.draw_pill(center_x, center_y, text, style, angle_degrees);
}

void LcdDisplay::present() {
    static bool first_present_logged = false;
    if (!first_present_logged) {
        ESP_LOGI(kTag, "Starting first framebuffer transfer");
    }
    const std::uint16_t* framebuffer = canvas_.pixels();
    for (std::int16_t y = 0; y < kHeight; y += kFlushRows) {
        const std::int16_t rows = std::min<std::int16_t>(
            kFlushRows, static_cast<std::int16_t>(kHeight - y));
        const std::size_t pixels = static_cast<std::size_t>(kWidth) * rows;
        const std::uint16_t* source =
            framebuffer + static_cast<std::size_t>(y) * kWidth;
        for (std::size_t pixel = 0; pixel < pixels; ++pixel) {
            dma_chunk_[pixel] = static_cast<std::uint16_t>(
                (source[pixel] << 8) | (source[pixel] >> 8));
        }
        const esp_err_t result = esp_lcd_panel_draw_bitmap(
            panel_, 0, y, kWidth, y + rows, dma_chunk_);
        if (result != ESP_OK) {
            ESP_LOGE(kTag, "LCD bitmap submission failed at row %d: %s",
                     y, esp_err_to_name(result));
            abort();
        }
        if (xSemaphoreTake(transfer_done_, kTransferTimeout) != pdTRUE) {
            ESP_LOGE(kTag,
                     "Timed out waiting for LCD transfer at row %d",
                     y);
            abort();
        }
    }
    if (!first_present_logged) {
        first_present_logged = true;
        ESP_LOGI(kTag, "First framebuffer transfer complete");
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
