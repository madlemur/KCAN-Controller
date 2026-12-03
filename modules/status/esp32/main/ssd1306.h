/*
 * Minimal SSD1306 128x64 driver over the ESP-IDF I2C master.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

#include <cstddef>
#include <cstdint>

class Ssd1306 {
public:
    static constexpr int kWidth = 128;
    static constexpr int kHeight = 64;
    static constexpr std::size_t kBufferSize = kWidth * kHeight / 8;

    esp_err_t init(int sda_gpio, int scl_gpio, std::uint8_t address,
                   bool rotate_180);
    // `pixels` is kBufferSize bytes in page layout (see MonoCanvas).
    esp_err_t present(const std::uint8_t* pixels);

private:
    esp_err_t command(const std::uint8_t* bytes, std::size_t length);

    i2c_master_dev_handle_t device_ = nullptr;
};
