/*
 * ESP-IDF application for the KCAN ESP32-S3 navball module.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "demo_feed.h"
#include "lcd_display.h"
#include "navball_module.h"

#if !CONFIG_KCAN_NAVBALL_DEMO_MODE
#include "twai_transport.h"
#include "freertos/queue.h"
#endif

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#if !CONFIG_KCAN_NAVBALL_DEMO_MODE
#include <atomic>
#endif

namespace {

constexpr char kTag[] = "kcan_navball";
#if !CONFIG_KCAN_NAVBALL_DEMO_MODE
constexpr std::size_t kFrameQueueLength = 64;
std::atomic<TickType_t> last_can_rx_ticks{0};
#endif
constexpr TickType_t kUiPeriod = pdMS_TO_TICKS(100);

#if !CONFIG_KCAN_NAVBALL_DEMO_MODE
QueueHandle_t frame_queue = nullptr;
kcan::esp32::TwaiTransport can;

/// Encode and submit a snapshot request, waiting up to 10 ms for a TX slot.
/// A successful submission does not guarantee delivery.
bool send_snapshot_request(kcan::SnapshotGroup group) {
    kcan::Frame frame{};
    if (!kcan::encode_snapshot_request({group}, frame)) {
        return false;
    }
    return can.transmit(frame, pdMS_TO_TICKS(10)) == ESP_OK;
}

/// Submit a navball snapshot request and log a failed encoding or submission.
void request_navball_snapshot() {
    if (!send_snapshot_request(kcan::SnapshotGroup::Navball)) {
        ESP_LOGW(kTag, "Failed to request navball snapshot");
    }
}

/// Filter identifiers used by the navball without validating frame payloads.
bool is_navball_frame(const kcan::Frame& frame) {
    kcan::Identifier identifier{};
    if (!kcan::decode_identifier(frame.id, identifier)) {
        return false;
    }
    return kcan::modules::NavballModule::uses_identifier(identifier);
}

/// Receive forever, mark bus activity, and queue valid navball frames.
/// Receive failures are retried; a full module queue logs and drops the frame.
/// Even invalid or unrelated dequeued frames mark CAN activity.
void can_receive_task(void*) {
    static bool first_frame_logged = false;
    while (true) {
        kcan::esp32::ReceivedFrame received{};
        const esp_err_t result = can.receive(received, portMAX_DELAY);
        if (result != ESP_OK) {
            ESP_LOGE(kTag, "TWAI receive failed: %s", esp_err_to_name(result));
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        last_can_rx_ticks.store(xTaskGetTickCount(),
                                std::memory_order_relaxed);
        if (!first_frame_logged) {
            first_frame_logged = true;
            ESP_LOGI(kTag,
                     "First CAN frame received: id=0x%08lX len=%u valid=%u data0=0x%02X",
                     static_cast<unsigned long>(received.frame.id),
                     static_cast<unsigned>(received.frame.length),
                     received.valid ? 1U : 0U,
                     received.frame.length > 0
                         ? static_cast<unsigned>(received.frame.data[0])
                         : 0U);
        }
        if (!received.valid || !is_navball_frame(received.frame)) {
            continue;
        }

        if (xQueueSend(frame_queue, &received.frame, 0) != pdTRUE) {
            ESP_LOGW(kTag, "Navball frame queue full; dropping CAN frame");
        }
    }
}
#endif

#if !CONFIG_KCAN_NAVBALL_DEMO_MODE
/// Return RTOS tick time in milliseconds, wrapping at 32 bits.
std::uint32_t now_ms() {
    return static_cast<std::uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS);
}
#endif

#if CONFIG_KCAN_NAVBALL_DEMO_MODE
/// Feed and render synthetic navball frames until encoding fails and aborts.
void run_demo(kcan::modules::NavballModule& navball) {
    ESP_LOGI(kTag, "Demo loop starting");
    std::uint32_t sample = 0;
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        if (!kcan::modules::feed_demo_frames(navball, sample++)) {
            ESP_LOGE(kTag, "Unable to encode demo frames");
            abort();
        }
        navball.render();
        vTaskDelayUntil(&last_wake, kUiPeriod);
    }
}
#else
/// Poll CAN status and request bus-off recovery, logging consecutive failures
/// once. Update the local CAN-activity flag and navball clock.
void update_link(kcan::modules::NavballModule& navball) {
    twai_node_status_t status{};
    esp_err_t result = can.status(status);
    if (result == ESP_OK) {
        result = can.recover(status.state);
    }
    can.report_errors(kTag);
    static bool recovery_failed = false;
    if (result != ESP_OK && !recovery_failed) {
        ESP_LOGE(kTag, "CAN recovery failed: %s", esp_err_to_name(result));
    }
    recovery_failed = result != ESP_OK;
    const TickType_t last_rx =
        last_can_rx_ticks.load(std::memory_order_relaxed);
    navball.set_can_link_stale(
        static_cast<TickType_t>(xTaskGetTickCount() - last_rx) >=
        pdMS_TO_TICKS(1500));
    navball.tick(now_ms());
}

/// Reset backoff when data is usable, or request missing data when due.
/// A failed submission still advances the backoff.
void request_snapshots_if_needed(kcan::modules::NavballModule& navball,
                                 kcan::RequestBackoff& backoff) {
    if (!navball.needs_snapshot() && !navball.needs_scene_status()) {
        backoff.reset();
    } else if (backoff.due(now_ms())) {
        request_navball_snapshot();
        backoff.on_request(now_ms());
    }
}

/// Wait up to one UI period for a frame, then process queued frames.
/// All frames drained in the batch share one timestamp; decode results are ignored.
void drain_frames(kcan::modules::NavballModule& navball) {
    static bool first_scene_logged = false;
    static bool first_attitude_logged = false;
    kcan::Frame frame{};
    if (xQueueReceive(frame_queue, &frame, kUiPeriod) != pdTRUE) {
        return;
    }
    navball.tick(now_ms());
    navball.on_frame(frame);
    kcan::Identifier identifier{};
    if (kcan::decode_identifier(frame.id, identifier)) {
        if (identifier.signal_id == kcan::kSceneStatusSignalId &&
            !first_scene_logged) {
            kcan::SceneStatus scene{};
            if (kcan::decode_scene_status(frame, scene)) {
                first_scene_logged = true;
                ESP_LOGI(kTag, "First scene received: %s",
                         kcan::scene_name(scene.scene));
            }
        }
        if (identifier.type == kcan::MessageType::Quaternion &&
            identifier.signal_id ==
                kcan::kNavballVesselAttitudeSignalId &&
            !first_attitude_logged) {
            first_attitude_logged = true;
            ESP_LOGI(kTag, "First vessel-attitude frame received");
        }
    }
    while (xQueueReceive(frame_queue, &frame, 0) == pdTRUE) {
        navball.on_frame(frame);
    }
}

/// Render and run the live link, snapshot, receive, and display loop indefinitely.
void run_live(kcan::modules::NavballModule& navball) {
    ESP_LOGI(kTag, "Live loop starting; first render");
    navball.render();
    ESP_LOGI(kTag, "Live loop first render complete");

    TickType_t last_wake = xTaskGetTickCount();
    kcan::RequestBackoff snapshot_backoff(2000, 30000);
    while (true) {
        update_link(navball);
        request_snapshots_if_needed(navball, snapshot_backoff);
        drain_frames(navball);
        navball.render();
        vTaskDelayUntil(&last_wake, kUiPeriod);
    }
}
#endif

/// Construct a navball borrowing the supplied display and run the selected mode.
void navball_task(void* task_argument) {
    auto* display = static_cast<LcdDisplay*>(task_argument);
    ESP_LOGI(kTag, "Navball task starting");
    kcan::modules::NavballModule navball(*display);
#if CONFIG_KCAN_NAVBALL_DEMO_MODE
    run_demo(navball);
#else
    run_live(navball);
#endif
}

#if !CONFIG_KCAN_NAVBALL_DEMO_MODE
/// Start TWAI on the configured pins, aborting on missing pins or startup error.
void start_can() {
    if (CONFIG_KCAN_NAVBALL_CAN_TX_GPIO < 0 ||
        CONFIG_KCAN_NAVBALL_CAN_RX_GPIO < 0) {
        ESP_LOGE(kTag, "Set the CAN TX/RX GPIOs in menuconfig");
        abort();
    }

    ESP_LOGI(kTag, "Starting CAN TX=%d RX=%d",
             CONFIG_KCAN_NAVBALL_CAN_TX_GPIO,
             CONFIG_KCAN_NAVBALL_CAN_RX_GPIO);
    const esp_err_t result = can.start(
        static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_CAN_TX_GPIO),
        static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_CAN_RX_GPIO));
    if (result != ESP_OK) {
        ESP_LOGE(kTag, "CAN startup failed: %s", esp_err_to_name(result));
    }
    ESP_ERROR_CHECK(result);
    ESP_LOGI(kTag, "CAN initialized");
}
#endif

}  // namespace

/// Initialize the display and selected mode, start tasks, and delete this task.
/// Allocation, initialization, or task-creation failure aborts.
extern "C" void app_main() {
    ESP_LOGI(kTag, "Starting KCAN navball firmware");
#if !CONFIG_KCAN_NAVBALL_DEMO_MODE
    frame_queue = xQueueCreate(kFrameQueueLength, sizeof(kcan::Frame));
    if (frame_queue == nullptr) {
        ESP_LOGE(kTag, "Unable to allocate CAN frame queue");
        abort();
    }
#endif

    static LcdDisplay display;
    const esp_err_t display_result = display.init();
    if (display_result != ESP_OK) {
        ESP_LOGE(kTag, "LCD initialization failed: %s",
                 esp_err_to_name(display_result));
        abort();
    }
    ESP_LOGI(kTag, "LCD initialized");
#if CONFIG_KCAN_NAVBALL_DEMO_MODE
    ESP_LOGW(kTag, "Display demo mode enabled; CAN hardware is not started");
#else
    last_can_rx_ticks.store(xTaskGetTickCount(),
                            std::memory_order_relaxed);
    start_can();

    if (xTaskCreate(can_receive_task, "kcan_can_rx", 4096, nullptr, 10,
                    nullptr) != pdPASS) {
        ESP_LOGE(kTag, "Unable to start CAN receive task");
        abort();
    }
#endif
    if (xTaskCreate(navball_task, "kcan_navball", 8192, &display, 5,
                    nullptr) != pdPASS) {
        ESP_LOGE(kTag, "Unable to start navball task");
        abort();
    }
    ESP_LOGI(kTag, "Navball task created");

    vTaskDelete(nullptr);
}
