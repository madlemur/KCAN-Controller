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

    /// Create an I2C bus and device, then initialize the 128x64 panel.
    /// Returns the first driver error; failures after allocation do not clean
    /// up the bus or device. There is no shutdown or retry cleanup path.
    esp_err_t init(int sda_gpio, int scl_gpio, std::uint8_t address,
                   bool rotate_180);
    /// Send all eight pages from a kBufferSize-byte page-layout buffer.
    /// Requires successful init and a valid buffer; an I2C error can leave
    /// the panel partially updated and is returned without retry.
    esp_err_t present(const std::uint8_t* pixels);

private:
    /// Send up to seven command bytes over I2C with the command control byte.
    /// Returns a size or driver error; requires an initialized device.
    esp_err_t command(const std::uint8_t* bytes, std::size_t length);

    i2c_master_dev_handle_t device_ = nullptr;
};
