/*
 * KCAN status display for an ESP32 with an SSD1306 OLED. Receive-only: the
 * TWAI controller acknowledges bus traffic but the firmware never transmits.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "mono_canvas.h"
#include "ssd1306.h"
#include "status_module.h"
#include "status_screen.h"

#include "driver/twai.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <cstdint>
#include <mutex>

namespace {

constexpr char kTag[] = "kcan_status";
constexpr TickType_t kUiPeriod = pdMS_TO_TICKS(250);
constexpr std::uint32_t kErrorPassiveThreshold = 128;

kcan::modules::StatusModule status_module;
std::mutex status_mutex;

std::uint32_t now_ms() {
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

void receive_task(void*) {
    for (;;) {
        twai_message_t message{};
        const esp_err_t result = twai_receive(&message, portMAX_DELAY);
        if (result != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        std::lock_guard<std::mutex> lock(status_mutex);
        status_module.tick(now_ms());
        if (!message.extd || message.rtr ||
            message.data_length_code > kcan::kMaxPayloadBytes) {
            status_module.on_ignored_frame();
            continue;
        }
        kcan::Frame frame{};
        frame.id = message.identifier;
        frame.length = message.data_length_code;
        for (std::uint8_t index = 0; index < frame.length; ++index) {
            frame.data[index] = message.data[index];
        }
        status_module.on_frame(frame);
    }
}

kcan::modules::BusCounters read_bus_counters() {
    kcan::modules::BusCounters counters;
    twai_status_info_t info{};
    if (twai_get_status_info(&info) != ESP_OK) {
        return counters;
    }

    switch (info.state) {
        case TWAI_STATE_BUS_OFF:
        case TWAI_STATE_RECOVERING:
            counters.state = kcan::modules::BusState::BusOff;
            break;
        case TWAI_STATE_RUNNING:
            counters.state =
                info.tx_error_counter >= kErrorPassiveThreshold ||
                        info.rx_error_counter >= kErrorPassiveThreshold
                    ? kcan::modules::BusState::ErrorPassive
                    : kcan::modules::BusState::Active;
            break;
        default:
            break;
    }
    counters.tx_errors = static_cast<std::uint16_t>(info.tx_error_counter);
    counters.rx_errors = static_cast<std::uint16_t>(info.rx_error_counter);
    counters.rx_missed = info.rx_missed_count + info.rx_overrun_count;

    // Keep the controller running: recover from bus-off, restart if stopped.
    if (info.state == TWAI_STATE_BUS_OFF) {
        twai_initiate_recovery();
    } else if (info.state == TWAI_STATE_STOPPED) {
        twai_start();
    }
    return counters;
}

void start_can() {
    if (CONFIG_KCAN_STATUS_CAN_TX_GPIO < 0 ||
        CONFIG_KCAN_STATUS_CAN_RX_GPIO < 0) {
        ESP_LOGE(kTag, "Set the CAN TX/RX GPIOs in menuconfig");
        abort();
    }

    twai_general_config_t general_config = TWAI_GENERAL_CONFIG_DEFAULT(
        static_cast<gpio_num_t>(CONFIG_KCAN_STATUS_CAN_TX_GPIO),
        static_cast<gpio_num_t>(CONFIG_KCAN_STATUS_CAN_RX_GPIO),
        TWAI_MODE_NORMAL);
    general_config.rx_queue_len = 64;
    general_config.tx_queue_len = 0;
    const twai_timing_config_t timing_config = TWAI_TIMING_CONFIG_1MBITS();
    const twai_filter_config_t filter_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    ESP_ERROR_CHECK(twai_driver_install(&general_config, &timing_config,
                                        &filter_config));
    ESP_ERROR_CHECK(twai_start());
}

}  // namespace

extern "C" void app_main() {
    static Ssd1306 oled;
    ESP_ERROR_CHECK(oled.init(CONFIG_KCAN_STATUS_I2C_SDA_GPIO,
                              CONFIG_KCAN_STATUS_I2C_SCL_GPIO,
                              CONFIG_KCAN_STATUS_OLED_ADDRESS,
#ifdef CONFIG_KCAN_STATUS_OLED_ROTATE_180
                              true));
#else
                              false));
#endif

    start_can();
    xTaskCreate(receive_task, "kcan_rx", 4096, nullptr, 5, nullptr);

    static std::uint8_t pixels[Ssd1306::kBufferSize];
    kcan::modules::MonoCanvas canvas(Ssd1306::kWidth, Ssd1306::kHeight, pixels);

    TickType_t last_wake = xTaskGetTickCount();
    for (;;) {
        kcan::modules::StatusSnapshot snapshot;
        {
            std::lock_guard<std::mutex> lock(status_mutex);
            status_module.tick(now_ms());
            status_module.set_bus_counters(read_bus_counters());
            snapshot = status_module.snapshot();
        }
        kcan::modules::render_status(snapshot, canvas);
        const esp_err_t result = oled.present(pixels);
        if (result != ESP_OK) {
            ESP_LOGW(kTag, "Display update failed: %s",
                     esp_err_to_name(result));
        }
        vTaskDelayUntil(&last_wake, kUiPeriod);
    }
}
