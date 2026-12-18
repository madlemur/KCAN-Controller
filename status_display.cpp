/*
 * KCAN Controller SH1106 status display.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "status_display.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>
#include <cstring>

#include "hardware/i2c.h"
#include "pico/mutex.h"
#include "pico/stdlib.h"

#ifndef OLED_I2C_BUS
#define OLED_I2C_BUS 0
#endif
#ifndef OLED_I2C_SDA_PIN
#define OLED_I2C_SDA_PIN 4
#endif
#ifndef OLED_I2C_SCL_PIN
#define OLED_I2C_SCL_PIN 5
#endif
#ifndef OLED_I2C_ADDRESS
#define OLED_I2C_ADDRESS 0x3C
#endif

namespace {

static_assert(OLED_I2C_BUS == 0 || OLED_I2C_BUS == 1);
static_assert(OLED_I2C_SDA_PIN < NUM_BANK0_GPIOS);
static_assert(OLED_I2C_SCL_PIN < NUM_BANK0_GPIOS);
static_assert(OLED_I2C_SDA_PIN != OLED_I2C_SCL_PIN);
static_assert(OLED_I2C_ADDRESS >= 0x03 && OLED_I2C_ADDRESS <= 0x77);

constexpr std::size_t kDisplayWidth = 128;
constexpr std::size_t kDisplayHeight = 64;
constexpr std::size_t kDisplayPages = kDisplayHeight / 8;
constexpr std::size_t kMaxLineLength = 21;
constexpr std::uint8_t kColumnOffset = 2;
constexpr std::uint8_t kDisplayAddress = OLED_I2C_ADDRESS;
constexpr std::uint32_t kI2cTimeoutUs = 10000;

struct Glyph {
    char character;
    std::array<std::uint8_t, 5> rows;
};

constexpr Glyph kFont[] = {
    {'0', {7, 5, 5, 5, 7}}, {'1', {2, 6, 2, 2, 7}},
    {'2', {7, 1, 7, 4, 7}}, {'3', {7, 1, 7, 1, 7}},
    {'4', {5, 5, 7, 1, 1}}, {'5', {7, 4, 7, 1, 7}},
    {'6', {7, 4, 7, 5, 7}}, {'7', {7, 1, 1, 1, 1}},
    {'8', {7, 5, 7, 5, 7}}, {'9', {7, 5, 7, 1, 7}},
    {'A', {2, 5, 7, 5, 5}}, {'B', {6, 5, 6, 5, 6}},
    {'C', {3, 4, 4, 4, 3}}, {'D', {6, 5, 5, 5, 6}},
    {'E', {7, 4, 6, 4, 7}}, {'F', {7, 4, 6, 4, 4}},
    {'G', {3, 4, 5, 5, 3}}, {'H', {5, 5, 7, 5, 5}},
    {'I', {7, 2, 2, 2, 7}}, {'J', {1, 1, 1, 5, 2}},
    {'K', {5, 5, 6, 5, 5}}, {'L', {4, 4, 4, 4, 7}},
    {'M', {5, 7, 7, 5, 5}}, {'N', {5, 7, 7, 7, 5}},
    {'O', {2, 5, 5, 5, 2}}, {'P', {6, 5, 6, 4, 4}},
    {'Q', {2, 5, 5, 7, 3}}, {'R', {6, 5, 6, 5, 5}},
    {'S', {3, 4, 2, 1, 6}}, {'T', {7, 2, 2, 2, 2}},
    {'U', {5, 5, 5, 5, 7}}, {'V', {5, 5, 5, 5, 2}},
    {'W', {5, 5, 7, 7, 5}}, {'X', {5, 5, 2, 5, 5}},
    {'Y', {5, 5, 2, 2, 2}}, {'Z', {7, 1, 2, 4, 7}},
    {':', {0, 2, 0, 2, 0}}, {'.', {0, 0, 0, 0, 2}},
    {'-', {0, 0, 7, 0, 0}}, {'/', {1, 1, 2, 4, 4}},
};

i2c_inst_t* const kI2c = OLED_I2C_BUS == 0 ? i2c0 : i2c1;
std::array<std::uint8_t, kDisplayWidth * kDisplayPages> framebuffer{};
char wifi_status[16] = "STARTING";
char ip_address[16] = "0.0.0.0";
char krpc_status[16] = "WAITING";
char can_status[16] = "STARTING";
std::uint32_t display_network_bps = 0;
std::uint32_t display_can_fps = 0;
mutex_t display_mutex;
bool display_ready = false;
bool display_error_reported = false;

/// Writes up to 31 command bytes to the OLED over I2C.
bool write_commands(const std::uint8_t* commands, std::size_t length) {
    std::array<std::uint8_t, 32> packet{};
    if (length + 1 > packet.size()) {
        return false;
    }
    packet[0] = 0x00;
    std::memcpy(packet.data() + 1, commands, length);
    return i2c_write_timeout_us(kI2c, kDisplayAddress, packet.data(),
                                length + 1, false, kI2cTimeoutUs) ==
           static_cast<int>(length + 1);
}

/// Logs the first display I2C error and disables further rendering.
void report_display_error(const char* operation) {
    if (!display_error_reported) {
        std::printf("OLED I2C communication failed (%s)\n", operation);
        display_error_reported = true;
    }
    display_ready = false;
}

/// Sets a framebuffer pixel; caller must supply in-bounds coordinates.
void set_pixel(std::size_t x, std::size_t y) {
    const std::size_t index = (y / 8) * kDisplayWidth + x;
    framebuffer[index] |= static_cast<std::uint8_t>(1u << (y % 8));
}

/// Finds an uppercase glyph, mapping ASCII lowercase to uppercase; returns nullptr if absent.
const Glyph* find_glyph(char character) {
    if (character >= 'a' && character <= 'z') {
        character = static_cast<char>(character - 'a' + 'A');
    }
    for (const Glyph& glyph : kFont) {
        if (glyph.character == character) {
            return &glyph;
        }
    }
    return nullptr;
}

/// Formats a rate as decimal or MAX above 999, respecting output capacity.
void format_rate(std::uint32_t rate, char* output, std::size_t capacity) {
    if (rate > 999) {
        std::snprintf(output, capacity, "MAX");
    } else {
        std::snprintf(output, capacity, "%u",
                      static_cast<unsigned>(rate));
    }
}

/// Draws up to 21 characters in the framebuffer; unknown glyphs are blank.
/// Caller must ensure the resulting pixel coordinates fit the display.
void draw_text(std::size_t x, std::size_t y, const char* text) {
    const std::size_t length = std::min(std::strlen(text), kMaxLineLength);
    for (std::size_t character_index = 0;
         character_index < length; ++character_index) {
        const Glyph* glyph = find_glyph(text[character_index]);
        if (glyph == nullptr) {
            continue;
        }
        for (std::size_t row = 0; row < glyph->rows.size(); ++row) {
            for (std::size_t column = 0; column < 3; ++column) {
                if ((glyph->rows[row] & (1u << (2 - column))) == 0) {
                    continue;
                }
                for (std::size_t dy = 0; dy < 2; ++dy) {
                    for (std::size_t dx = 0; dx < 2; ++dx) {
                        set_pixel(x + character_index * 6 + column * 2 + dx,
                                  y + row * 2 + dy);
                    }
                }
            }
        }
    }
}

/// Redraws all display pages over I2C when ready.
/// Disables rendering after the first failed page write.
void render() {
    if (!display_ready) {
        return;
    }

    framebuffer.fill(0);

    char line[32];
    std::snprintf(line, sizeof(line), "WIFI: %s", wifi_status);
    draw_text(1, 2, line);
    std::snprintf(line, sizeof(line), "IP: %s", ip_address);
    draw_text(1, 16, line);
    std::snprintf(line, sizeof(line), "KRPC: %s", krpc_status);
    draw_text(1, 28, line);
    std::snprintf(line, sizeof(line), "CAN: %s", can_status);
    draw_text(1, 40, line);

    char network_rate[5];
    char can_rate[5];
    format_rate(display_network_bps, network_rate, sizeof(network_rate));
    format_rate(display_can_fps, can_rate, sizeof(can_rate));
    std::snprintf(line, sizeof(line), "NET %sB/S CAN %sF/S",
                  network_rate, can_rate);
    draw_text(1, 52, line);

    for (std::size_t page = 0; page < kDisplayPages; ++page) {
        const std::uint8_t commands[] = {
            static_cast<std::uint8_t>(0xB0 | page),
            static_cast<std::uint8_t>(kColumnOffset & 0x0F),
            static_cast<std::uint8_t>(0x10 | (kColumnOffset >> 4)),
        };
        if (!write_commands(commands, sizeof(commands))) {
            report_display_error("page command");
            return;
        }

        std::array<std::uint8_t, kDisplayWidth + 1> packet{};
        packet[0] = 0x40;
        std::memcpy(packet.data() + 1,
                    framebuffer.data() + page * kDisplayWidth,
                    kDisplayWidth);
        if (i2c_write_timeout_us(kI2c, kDisplayAddress, packet.data(),
                                 packet.size(), false, kI2cTimeoutUs) !=
            static_cast<int>(packet.size())) {
            report_display_error("page data");
            return;
        }
    }
}

/// Copies a null-terminated status string, truncating to fit the destination.
void copy_status(char* destination, std::size_t capacity,
                 const char* value) {
    std::snprintf(destination, capacity, "%s", value);
}

}  // namespace

bool status_display_init() {
    mutex_init(&display_mutex);
    i2c_init(kI2c, 400 * 1000);
    gpio_set_function(OLED_I2C_SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(OLED_I2C_SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(OLED_I2C_SDA_PIN);
    gpio_pull_up(OLED_I2C_SCL_PIN);

    constexpr std::uint8_t init_commands[] = {
        0xAE,       // Display off
        0xD5, 0x80, // Display clock
        0xA8, 0x3F, // Multiplex ratio
        0xD3, 0x00, // Display offset
        0x40,       // Start line 0
        0xAD, 0x8B, // SH1106 DC-DC converter on
        0x8D, 0x14, // SSD1306-compatible charge pump
        0xA1,       // Segment remap
        0xC8,       // COM scan direction
        0xDA, 0x12, // COM pins
        0x81, 0x80, // Contrast
        0xD9, 0x1F, // Pre-charge period
        0xDB, 0x40, 0x33, // VCOMH deselect and pump voltage
        0x20, 0x02, // Page addressing mode on SSD1306-compatible panels
        0xA4,       // Display follows RAM
        0xA6,       // Normal display
    };
    if (!write_commands(init_commands, sizeof(init_commands))) {
        return false;
    }

    display_ready = true;
    sleep_ms(100);
    render();
    if (!display_ready) {
        return false;
    }

    constexpr std::uint8_t display_on = 0xAF;
    if (!write_commands(&display_on, 1)) {
        report_display_error("display on");
    }
    return display_ready;
}

void status_display_set_wifi_status(const char* status) {
    mutex_enter_blocking(&display_mutex);
    copy_status(wifi_status, sizeof(wifi_status), status);
    render();
    mutex_exit(&display_mutex);
}

void status_display_set_ip_address(const char* address) {
    mutex_enter_blocking(&display_mutex);
    copy_status(ip_address, sizeof(ip_address), address);
    render();
    mutex_exit(&display_mutex);
}

void status_display_set_krpc_status(const char* status) {
    mutex_enter_blocking(&display_mutex);
    copy_status(krpc_status, sizeof(krpc_status), status);
    render();
    mutex_exit(&display_mutex);
}

void status_display_set_can_status(const char* status) {
    mutex_enter_blocking(&display_mutex);
    copy_status(can_status, sizeof(can_status), status);
    render();
    mutex_exit(&display_mutex);
}

void status_display_set_traffic(std::uint32_t network_bytes_per_second,
                                std::uint32_t can_frames_per_second) {
    mutex_enter_blocking(&display_mutex);
    display_network_bps = network_bytes_per_second;
    display_can_fps = can_frames_per_second;
    render();
    mutex_exit(&display_mutex);
}
