/*
 * ESP32 readout with MAX7219 numeric and I2C alphanumeric displays.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "max7219.h"
#include "legend.h"
#include "readout_module.h"
#include "twai_transport.h"
#ifdef CONFIG_KCAN_READOUT_DEMO_MODE
#include "demo.h"
#endif

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <cstdint>
#include <cstdlib>

namespace {

constexpr char kTag[] = "kcan_readout";
constexpr std::uint32_t kDisplayPeriodMs = 100;
constexpr std::size_t kDisplayCount = CONFIG_KCAN_READOUT_DISPLAY_COUNT;
constexpr int kUnitRowPins[kcan::modules::ReadoutModule::kRows] = {
    CONFIG_KCAN_READOUT_UNIT_ROW0_GPIO,
    CONFIG_KCAN_READOUT_UNIT_ROW1_GPIO,
    CONFIG_KCAN_READOUT_UNIT_ROW2_GPIO,
    CONFIG_KCAN_READOUT_UNIT_ROW3_GPIO,
};
constexpr int kUnitColumnPins[3] = {
    CONFIG_KCAN_READOUT_UNIT_M_GPIO,
    CONFIG_KCAN_READOUT_UNIT_KM_GPIO,
    CONFIG_KCAN_READOUT_UNIT_PER_SEC_GPIO,
};
#ifndef CONFIG_KCAN_READOUT_DEMO_MODE
constexpr TickType_t kReceiveWait = pdMS_TO_TICKS(20);
kcan::esp32::TwaiTransport can;
#endif

/// Return the monotonic timer in milliseconds, wrapping at 32 bits.
std::uint32_t now_ms() {
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

/// Abort unless required pins are valid, distinct, and output-capable where
/// needed. Live mode additionally validates CAN TX and RX.
void validate_pins() {
    const int output_pins[] = {
        CONFIG_KCAN_READOUT_SPI_MOSI_GPIO, CONFIG_KCAN_READOUT_SPI_CLOCK_GPIO,
        CONFIG_KCAN_READOUT_SPI_CS_GPIO, CONFIG_KCAN_READOUT_I2C_SDA_GPIO,
        CONFIG_KCAN_READOUT_I2C_SCL_GPIO,
#ifndef CONFIG_KCAN_READOUT_DEMO_MODE
        CONFIG_KCAN_READOUT_CAN_TX_GPIO,
#endif
        kUnitRowPins[0], kUnitRowPins[1], kUnitRowPins[2], kUnitRowPins[3],
        kUnitColumnPins[0], kUnitColumnPins[1], kUnitColumnPins[2],
    };
    for (std::size_t i = 0; i < sizeof(output_pins) / sizeof(output_pins[0]); ++i) {
        const bool valid = output_pins[i] >= 0 &&
            output_pins[i] < GPIO_PIN_COUNT &&
            GPIO_IS_VALID_OUTPUT_GPIO(output_pins[i]);
        if (!valid) {
            ESP_LOGE(kTag, "Set valid SPI, I2C, unit LED and CAN TX GPIOs");
            abort();
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (output_pins[i] == output_pins[j]) {
                ESP_LOGE(kTag, "SPI, I2C, unit LED and CAN TX GPIOs must be distinct");
                abort();
            }
        }
    }
#ifndef CONFIG_KCAN_READOUT_DEMO_MODE
    const int can_rx = CONFIG_KCAN_READOUT_CAN_RX_GPIO;
    if (can_rx < 0 || can_rx >= GPIO_PIN_COUNT ||
        !GPIO_IS_VALID_GPIO(can_rx)) {
        ESP_LOGE(kTag, "Set a valid CAN RX GPIO");
        abort();
    }
    for (const int output_pin : output_pins) {
        if (can_rx == output_pin) {
            ESP_LOGE(kTag, "CAN RX GPIO must be distinct");
            abort();
        }
    }
#endif
}

class Max7219Display {
public:
    /// Configure the SPI bus and display chain, blank digits, and enable it.
    /// Return the first error; allocated SPI resources are not cleaned up.
    esp_err_t init() {
        spi_bus_config_t bus{};
        bus.mosi_io_num = CONFIG_KCAN_READOUT_SPI_MOSI_GPIO;
        bus.miso_io_num = -1;
        bus.sclk_io_num = CONFIG_KCAN_READOUT_SPI_CLOCK_GPIO;
        bus.quadwp_io_num = -1;
        bus.quadhd_io_num = -1;
        bus.data4_io_num = -1;
        bus.data5_io_num = -1;
        bus.data6_io_num = -1;
        bus.data7_io_num = -1;
        bus.max_transfer_sz = kcan::modules::kMax7219ChainBytes;
        esp_err_t result = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_DISABLED);
        if (result != ESP_OK) return result;

        spi_device_interface_config_t device{};
        device.clock_speed_hz = 1000000;
        device.mode = 0;
        device.spics_io_num = CONFIG_KCAN_READOUT_SPI_CS_GPIO;
        device.queue_size = 1;
        result = spi_bus_add_device(SPI2_HOST, &device, &device_);
        if (result != ESP_OK) return result;

        const std::uint8_t settings[][2] = {
            {0x0c, 0x00},  // Shutdown while initializing.
            {0x0f, 0x00},  // Display test off.
            {0x09, 0xff},  // Code B decoding for all digits.
            {0x0b, 0x07},  // Scan all eight digits.
            {0x0a, CONFIG_KCAN_READOUT_INTENSITY},
        };
        for (const auto& setting : settings) {
            result = broadcast(setting[0], setting[1]);
            if (result != ESP_OK) return result;
        }
        for (std::uint8_t digit = 1; digit <= 8; ++digit) {
            result = broadcast(digit, 0x0f);
            if (result != ESP_OK) return result;
        }
        return broadcast(0x0c, 0x01);
    }

    /// Send all eight digit registers for the configured number of rows.
    /// Return the first encoding or SPI error; a partial update is possible.
    /// The write-only display cannot report whether it is physically connected.
    esp_err_t present(
        const kcan::modules::ReadoutRow (&rows)[kcan::modules::ReadoutModule::kRows]) {
        for (std::size_t digit = 0; digit < 8; ++digit) {
            std::uint8_t command[kcan::modules::kMax7219ChainBytes];
            if (!kcan::modules::max7219_digit_command(rows, digit, command,
                                                       kDisplayCount)) {
                return ESP_ERR_INVALID_ARG;
            }
            const esp_err_t result = transmit(command);
            if (result != ESP_OK) return result;
        }
        return ESP_OK;
    }

private:
    /// Send the configured number of chain commands using polling SPI.
    esp_err_t transmit(const std::uint8_t (&command)[kcan::modules::kMax7219ChainBytes]) {
        spi_transaction_t transaction{};
        transaction.length = kDisplayCount * 2 * 8;
        transaction.tx_buffer = command;
        return spi_device_polling_transmit(device_, &transaction);
    }

    /// Encode and send the same register setting to every configured display.
    esp_err_t broadcast(std::uint8_t address, std::uint8_t value) {
        std::uint8_t command[kcan::modules::kMax7219ChainBytes];
        if (!kcan::modules::max7219_broadcast_command(address, value, command,
                                                      kDisplayCount)) {
            return ESP_ERR_INVALID_ARG;
        }
        return transmit(command);
    }

    spi_device_handle_t device_ = nullptr;
};

class UnitIndicators {
public:
    esp_err_t init() {
        for (const int pin : kUnitRowPins) {
            gpio_config_t config{};
            config.pin_bit_mask = 1ULL << pin;
            config.mode = GPIO_MODE_OUTPUT;
            config.pull_up_en = GPIO_PULLUP_DISABLE;
            config.pull_down_en = GPIO_PULLDOWN_DISABLE;
            config.intr_type = GPIO_INTR_DISABLE;
            const esp_err_t result = gpio_config(&config);
            if (result != ESP_OK) return result;
        }
        for (const int pin : kUnitColumnPins) {
            gpio_config_t config{};
            config.pin_bit_mask = 1ULL << pin;
            config.mode = GPIO_MODE_OUTPUT;
            config.pull_up_en = GPIO_PULLUP_DISABLE;
            config.pull_down_en = GPIO_PULLDOWN_DISABLE;
            config.intr_type = GPIO_INTR_DISABLE;
            const esp_err_t result = gpio_config(&config);
            if (result != ESP_OK) return result;
        }
        for (const int pin : kUnitRowPins) {
            const esp_err_t result =
                gpio_set_level(static_cast<gpio_num_t>(pin), 0);
            if (result != ESP_OK) return result;
        }
        for (const int pin : kUnitColumnPins) {
            const esp_err_t result =
                gpio_set_level(static_cast<gpio_num_t>(pin), 1);
            if (result != ESP_OK) return result;
        }
        active_[0][0] = active_[0][1] = active_[0][2] = false;
        active_[1][0] = active_[1][1] = active_[1][2] = false;
        active_[2][0] = active_[2][1] = active_[2][2] = false;
        active_[3][0] = active_[3][1] = active_[3][2] = false;
        return ESP_OK;
    }

    esp_err_t present(
        const kcan::modules::ReadoutRow (&rows)[kcan::modules::ReadoutModule::kRows]) {
        for (std::size_t row = 0; row < kDisplayCount; ++row) {
            bool metres = false;
            bool kilometres = false;
            bool per_second = false;
            if (rows[row].state == kcan::modules::ReadoutState::Available) {
                switch (rows[row].unit) {
                    case kcan::modules::ReadoutUnit::Metres:
                        metres = true;
                        break;
                    case kcan::modules::ReadoutUnit::Kilometres:
                        kilometres = true;
                        break;
                    case kcan::modules::ReadoutUnit::MetresPerSecond:
                        metres = true;
                        per_second = true;
                        break;
                    case kcan::modules::ReadoutUnit::KilometresPerSecond:
                        kilometres = true;
                        per_second = true;
                        break;
                    default:
                        break;
                }
            }
            active_[row][0] = metres;
            active_[row][1] = kilometres;
            active_[row][2] = per_second;
        }
        for (std::size_t row = kDisplayCount;
             row < kcan::modules::ReadoutModule::kRows; ++row) {
            active_[row][0] = false;
            active_[row][1] = false;
            active_[row][2] = false;
        }

        for (std::size_t row = 0; row < kcan::modules::ReadoutModule::kRows;
             ++row) {
            for (const int pin : kUnitRowPins) {
                const esp_err_t result =
                    gpio_set_level(static_cast<gpio_num_t>(pin), 0);
                if (result != ESP_OK) return result;
            }
            for (std::size_t column = 0; column < 3; ++column) {
                const esp_err_t result = gpio_set_level(
                    static_cast<gpio_num_t>(kUnitColumnPins[column]),
                    active_[row][column] ? 0 : 1);
                if (result != ESP_OK) return result;
            }
            esp_err_t result =
                gpio_set_level(static_cast<gpio_num_t>(kUnitRowPins[row]), 1);
            if (result != ESP_OK) return result;
            esp_rom_delay_us(800);
        }
        for (const int pin : kUnitRowPins) {
            const esp_err_t result =
                gpio_set_level(static_cast<gpio_num_t>(pin), 0);
            if (result != ESP_OK) return result;
        }
        for (const int pin : kUnitColumnPins) {
            const esp_err_t result =
                gpio_set_level(static_cast<gpio_num_t>(pin), 1);
            if (result != ESP_OK) return result;
        }
        return ESP_OK;
    }

private:
    bool active_[kcan::modules::ReadoutModule::kRows][3]{};
};

class LegendDisplay {
public:
    /// Create an I2C bus and legend device; return the first driver error.
    /// Allocated resources are not cleaned up on failure or shutdown.
    esp_err_t setup() {
        i2c_master_bus_config_t bus_config{};
        bus_config.i2c_port = I2C_NUM_0;
        bus_config.sda_io_num = static_cast<gpio_num_t>(CONFIG_KCAN_READOUT_I2C_SDA_GPIO);
        bus_config.scl_io_num = static_cast<gpio_num_t>(CONFIG_KCAN_READOUT_I2C_SCL_GPIO);
        bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
        bus_config.glitch_ignore_cnt = 7;
        bus_config.flags.enable_internal_pullup = true;
        i2c_master_bus_handle_t bus = nullptr;
        esp_err_t result = i2c_new_master_bus(&bus_config, &bus);
        if (result != ESP_OK) return result;

        i2c_device_config_t config{};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = CONFIG_KCAN_READOUT_LEGEND_ADDRESS;
        config.scl_speed_hz = 100000;
        result = i2c_master_bus_add_device(bus, &config, &device_);
        return result;
    }

    /// Initialize, clear, and enable the legend; return the first I2C error.
    /// Requires successful setup and can leave the display partially initialized.
    esp_err_t init() {
        const std::uint8_t commands[] = {
            0x21, 0x80,
            static_cast<std::uint8_t>(0xe0 | CONFIG_KCAN_READOUT_LEGEND_INTENSITY),
        };
        for (const std::uint8_t command : commands) {
            const esp_err_t result = i2c_master_transmit(device_, &command, 1, 100);
            if (result != ESP_OK) return result;
        }
        const std::uint8_t clear[17]{};
        const esp_err_t result = i2c_master_transmit(device_, clear, sizeof(clear), 100);
        if (result != ESP_OK) return result;
        const std::uint8_t enable = 0x81;
        return i2c_master_transmit(device_, &enable, 1, 100);
    }

    /// Encode and send a row label, returning an encoding or I2C error.
    esp_err_t present(const kcan::modules::ReadoutRow& row) {
        std::uint8_t data[kcan::modules::kLegendBytes];
        if (!kcan::modules::encode_legend(row.label, data)) {
            return ESP_ERR_INVALID_ARG;
        }
        return i2c_master_transmit(device_, data, sizeof(data), 100);
    }

private:
    i2c_master_dev_handle_t device_ = nullptr;
};

/// Attempt legend initialization up to three times with delays and logging.
/// Return false after exhaustion; requires successful I2C setup.
bool connect_legend(LegendDisplay& legend) {
    const int result = kcan::modules::retry_legend_init(
        /// Initialize and log a failed numbered attempt.
        [&legend](int attempt) {
            const esp_err_t error = legend.init();
            if (error != ESP_OK) {
                ESP_LOGE(kTag, "Legend initialization attempt %d failed: %s",
                         attempt, esp_err_to_name(error));
            }
            return error;
        },
        /// Delay between failed initialization attempts.
        [](std::uint32_t delay_ms) { vTaskDelay(pdMS_TO_TICKS(delay_ms)); });
    if (result != ESP_OK) {
        ESP_LOGE(kTag, "Legend unavailable; readout stopped. Reset to retry.");
        return false;
    }
    return true;
}

#ifndef CONFIG_KCAN_READOUT_DEMO_MODE
/// Start TWAI on the configured pins, aborting on driver failure.
void start_can() {
    ESP_ERROR_CHECK(can.start(
        static_cast<gpio_num_t>(CONFIG_KCAN_READOUT_CAN_TX_GPIO),
        static_cast<gpio_num_t>(CONFIG_KCAN_READOUT_CAN_RX_GPIO)));
}

/// Poll CAN status, request bus-off recovery, and report transport errors.
/// Abort on status or recovery failure.
void service_can() {
    twai_node_status_t status{};
    ESP_ERROR_CHECK(can.status(status));
    ESP_ERROR_CHECK(can.recover(status.state));
    can.report_errors(kTag);
}
#endif

}  // namespace

/// Initialize displays and run either demo updates or live CAN reception.
/// Numeric update errors are logged and retried on later refreshes. Exhausted
/// legend retries stop the loop; after an update failure it attempts to blank
/// numeric rows first. Initialization and live CAN error paths may abort.
extern "C" void app_main() {
    validate_pins();
    UnitIndicators unit_indicators;
    ESP_ERROR_CHECK(unit_indicators.init());
    Max7219Display display;
    ESP_ERROR_CHECK(display.init());
    LegendDisplay legend;
    const esp_err_t legend_setup = legend.setup();
    if (legend_setup != ESP_OK) {
        ESP_LOGE(kTag, "Legend I2C setup failed: %s; readout stopped",
                 esp_err_to_name(legend_setup));
        return;
    }
    if (!connect_legend(legend)) return;
#ifndef CONFIG_KCAN_READOUT_DEMO_MODE
    start_can();
#else
    ESP_LOGI(kTag, "Demo mode: cycling legends and values (no CAN)");
#endif

    kcan::modules::ReadoutModule module;
#ifdef CONFIG_KCAN_READOUT_DEMO_MODE
    const std::uint32_t demo_start = now_ms();
#endif
    std::uint32_t last_display = now_ms() - kDisplayPeriodMs;
    for (;;) {
#ifndef CONFIG_KCAN_READOUT_DEMO_MODE
        kcan::esp32::ReceivedFrame received{};
        const esp_err_t result = can.receive(received, kReceiveWait);
        if (result == ESP_OK) {
            if (received.valid) {
                module.on_frame(received.frame, now_ms());
            }
        } else if (result != ESP_ERR_TIMEOUT) {
            ESP_LOGE(kTag, "CAN receive failed: %s", esp_err_to_name(result));
            vTaskDelay(pdMS_TO_TICKS(20));
        }
#else
        vTaskDelay(pdMS_TO_TICKS(20));
#endif

        const std::uint32_t now = now_ms();
        if (now - last_display >= kDisplayPeriodMs) {
            last_display = now;
#ifndef CONFIG_KCAN_READOUT_DEMO_MODE
            service_can();
#else
            if (!kcan::modules::update_readout_demo(module, now - demo_start, now)) {
                ESP_LOGE(kTag, "Demo update failed");
                abort();
            }
#endif
            kcan::modules::ReadoutRow rows[kcan::modules::ReadoutModule::kRows];
            for (std::size_t i = 0; i < kcan::modules::ReadoutModule::kRows; ++i) {
                if (!module.row(i, now, rows[i])) abort();
            }
            const esp_err_t unit_result = unit_indicators.present(rows);
            if (unit_result != ESP_OK) {
                ESP_LOGE(kTag, "Unit indicator update failed: %s",
                         esp_err_to_name(unit_result));
            }
            const esp_err_t display_result = display.present(rows);
            if (display_result != ESP_OK) {
                ESP_LOGE(kTag, "Display update failed: %s",
                         esp_err_to_name(display_result));
            }
            const esp_err_t legend_result = legend.present(rows[0]);
            if (legend_result != ESP_OK) {
                ESP_LOGE(kTag, "Legend update failed: %s",
                         esp_err_to_name(legend_result));
                if (!connect_legend(legend)) {
                    kcan::modules::ReadoutRow blank[kcan::modules::ReadoutModule::kRows];
                    const esp_err_t blank_result = display.present(blank);
                    if (blank_result != ESP_OK) {
                        ESP_LOGE(kTag, "Failed to blank displays: %s",
                                 esp_err_to_name(blank_result));
                    }
                    return;
                }
            }
        }
    }
}
