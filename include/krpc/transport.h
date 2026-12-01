/*
 * KCAN Controller kRPC TCP transport.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/byte_stream.h"

#include "lwip/tcp.h"

#include "pico/critical_section.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <atomic>
#include <vector>

namespace krpc {

class Transport : public ByteStream {
public:
    Transport();

    struct tcp_pcb* connect(const char* host, unsigned short port);
    void close(struct tcp_pcb* pcb);
    bool send(struct tcp_pcb* pcb,
              const std::vector<std::uint8_t>& message);
    bool send(const std::vector<std::uint8_t>& message) override;
    bool receive(std::vector<std::uint8_t>& message) override;
    bool is_closed() const override;
    std::uint32_t take_rx_bytes();
    std::uint32_t take_tx_bytes();

private:
    static err_t connected_callback(void* arg, struct tcp_pcb* pcb,
                                    err_t err);
    static err_t receive_callback(void* arg, struct tcp_pcb* pcb,
                                  struct pbuf* packet, err_t err);
    static void error_callback(void* arg, err_t err);

    std::deque<std::vector<std::uint8_t>> framed_messages_;
    std::vector<std::uint8_t> received_bytes_;
    struct tcp_pcb* pcb_;
    std::atomic<bool> connected_;
    std::atomic<bool> closed_;
    std::atomic<std::uint32_t> rx_bytes_{0};
    std::atomic<std::uint32_t> tx_bytes_{0};
    critical_section_t receive_lock_;
};

}  // namespace krpc
