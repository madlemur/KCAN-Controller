/*
 * ESP-IDF application for the KCAN ESP32-S3 navball module.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "lcd_display.h"
#include "navball_module.h"

#if !CONFIG_KCAN_NAVBALL_DEMO_MODE
#include "driver/twai.h"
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

bool send_snapshot_request(kcan::SnapshotGroup group) {
    kcan::Frame frame{};
    if (!kcan::encode_snapshot_request({group}, frame)) {
        return false;
    }
    twai_message_t message{};
    message.identifier = frame.id;
    message.extd = 1;
    message.rtr = 0;
    message.data_length_code = frame.length;
    for (std::uint8_t index = 0; index < frame.length; ++index) {
        message.data[index] = frame.data[index];
    }
    return twai_transmit(&message, pdMS_TO_TICKS(10)) == ESP_OK;
}

void request_navball_snapshots() {
    if (!send_snapshot_request(kcan::SnapshotGroup::Scene)) {
        ESP_LOGW(kTag, "Failed to request scene snapshot");
    }
    if (!send_snapshot_request(kcan::SnapshotGroup::Navball)) {
        ESP_LOGW(kTag, "Failed to request navball snapshot");
    }
}

bool is_navball_frame(const twai_message_t& message) {
    if (!message.extd || message.rtr ||
        message.data_length_code > kcan::kMaxPayloadBytes) {
        return false;
    }

    kcan::Identifier identifier{};
    if (!kcan::decode_identifier(message.identifier, identifier)) {
        return false;
    }
    return kcan::modules::NavballModule::uses_identifier(identifier);
}

void can_receive_task(void*) {
    while (true) {
        twai_message_t message{};
        const esp_err_t result = twai_receive(&message, portMAX_DELAY);
        if (result != ESP_OK) {
            ESP_LOGE(kTag, "TWAI receive failed: %s", esp_err_to_name(result));
            continue;
        }
        last_can_rx_ticks.store(xTaskGetTickCount(),
                                std::memory_order_relaxed);
        if (!is_navball_frame(message)) {
            continue;
        }

        kcan::Frame frame{};
        frame.id = message.identifier & kcan::kExtendedIdMask;
        frame.length = message.data_length_code;
        for (std::uint8_t index = 0; index < frame.length; ++index) {
            frame.data[index] = message.data[index];
        }
        if (xQueueSend(frame_queue, &frame, 0) != pdTRUE) {
            ESP_LOGW(kTag, "Navball frame queue full; dropping CAN frame");
        }
    }
}
#endif

#if CONFIG_KCAN_NAVBALL_DEMO_MODE
void feed_demo_frames(kcan::modules::NavballModule& navball,
                      std::uint32_t sample) {
    kcan::Frame frame{};
    if (sample == 0) {
        const kcan::SceneChange scene = {kcan::Scene::Flight};
        if (!kcan::encode_scene_change(scene, frame)) {
            ESP_LOGE(kTag, "Unable to encode demo scene");
            abort();
        }
        navball.on_frame(frame);
    }

    const kcan::NavballStatus status = {
        true, (sample / 20) % 2 == 0, true,
    };
    if (!kcan::encode_navball_status(status, frame)) {
        ESP_LOGE(kTag, "Unable to encode demo navball status");
        abort();
    }
    navball.on_frame(frame);

    const float angle = static_cast<float>(sample) * 0.06f;
    const float x = std::cos(angle);
    const float y = std::sin(angle);
    const std::uint16_t signal_ids[] = {
        kcan::kNavballProgradeSignalId,
        kcan::kNavballRetrogradeSignalId,
        kcan::kNavballTargetSignalId,
        kcan::kNavballAntiTargetSignalId,
        kcan::kNavballManeuverSignalId,
    };
    const kcan::NormalizedVector3 vectors[] = {
        {x, y, 0.55f},
        {-x, -y, -0.55f},
        {0.65f * x, 0.65f * y, 0.4f},
        {-0.65f * x, -0.65f * y, -0.4f},
        {0.35f * std::sin(angle * 0.6f),
         0.8f * std::cos(angle * 0.6f), -0.25f},
    };
    for (std::size_t index = 0; index < 5; ++index) {
        if (!kcan::encode_vector3(signal_ids[index], vectors[index], frame)) {
            ESP_LOGE(kTag, "Unable to encode demo navball marker");
            abort();
        }
        navball.on_frame(frame);
    }
}
#endif

void navball_task(void* task_argument) {
    auto* display = static_cast<LcdDisplay*>(task_argument);
    kcan::modules::NavballModule navball(*display);
#if CONFIG_KCAN_NAVBALL_DEMO_MODE
    std::uint32_t sample = 0;
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        feed_demo_frames(navball, sample++);
        navball.render();
        vTaskDelayUntil(&last_wake, kUiPeriod);
    }
#else
    navball.render();

    TickType_t last_wake = xTaskGetTickCount();
    TickType_t last_snapshot_request = xTaskGetTickCount();
    std::uint8_t snapshot_retry_count = 0;
    bool snapshot_requested = false;
    while (true) {
        const TickType_t now = xTaskGetTickCount();
        const TickType_t last_rx =
            last_can_rx_ticks.load(std::memory_order_relaxed);
        navball.set_can_link_stale(
            static_cast<TickType_t>(now - last_rx) >= pdMS_TO_TICKS(500));

        if (!snapshot_requested) {
            request_navball_snapshots();
            snapshot_requested = true;
            last_snapshot_request = now;
        } else if (snapshot_retry_count < 5 &&
                   (!navball.scene_received() ||
                    !navball.navball_status_received()) &&
                   static_cast<TickType_t>(now - last_snapshot_request) >=
                       pdMS_TO_TICKS(2000)) {
            request_navball_snapshots();
            last_snapshot_request = now;
            ++snapshot_retry_count;
        }

        kcan::Frame frame{};
        if (xQueueReceive(frame_queue, &frame, kUiPeriod) == pdTRUE) {
            navball.on_frame(frame);
            while (xQueueReceive(frame_queue, &frame, 0) == pdTRUE) {
                navball.on_frame(frame);
            }
            navball.render();
        } else {
            navball.render();
        }
        vTaskDelayUntil(&last_wake, kUiPeriod);
    }
#endif
}

#if !CONFIG_KCAN_NAVBALL_DEMO_MODE
void start_can() {
    if (CONFIG_KCAN_NAVBALL_CAN_TX_GPIO < 0 ||
        CONFIG_KCAN_NAVBALL_CAN_RX_GPIO < 0) {
        ESP_LOGE(kTag, "Set the CAN TX/RX GPIOs in menuconfig");
        abort();
    }

    twai_general_config_t general_config = TWAI_GENERAL_CONFIG_DEFAULT(
        static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_CAN_TX_GPIO),
        static_cast<gpio_num_t>(CONFIG_KCAN_NAVBALL_CAN_RX_GPIO),
        TWAI_MODE_NORMAL);
    general_config.rx_queue_len = 64;
    general_config.tx_queue_len = 0;
    const twai_timing_config_t timing_config = TWAI_TIMING_CONFIG_1MBITS();
    const twai_filter_config_t filter_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    ESP_ERROR_CHECK(twai_driver_install(&general_config, &timing_config,
                                        &filter_config));
    ESP_ERROR_CHECK(twai_start());
}
#endif

}  // namespace

extern "C" void app_main() {
#if !CONFIG_KCAN_NAVBALL_DEMO_MODE
    frame_queue = xQueueCreate(kFrameQueueLength, sizeof(kcan::Frame));
    if (frame_queue == nullptr) {
        ESP_LOGE(kTag, "Unable to allocate CAN frame queue");
        abort();
    }
#endif

    static LcdDisplay display;
    ESP_ERROR_CHECK(display.init());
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

    vTaskDelete(nullptr);
}
