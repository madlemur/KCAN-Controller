/*
 * Host tests for ESP-IDF 6 TWAI transport.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "twai_transport.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <deque>
#include <memory>
#include <vector>

struct FakeQueue {
    std::size_t capacity;
    std::size_t item_size;
    std::deque<std::vector<std::uint8_t>> items;
};

namespace {
enum class Failure {
    None, FirstQueue, SecondQueue, QueueSend, NodeCreate, Callbacks,
    EnableStopped, EnableStarted
};
Failure failure = Failure::None;
std::vector<std::unique_ptr<FakeQueue>> queues;
int queue_creates = 0;
int queue_sends = 0;
int node_deletes = 0;
bool node_created = false;
bool node_enabled = false;
bool fail_delete = false;
bool fail_disable = false;
}

/// Allocate a fake bounded queue or inject a configured allocation failure.
QueueHandle_t xQueueCreate(std::size_t count, std::size_t size) {
    ++queue_creates;
    if ((failure == Failure::FirstQueue && queue_creates == 1) ||
        (failure == Failure::SecondQueue && queue_creates == 2)) return nullptr;
    queues.push_back(std::make_unique<FakeQueue>(FakeQueue{count, size, {}}));
    return queues.back().get();
}
/// Remove an owned fake queue, asserting that it exists.
void vQueueDelete(QueueHandle_t queue) {
    const auto it = std::find_if(queues.begin(), queues.end(),
                                 [queue](const auto& owned) { return owned.get() == queue; });
    assert(it != queues.end());
    queues.erase(it);
}
/// Copy an item into the fake queue, ignoring the wait and honoring failures.
BaseType_t xQueueSend(QueueHandle_t queue, const void* item, TickType_t) {
    ++queue_sends;
    if (failure == Failure::QueueSend && queue_sends == 3) return pdFALSE;
    if (queue->items.size() == queue->capacity) return pdFALSE;
    const auto* bytes = static_cast<const std::uint8_t*>(item);
    queue->items.emplace_back(bytes, bytes + queue->item_size);
    return pdTRUE;
}
/// Enqueue immediately without simulating task wakeups.
BaseType_t xQueueSendFromISR(QueueHandle_t queue, const void* item, BaseType_t*) {
    return xQueueSend(queue, item, 0);
}
/// Copy and remove the front item, or fail immediately when empty.
BaseType_t xQueueReceive(QueueHandle_t queue, void* item, TickType_t) {
    if (queue->items.empty()) return pdFALSE;
    std::memcpy(item, queue->items.front().data(), queue->item_size);
    queue->items.pop_front();
    return pdTRUE;
}

namespace {
twai_onchip_node_config_t config{};
twai_event_callbacks_t callbacks{};
void* callback_context = nullptr;
twai_frame_t incoming{};
std::uint8_t incoming_data[8]{};
std::vector<const twai_frame_t*> pending;
esp_err_t tx_result = ESP_OK;
esp_err_t rx_result = ESP_OK;
esp_err_t recover_result = ESP_OK;
int recovery_calls = 0;
}
/// Save the fake node configuration unless node creation is set to fail.
esp_err_t twai_new_node_onchip(const twai_onchip_node_config_t* c, twai_node_handle_t* node) {
    if (failure == Failure::NodeCreate) return ESP_FAIL;
    config = *c;
    *node = &config;
    node_created = true;
    return ESP_OK;
}
/// Save callbacks and context unless registration is set to fail.
esp_err_t twai_node_register_event_callbacks(twai_node_handle_t, const twai_event_callbacks_t* c, void* ctx) {
    if (failure == Failure::Callbacks) return ESP_FAIL;
    callbacks = *c;
    callback_context = ctx;
    return ESP_OK;
}
/// Simulate enable failure before or after marking the fake node enabled.
esp_err_t twai_node_enable(twai_node_handle_t) {
    if (failure == Failure::EnableStopped) return ESP_FAIL;
    node_enabled = true;
    return failure == Failure::EnableStarted ? ESP_FAIL : ESP_OK;
}
/// Disable the fake node or return an injected or invalid-state error.
esp_err_t twai_node_disable(twai_node_handle_t) {
    if (fail_disable) return ESP_ERR_NO_MEM;
    if (!node_enabled) return ESP_ERR_INVALID_STATE;
    node_enabled = false;
    return ESP_OK;
}
/// Delete a stopped fake node, counting attempts and supporting failure.
esp_err_t twai_node_delete(twai_node_handle_t) {
    ++node_deletes;
    if (fail_delete) return ESP_ERR_NO_MEM;
    assert(node_created && !node_enabled);
    node_created = false;
    return ESP_OK;
}
/// Copy the configured incoming header and eight bytes, or inject an error.
esp_err_t twai_node_receive_from_isr(twai_node_handle_t, twai_frame_t* frame) {
    if (rx_result != ESP_OK) return rx_result;
    frame->header = incoming.header;
    std::memcpy(frame->buffer, incoming_data, sizeof(incoming_data));
    return ESP_OK;
}
/// Retain the submitted frame pointer unless transmission is set to fail.
esp_err_t twai_node_transmit(twai_node_handle_t, const twai_frame_t* frame, int) {
    if (tx_result != ESP_OK) return tx_result;
    pending.push_back(frame);
    return ESP_OK;
}
/// Report a fixed active state rather than simulating driver status.
esp_err_t twai_node_get_info(twai_node_handle_t, twai_node_status_t* status, void*) {
    status->state = TWAI_ERROR_ACTIVE;
    return ESP_OK;
}
/// Count recovery requests and return the configured result.
esp_err_t twai_node_recover(twai_node_handle_t) {
    ++recovery_calls;
    return recover_result;
}

/// Exercise startup failures, cleanup failures, and retry eligibility.
void test_start_failures() {
    for (const auto stage : {Failure::FirstQueue, Failure::SecondQueue,
                             Failure::QueueSend, Failure::NodeCreate,
                             Failure::Callbacks, Failure::EnableStopped,
                             Failure::EnableStarted}) {
        failure = stage;
        queue_creates = queue_sends = node_deletes = 0;
        node_created = node_enabled = false;
        {
            kcan::esp32::TwaiTransport transport;
            const esp_err_t expected = stage == Failure::FirstQueue || stage == Failure::SecondQueue
                                           ? ESP_ERR_NO_MEM : ESP_FAIL;
            assert(transport.start(1, 2) == expected);
            assert(queues.empty() && !node_created);
            assert(node_deletes == (stage == Failure::Callbacks ||
                                    stage == Failure::EnableStopped ||
                                    stage == Failure::EnableStarted ? 1 : 0));
            failure = Failure::None;
            assert(transport.start(1, 2) == ESP_OK);
            assert(transport.start(1, 2) == ESP_ERR_INVALID_STATE);
        }
        queues.clear();
    }

    for (const bool delete_fails : {false, true}) {
        failure = delete_fails ? Failure::Callbacks : Failure::EnableStarted;
        fail_delete = delete_fails;
        fail_disable = !delete_fails;
        node_created = node_enabled = false;
        {
            kcan::esp32::TwaiTransport transport;
            assert(transport.start(1, 2) == ESP_ERR_NO_MEM);
            assert(queues.size() == 2 && node_created);
            assert(transport.start(1, 2) == ESP_ERR_INVALID_STATE);
            fail_delete = fail_disable = false;
            if (node_enabled) assert(twai_node_disable(&config) == ESP_OK);
            assert(twai_node_delete(&config) == ESP_OK);
        }
        queues.clear();
    }
    failure = Failure::None;
}

/// Exercise startup, transmit slots, receive validation, drops, and recovery.
int main() {
    test_start_failures();
    kcan::esp32::TwaiTransport transport;
    assert(transport.start(1, 2) == ESP_OK);
    assert(config.io_cfg.tx == 1 && config.io_cfg.rx == 2);
    assert(config.io_cfg.quanta_clk_out == GPIO_NUM_NC);
    assert(config.bit_timing.bitrate == 1000000 && config.fail_retry_cnt == -1);
    assert(config.tx_queue_depth == 4);

    kcan::Frame frame{};
    assert(kcan::encode_snapshot_request({kcan::SnapshotGroup::Navball}, frame));
    assert(transport.transmit(frame, 0) == ESP_OK);
    const auto first_id = frame.id;
    assert(kcan::encode_snapshot_request({kcan::SnapshotGroup::Navball}, frame));
    assert(transport.transmit(frame, 0) == ESP_OK);
    assert(pending[0] != pending[1] && pending[0]->header.id == first_id);
    assert(pending[0]->header.ide && pending[1]->header.id == frame.id);
    for (int i = 0; i < 3; ++i) assert(transport.transmit(frame, 0) == ESP_OK);
    assert(transport.transmit(frame, 0) == ESP_ERR_TIMEOUT);
    twai_tx_done_event_data_t done{true, pending[0]};
    callbacks.on_tx_done(&config, &done, callback_context);
    tx_result = ESP_FAIL;
    assert(transport.transmit(frame, 0) == ESP_FAIL);
    tx_result = ESP_OK;
    frame.length = 2;
    frame.data[0] = 9;
    frame.data[1] = 10;
    assert(transport.transmit(frame, 0) == ESP_OK);
    frame.data[0] = 0;
    assert(pending.back()->buffer_len == 2 &&
           pending.back()->buffer[0] == 9 && pending.back()->buffer[1] == 10);
    frame.length = 9;
    assert(transport.transmit(frame, 0) == ESP_ERR_INVALID_ARG);

    incoming.header = {123, 2, true, false, false};
    incoming_data[0] = 4;
    incoming_data[1] = 5;
    callbacks.on_rx_done(&config, nullptr, callback_context);
    kcan::esp32::ReceivedFrame received{};
    assert(transport.receive(received, 0) == ESP_OK && received.valid);
    assert(received.frame.id == 123 && received.frame.length == 2 &&
           received.frame.data[0] == 4 && received.frame.data[1] == 5);
    incoming.header.ide = false;
    callbacks.on_rx_done(&config, nullptr, callback_context);
    assert(transport.receive(received, 0) == ESP_OK && !received.valid);
    incoming.header.ide = true;
    incoming.header.rtr = true;
    callbacks.on_rx_done(&config, nullptr, callback_context);
    assert(transport.receive(received, 0) == ESP_OK && !received.valid);
    incoming.header.rtr = false;
    incoming.header.fdf = true;
    callbacks.on_rx_done(&config, nullptr, callback_context);
    assert(transport.receive(received, 0) == ESP_OK && !received.valid);
    incoming.header.fdf = false;
    incoming.header.dlc = 9;
    callbacks.on_rx_done(&config, nullptr, callback_context);
    assert(transport.receive(received, 0) == ESP_OK && !received.valid);
    incoming.header.dlc = 2;
    for (int i = 0; i < 65; ++i) callbacks.on_rx_done(&config, nullptr, callback_context);
    assert(transport.missed_frames() == 1);
    rx_result = ESP_FAIL;
    callbacks.on_rx_done(&config, nullptr, callback_context);
    assert(transport.missed_frames() == 2);

    assert(transport.recover(TWAI_ERROR_BUS_OFF) == ESP_OK);
    assert(transport.recover(TWAI_ERROR_BUS_OFF) == ESP_OK && recovery_calls == 1);
    const twai_state_change_event_data_t active{TWAI_ERROR_BUS_OFF, TWAI_ERROR_ACTIVE};
    callbacks.on_state_change(&config, &active, callback_context);
    recover_result = ESP_FAIL;
    assert(transport.recover(TWAI_ERROR_BUS_OFF) == ESP_FAIL);
    recover_result = ESP_OK;
    assert(transport.recover(TWAI_ERROR_BUS_OFF) == ESP_OK && recovery_calls == 3);
}
