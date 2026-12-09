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

class TwaiTransport {
public:
    esp_err_t start(gpio_num_t tx, gpio_num_t rx);
    esp_err_t receive(ReceivedFrame& frame, TickType_t wait);
    esp_err_t transmit(const Frame& frame, TickType_t wait);
    esp_err_t status(twai_node_status_t& status);
    esp_err_t recover(twai_error_state_t state);
    std::uint32_t missed_frames();
    void report_errors(const char* tag);

private:
    static constexpr std::size_t kTxSlots = 5;
    struct TxSlot {
        twai_frame_t frame{};
        std::uint8_t data[kMaxPayloadBytes]{};
    };

    static bool on_receive(twai_node_handle_t node,
                           const twai_rx_done_event_data_t*, void* context);
    static bool on_transmit(twai_node_handle_t,
                            const twai_tx_done_event_data_t* event,
                            void* context);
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
