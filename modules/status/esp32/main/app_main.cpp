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
#include "twai_transport.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <cstdint>
#include <mutex>

namespace {

constexpr char kTag[] = "kcan_status";
constexpr TickType_t kUiPeriod = pdMS_TO_TICKS(250);
kcan::modules::StatusModule status_module;
std::mutex status_mutex;
kcan::esp32::TwaiTransport can;

/// Return the monotonic timer in milliseconds, wrapping at 32 bits.
std::uint32_t now_ms() {
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

/// Receive CAN frames forever and update the status module under its mutex.
/// Invalid frame formats count toward the rate; receive errors are logged and
/// retried after a short delay.
void receive_task(void*) {
    for (;;) {
        kcan::esp32::ReceivedFrame received{};
        const esp_err_t result = can.receive(received, portMAX_DELAY);
        if (result != ESP_OK) {
            ESP_LOGE(kTag, "CAN receive failed: %s", esp_err_to_name(result));
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        std::lock_guard<std::mutex> lock(status_mutex);
        status_module.tick(now_ms());
        if (!received.valid) {
            status_module.on_ignored_frame();
            continue;
        }
        status_module.on_frame(received.frame);
    }
}

/// Read local CAN counters and request bus-off recovery when needed.
/// On status failure, log and return default counters without recovery or
/// error reporting; recovery failures are logged but counters are still returned.
kcan::modules::BusCounters read_bus_counters() {
    kcan::modules::BusCounters counters;
    twai_node_status_t info{};
    const esp_err_t result = can.status(info);
    if (result != ESP_OK) {
        ESP_LOGW(kTag, "CAN status failed: %s", esp_err_to_name(result));
        return counters;
    }

    switch (info.state) {
        case TWAI_ERROR_BUS_OFF:
            counters.state = kcan::modules::BusState::BusOff;
            break;
        case TWAI_ERROR_PASSIVE:
            counters.state = kcan::modules::BusState::ErrorPassive;
            break;
        case TWAI_ERROR_ACTIVE:
        case TWAI_ERROR_WARNING:
            counters.state = kcan::modules::BusState::Active;
            break;
        default:
            break;
    }
    counters.tx_errors = info.tx_error_count;
    counters.rx_errors = info.rx_error_count;
    counters.rx_missed = can.missed_frames();

    const esp_err_t recovery_result = can.recover(info.state);
    if (recovery_result != ESP_OK) {
        ESP_LOGW(kTag, "CAN recovery failed: %s", esp_err_to_name(recovery_result));
    }
    can.report_errors(kTag);
    return counters;
}

/// Start TWAI on the configured pins, aborting on missing pins or startup error.
void start_can() {
    if (CONFIG_KCAN_STATUS_CAN_TX_GPIO < 0 ||
        CONFIG_KCAN_STATUS_CAN_RX_GPIO < 0) {
        ESP_LOGE(kTag, "Set the CAN TX/RX GPIOs in menuconfig");
        abort();
    }

    ESP_ERROR_CHECK(can.start(
        static_cast<gpio_num_t>(CONFIG_KCAN_STATUS_CAN_TX_GPIO),
        static_cast<gpio_num_t>(CONFIG_KCAN_STATUS_CAN_RX_GPIO)));
}

}  // namespace

/// Initialize the display and CAN, start reception, then redraw every 250 ms.
/// Display errors are logged and retried on later iterations; receive-task
/// creation failure aborts. Initialization errors abort.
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
    if (xTaskCreate(receive_task, "kcan_rx", 4096, nullptr, 5, nullptr) !=
        pdPASS) {
        ESP_LOGE(kTag, "Unable to start CAN receive task");
        abort();
    }

    static std::uint8_t pixels[Ssd1306::kBufferSize];
    kcan::modules::MonoCanvas canvas(Ssd1306::kWidth, Ssd1306::kHeight, pixels);

    TickType_t last_wake = xTaskGetTickCount();
    bool heartbeat_seen = false;
    kcan::Freshness heartbeat = kcan::Freshness::Alarm;
    for (;;) {
        kcan::modules::StatusSnapshot snapshot;
        {
            std::lock_guard<std::mutex> lock(status_mutex);
            status_module.tick(now_ms());
            status_module.set_bus_counters(read_bus_counters());
            snapshot = status_module.snapshot();
        }
        if (snapshot.heartbeat_seen != heartbeat_seen ||
            snapshot.heartbeat != heartbeat) {
            heartbeat_seen = snapshot.heartbeat_seen;
            heartbeat = snapshot.heartbeat;
            if (heartbeat_seen) {
                ESP_LOGI(kTag, "Controller heartbeat %s: age=%lu ms, bus=%s, TX=%u RX=%u misses=%lu",
                         heartbeat == kcan::Freshness::Fresh ? "OK" :
                             heartbeat == kcan::Freshness::Stale ? "STALE" : "LOST",
                         static_cast<unsigned long>(snapshot.heartbeat_age_ms),
                         kcan::modules::bus_state_name(snapshot.bus.state),
                         static_cast<unsigned>(snapshot.bus.tx_errors),
                         static_cast<unsigned>(snapshot.bus.rx_errors),
                         static_cast<unsigned long>(snapshot.bus.rx_missed));
            }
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
