/*
 * KCAN Controller lwIP TCP backend.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/tcp_backend.h"

#include "lwip/tcp.h"

#include <atomic>

namespace krpc {

class LwipTcpBackend final : public TcpBackend {
public:
    LwipTcpBackend();

    bool connect(const char* host, unsigned short port,
                 DataCallback on_data,
                 void* context) override;
    void close() override;
    bool send(const std::uint8_t* bytes, std::size_t length) override;
    bool is_closed() const override;

private:
    static err_t connected_callback(void* arg, struct tcp_pcb* pcb,
                                    err_t err);
    static err_t receive_callback(void* arg, struct tcp_pcb* pcb,
                                  struct pbuf* packet, err_t err);
    static void error_callback(void* arg, err_t err);

    struct tcp_pcb* pcb_;
    DataCallback on_data_;
    void* callback_context_;
    std::atomic<bool> connected_;
    std::atomic<bool> closed_;
};

}  // namespace krpc
