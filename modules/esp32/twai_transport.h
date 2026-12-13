/*
 * ESP-IDF TWAI transport shared by the module hardware adapters.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

namespace kcan::esp32 {

struct ReceivedFrame {
    Frame frame{};
    bool valid = false;
};

/// Owns the queues and persistent TWAI node used by an ESP32 module.
/// There is no shutdown/destructor cleanup; keep this object alive while
/// the node and its callbacks are active.
class TwaiTransport {
public:
    /// Create queues and enable a 1 Mbit/s node on the given pins.
    /// Returns an error on repeat startup or initialization failure; failed
    /// cleanup can leave resources allocated and prevent another attempt.
    esp_err_t start(gpio_num_t tx, gpio_num_t rx);
    /// Dequeue a frame, waiting up to wait ticks, or return ESP_ERR_TIMEOUT.
    /// A successful dequeue can have valid=false for a non-extended, remote,
    /// CAN-FD, out-of-range ID, or oversized frame. Requires successful start.
    esp_err_t receive(ReceivedFrame& frame, TickType_t wait);
    /// Copy an extended classic-CAN frame into a transmit slot and submit it.
    /// wait applies to acquiring a slot, not to bus transmission; success
    /// only means submission, not delivery. Requires successful start.
    esp_err_t transmit(const Frame& frame, TickType_t wait);
    /// Read the node's current status, returning the driver result.
    /// Requires successful start.
    esp_err_t status(twai_node_status_t& status);
    /// Start bus-off recovery once, or do nothing for other states.
    /// Success does not mean recovery has completed. Driver failure permits
    /// a retry; requires successful start when state is bus-off.
    esp_err_t recover(twai_error_state_t state);
    /// Return the cumulative sum of receive queue drops and driver RX errors.
    /// Invalid frames and transmit errors are not included; counts can wrap.
    std::uint32_t missed_frames();
    /// Log cumulative RX drops, RX errors, and TX errors when they change.
    /// The reporting watermark is unsynchronized; use a single calling task.
    void report_errors(const char* tag);

private:
    static constexpr std::size_t kTxSlots = 5;
    struct TxSlot {
        twai_frame_t frame{};
        std::uint8_t data[kMaxPayloadBytes]{};
    };

    /// ISR: receive one frame and enqueue it, counting driver or queue errors.
    /// Invalid frame formats are queued with valid=false; returns whether a
    /// higher-priority task was woken.
    static bool on_receive(twai_node_handle_t node,
                           const twai_rx_done_event_data_t*, void* context);
    /// ISR: count failed transmission and return its slot to the free queue.
    /// A failed slot return is also counted; returns whether a task was woken.
    static bool on_transmit(twai_node_handle_t,
                            const twai_tx_done_event_data_t* event,
                            void* context);
    /// ISR: clear the recovery-in-progress flag on a non-bus-off state.
    /// Never requests a task switch.
    static bool on_state_change(twai_node_handle_t,
                                const twai_state_change_event_data_t* event,
                                void* context);

    twai_node_handle_t node_ = nullptr;
    QueueHandle_t received_ = nullptr;
    QueueHandle_t free_tx_ = nullptr;
    TxSlot tx_[kTxSlots]{};
    portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
    std::uint32_t missed_ = 0;
    std::uint32_t rx_errors_ = 0;
    std::uint32_t tx_errors_ = 0;
    std::uint32_t reported_missed_ = 0;
    std::uint32_t reported_rx_errors_ = 0;
    std::uint32_t reported_tx_errors_ = 0;
    bool recovering_ = false;
};

}  // namespace kcan::esp32
