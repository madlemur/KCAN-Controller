/*
 * ESP32 CAN receiver and MAX7219 display chain for the readout module.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "max7219.h"
#include "readout_module.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/twai.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <cstdint>
#include <cstdlib>

namespace {

constexpr char kTag[] = "kcan_readout";
constexpr std::uint32_t kDisplayPeriodMs = 100;
constexpr TickType_t kReceiveWait = pdMS_TO_TICKS(20);

std::uint32_t now_ms() {
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

void validate_pins() {
    const int pins[] = {
        CONFIG_KCAN_READOUT_SPI_MOSI_GPIO, CONFIG_KCAN_READOUT_SPI_CLOCK_GPIO,
        CONFIG_KCAN_READOUT_SPI_CS_GPIO, CONFIG_KCAN_READOUT_CAN_TX_GPIO,
        CONFIG_KCAN_READOUT_CAN_RX_GPIO,
    };
    for (std::size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); ++i) {
        const bool valid = pins[i] >= 0 && pins[i] < GPIO_PIN_COUNT &&
            (i == 4 ? GPIO_IS_VALID_GPIO(pins[i])
                    : GPIO_IS_VALID_OUTPUT_GPIO(pins[i]));
        if (!valid) {
            ESP_LOGE(kTag, "Set valid SPI and CAN GPIOs in menuconfig");
            abort();
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (pins[i] == pins[j]) {
                ESP_LOGE(kTag, "SPI and CAN GPIOs must be distinct");
                abort();
            }
        }
    }
}

class Max7219Display {
public:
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

    esp_err_t present(
        const kcan::modules::ReadoutRow (&rows)[kcan::modules::ReadoutModule::kRows]) {
        for (std::size_t digit = 0; digit < 8; ++digit) {
            std::uint8_t command[kcan::modules::kMax7219ChainBytes];
            if (!kcan::modules::max7219_digit_command(rows, digit, command)) {
                return ESP_ERR_INVALID_ARG;
            }
            const esp_err_t result = transmit(command);
            if (result != ESP_OK) return result;
        }
        return ESP_OK;
    }

private:
    esp_err_t transmit(const std::uint8_t (&command)[kcan::modules::kMax7219ChainBytes]) {
        spi_transaction_t transaction{};
        transaction.length = sizeof(command) * 8;
        transaction.tx_buffer = command;
        return spi_device_polling_transmit(device_, &transaction);
    }

    esp_err_t broadcast(std::uint8_t address, std::uint8_t value) {
        std::uint8_t command[kcan::modules::kMax7219ChainBytes];
        kcan::modules::max7219_broadcast_command(address, value, command);
        return transmit(command);
    }

    spi_device_handle_t device_ = nullptr;
};

void start_can() {
    twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT(
        static_cast<gpio_num_t>(CONFIG_KCAN_READOUT_CAN_TX_GPIO),
        static_cast<gpio_num_t>(CONFIG_KCAN_READOUT_CAN_RX_GPIO),
        TWAI_MODE_NORMAL);
    general.rx_queue_len = 64;
    general.tx_queue_len = 0;
    const twai_timing_config_t timing = TWAI_TIMING_CONFIG_1MBITS();
    const twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    ESP_ERROR_CHECK(twai_driver_install(&general, &timing, &filter));
    ESP_ERROR_CHECK(twai_start());
}

void service_can() {
    twai_status_info_t status{};
    ESP_ERROR_CHECK(twai_get_status_info(&status));
    if (status.state == TWAI_STATE_BUS_OFF) {
        ESP_LOGW(kTag, "CAN bus off; starting recovery");
        ESP_ERROR_CHECK(twai_initiate_recovery());
    } else if (status.state == TWAI_STATE_STOPPED) {
        ESP_LOGW(kTag, "Restarting CAN");
        ESP_ERROR_CHECK(twai_start());
    }
}

}  // namespace

extern "C" void app_main() {
    validate_pins();
    Max7219Display display;
    ESP_ERROR_CHECK(display.init());
    start_can();

    kcan::modules::ReadoutModule module;
    std::uint32_t last_display = now_ms() - kDisplayPeriodMs;
    bool receive_stopped = false;
    for (;;) {
        twai_message_t message{};
        const esp_err_t result = twai_receive(&message, kReceiveWait);
        if (result == ESP_OK || result == ESP_ERR_TIMEOUT) receive_stopped = false;
        if (result == ESP_OK && message.extd && !message.rtr &&
            message.data_length_code <= kcan::kMaxPayloadBytes) {
            kcan::Frame frame{};
            frame.id = message.identifier;
            frame.length = message.data_length_code;
            for (std::uint8_t i = 0; i < frame.length; ++i) {
                frame.data[i] = message.data[i];
            }
            module.on_frame(frame, now_ms());
        } else if (result != ESP_OK && result != ESP_ERR_TIMEOUT &&
                   result != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(kTag, "CAN receive failed: %s", esp_err_to_name(result));
            vTaskDelay(pdMS_TO_TICKS(20));
        } else if (result == ESP_ERR_INVALID_STATE) {
            if (!receive_stopped) {
                ESP_LOGW(kTag, "CAN receive unavailable; checking controller state");
                receive_stopped = true;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }

        const std::uint32_t now = now_ms();
        if (now - last_display >= kDisplayPeriodMs) {
            last_display = now;
            service_can();
            kcan::modules::ReadoutRow rows[kcan::modules::ReadoutModule::kRows];
            for (std::size_t i = 0; i < kcan::modules::ReadoutModule::kRows; ++i) {
                if (!module.row(i, now, rows[i])) abort();
            }
            const esp_err_t display_result = display.present(rows);
            if (display_result != ESP_OK) {
                ESP_LOGE(kTag, "Display update failed: %s",
                         esp_err_to_name(display_result));
            }
        }
    }
}
