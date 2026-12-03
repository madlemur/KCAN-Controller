/*
 * Minimal SSD1306 128x64 driver over the ESP-IDF I2C master.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "ssd1306.h"

#include <cstring>

namespace {

constexpr std::uint8_t kControlCommand = 0x00;
constexpr std::uint8_t kControlData = 0x40;
constexpr int kTimeoutMs = 100;
constexpr int kPageCount = Ssd1306::kHeight / 8;

struct InitCommand {
    std::uint8_t opcode;
    bool has_argument;
    std::uint8_t argument;
};

}  // namespace

esp_err_t Ssd1306::command(const std::uint8_t* bytes, std::size_t length) {
    std::uint8_t buffer[8];
    if (length + 1 > sizeof(buffer)) {
        return ESP_ERR_INVALID_SIZE;
    }
    buffer[0] = kControlCommand;
    std::memcpy(buffer + 1, bytes, length);
    return i2c_master_transmit(device_, buffer, length + 1, kTimeoutMs);
}

esp_err_t Ssd1306::init(int sda_gpio, int scl_gpio, std::uint8_t address,
                        bool rotate_180) {
    i2c_master_bus_config_t bus_config = {};
    bus_config.i2c_port = I2C_NUM_0;
    bus_config.sda_io_num = static_cast<gpio_num_t>(sda_gpio);
    bus_config.scl_io_num = static_cast<gpio_num_t>(scl_gpio);
    bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_config.glitch_ignore_cnt = 7;
    bus_config.flags.enable_internal_pullup = true;
    i2c_master_bus_handle_t bus = nullptr;
    esp_err_t result = i2c_new_master_bus(&bus_config, &bus);
    if (result != ESP_OK) {
        return result;
    }

    i2c_device_config_t device_config = {};
    device_config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    device_config.device_address = address;
    device_config.scl_speed_hz = 400000;
    result = i2c_master_bus_add_device(bus, &device_config, &device_);
    if (result != ESP_OK) {
        return result;
    }

    const InitCommand sequence[] = {
        {0xAE, false, 0},        // display off
        {0xD5, true, 0x80},      // clock divide
        {0xA8, true, 0x3F},      // 64 rows
        {0xD3, true, 0x00},      // no display offset
        {0x40, false, 0},        // start line 0
        {0x8D, true, 0x14},      // enable charge pump
        {0x20, true, 0x02},      // page addressing mode
        {static_cast<std::uint8_t>(rotate_180 ? 0xA0 : 0xA1), false, 0},
        {static_cast<std::uint8_t>(rotate_180 ? 0xC0 : 0xC8), false, 0},
        {0xDA, true, 0x12},      // COM pin configuration
        {0x81, true, 0xCF},      // contrast
        {0xD9, true, 0xF1},      // pre-charge
        {0xDB, true, 0x40},      // VCOMH level
        {0xA4, false, 0},        // follow RAM contents
        {0xA6, false, 0},        // normal (not inverted)
        {0xAF, false, 0},        // display on
    };
    for (const InitCommand& entry : sequence) {
        const std::uint8_t bytes[] = {entry.opcode, entry.argument};
        result = command(bytes, entry.has_argument ? 2 : 1);
        if (result != ESP_OK) {
            return result;
        }
    }
    return ESP_OK;
}

esp_err_t Ssd1306::present(const std::uint8_t* pixels) {
    std::uint8_t data[1 + kWidth];
    data[0] = kControlData;
    for (int page = 0; page < kPageCount; ++page) {
        const std::uint8_t address[] = {
            static_cast<std::uint8_t>(0xB0 | page), 0x00, 0x10};
        esp_err_t result = command(address, sizeof(address));
        if (result != ESP_OK) {
            return result;
        }
        std::memcpy(data + 1, pixels + page * kWidth, kWidth);
        result = i2c_master_transmit(device_, data, sizeof(data), kTimeoutMs);
        if (result != ESP_OK) {
            return result;
        }
    }
    return ESP_OK;
}
