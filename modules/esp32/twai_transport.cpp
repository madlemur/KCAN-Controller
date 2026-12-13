/*
 * ESP-IDF 6 TWAI node adapter.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "twai_transport.h"

#include "esp_log.h"

namespace kcan::esp32 {

esp_err_t TwaiTransport::start(gpio_num_t tx, gpio_num_t rx) {
    if (node_ || received_ || free_tx_) return ESP_ERR_INVALID_STATE;

    /// Release startup resources, unless node deletion fails.
    const auto fail = [this](esp_err_t error) {
        if (node_) {
            const esp_err_t result = twai_node_delete(node_);
            if (result != ESP_OK) {
                ESP_LOGE("kcan_twai", "TWAI startup failed (%d); node cleanup failed (%d)",
                         static_cast<int>(error), static_cast<int>(result));
                return result;
            }
            node_ = nullptr;
        }
        if (free_tx_) {
            vQueueDelete(free_tx_);
            free_tx_ = nullptr;
        }
        if (received_) {
            vQueueDelete(received_);
            received_ = nullptr;
        }
        return error;
    };

    received_ = xQueueCreate(64, sizeof(ReceivedFrame));
    if (!received_) return fail(ESP_ERR_NO_MEM);
    free_tx_ = xQueueCreate(kTxSlots, sizeof(twai_frame_t*));
    if (!free_tx_) return fail(ESP_ERR_NO_MEM);
    for (auto& slot : tx_) {
        slot.frame.buffer = slot.data;
        twai_frame_t* frame = &slot.frame;
        if (xQueueSend(free_tx_, &frame, 0) != pdTRUE) return fail(ESP_FAIL);
    }

    twai_onchip_node_config_t config{};
    config.io_cfg.tx = tx;
    config.io_cfg.rx = rx;
    config.io_cfg.quanta_clk_out = GPIO_NUM_NC;
    config.io_cfg.bus_off_indicator = GPIO_NUM_NC;
    config.bit_timing.bitrate = 1000000;
    config.fail_retry_cnt = -1;
    config.tx_queue_depth = kTxSlots - 1;
    esp_err_t result = twai_new_node_onchip(&config, &node_);
    if (result != ESP_OK) return fail(result);

    twai_event_callbacks_t callbacks{};
    callbacks.on_rx_done = on_receive;
    callbacks.on_tx_done = on_transmit;
    callbacks.on_state_change = on_state_change;
    result = twai_node_register_event_callbacks(node_, &callbacks, this);
    if (result != ESP_OK) return fail(result);
    result = twai_node_enable(node_);
    if (result != ESP_OK) {
        const esp_err_t disable_result = twai_node_disable(node_);
        if (disable_result != ESP_OK && disable_result != ESP_ERR_INVALID_STATE) {
            ESP_LOGE("kcan_twai", "TWAI startup failed (%d); node disable failed (%d)",
                     static_cast<int>(result), static_cast<int>(disable_result));
            return disable_result;
        }
        return fail(result);
    }
    return ESP_OK;
}

bool TwaiTransport::on_receive(twai_node_handle_t node,
                               const twai_rx_done_event_data_t*,
                               void* context) {
    auto& self = *static_cast<TwaiTransport*>(context);
    ReceivedFrame received{};
    twai_frame_t message{};
    message.buffer = received.frame.data;
    message.buffer_len = sizeof(received.frame.data);
    if (twai_node_receive_from_isr(node, &message) != ESP_OK) {
        portENTER_CRITICAL_ISR(&self.lock_);
        ++self.rx_errors_;
        portEXIT_CRITICAL_ISR(&self.lock_);
        return false;
    }
    received.valid = message.header.ide && !message.header.rtr &&
                     !message.header.fdf &&
                     message.header.id <= kExtendedIdMask &&
                     message.header.dlc <= kMaxPayloadBytes;
    if (received.valid) {
        received.frame.id = message.header.id;
        received.frame.length = static_cast<std::uint8_t>(message.header.dlc);
    }
    BaseType_t woken = pdFALSE;
    if (xQueueSendFromISR(self.received_, &received, &woken) != pdTRUE) {
        portENTER_CRITICAL_ISR(&self.lock_);
        ++self.missed_;
        portEXIT_CRITICAL_ISR(&self.lock_);
    }
    return woken == pdTRUE;
}

bool TwaiTransport::on_transmit(twai_node_handle_t,
                                const twai_tx_done_event_data_t* event,
                                void* context) {
    auto& self = *static_cast<TwaiTransport*>(context);
    if (!event->is_tx_success) {
        portENTER_CRITICAL_ISR(&self.lock_);
        ++self.tx_errors_;
        portEXIT_CRITICAL_ISR(&self.lock_);
    }
    twai_frame_t* frame = const_cast<twai_frame_t*>(event->done_tx_frame);
    BaseType_t woken = pdFALSE;
    if (xQueueSendFromISR(self.free_tx_, &frame, &woken) != pdTRUE) {
        portENTER_CRITICAL_ISR(&self.lock_);
        ++self.tx_errors_;
        portEXIT_CRITICAL_ISR(&self.lock_);
    }
    return woken == pdTRUE;
}

bool TwaiTransport::on_state_change(
    twai_node_handle_t, const twai_state_change_event_data_t* event,
    void* context) {
    if (event->new_sta != TWAI_ERROR_BUS_OFF) {
        auto& self = *static_cast<TwaiTransport*>(context);
        portENTER_CRITICAL_ISR(&self.lock_);
        self.recovering_ = false;
        portEXIT_CRITICAL_ISR(&self.lock_);
    }
    return false;
}

esp_err_t TwaiTransport::receive(ReceivedFrame& frame, TickType_t wait) {
    return xQueueReceive(received_, &frame, wait) == pdTRUE
               ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t TwaiTransport::transmit(const Frame& frame, TickType_t wait) {
    if (frame.id > kExtendedIdMask || frame.length > kMaxPayloadBytes) {
        return ESP_ERR_INVALID_ARG;
    }
    twai_frame_t* message = nullptr;
    if (xQueueReceive(free_tx_, &message, wait) != pdTRUE) return ESP_ERR_TIMEOUT;
    message->header = {};
    message->header.id = frame.id;
    message->header.ide = true;
    message->buffer_len = frame.length;
    for (std::uint8_t i = 0; i < frame.length; ++i) {
        message->buffer[i] = frame.data[i];
    }
    const esp_err_t result = twai_node_transmit(node_, message, 0);
    if (result != ESP_OK && xQueueSend(free_tx_, &message, 0) != pdTRUE) {
        ESP_LOGE("kcan_twai", "Unable to return failed transmit slot");
    }
    return result;
}

esp_err_t TwaiTransport::status(twai_node_status_t& status) {
    return twai_node_get_info(node_, &status, nullptr);
}

esp_err_t TwaiTransport::recover(twai_error_state_t state) {
    if (state != TWAI_ERROR_BUS_OFF) return ESP_OK;
    portENTER_CRITICAL(&lock_);
    const bool already_recovering = recovering_;
    recovering_ = true;
    portEXIT_CRITICAL(&lock_);
    if (already_recovering) return ESP_OK;
    const esp_err_t result = twai_node_recover(node_);
    if (result != ESP_OK) {
        portENTER_CRITICAL(&lock_);
        recovering_ = false;
        portEXIT_CRITICAL(&lock_);
    }
    return result;
}

std::uint32_t TwaiTransport::missed_frames() {
    portENTER_CRITICAL(&lock_);
    const std::uint32_t result = missed_ + rx_errors_;
    portEXIT_CRITICAL(&lock_);
    return result;
}

void TwaiTransport::report_errors(const char* tag) {
    portENTER_CRITICAL(&lock_);
    const std::uint32_t missed = missed_;
    const std::uint32_t rx_errors = rx_errors_;
    const std::uint32_t tx_errors = tx_errors_;
    portEXIT_CRITICAL(&lock_);
    if (missed != reported_missed_ || rx_errors != reported_rx_errors_ ||
        tx_errors != reported_tx_errors_) {
        ESP_LOGW(tag, "TWAI errors: queue drops %lu, receive %lu, transmit %lu",
                 static_cast<unsigned long>(missed),
                 static_cast<unsigned long>(rx_errors),
                 static_cast<unsigned long>(tx_errors));
        reported_missed_ = missed;
        reported_rx_errors_ = rx_errors;
        reported_tx_errors_ = tx_errors;
    }
}

}  // namespace kcan::esp32
