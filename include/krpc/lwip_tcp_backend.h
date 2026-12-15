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
    /// Initializes a disconnected backend; callers must close an active connection.
    LwipTcpBackend();

    /// Aborts any existing connection and connects to a numeric IPv4 address.
    /// Waits up to approximately five seconds; DNS names are not resolved.
    bool connect(const char* host, unsigned short port,
                 DataCallback on_data,
                 void* context) override;
    /// Marks the connection closed, detaches callbacks, and aborts its lwIP PCB.
    void close() override;
    /// Copies bytes into lwIP and requests output; rejects lengths above 65535.
    /// Returns false on insufficient buffer space or lwIP error; output failure
    /// can occur after bytes have already been queued.
    bool send(const std::uint8_t* bytes, std::size_t length) override;
    /// Reports the atomic closed flag, including peer and asynchronous errors.
    bool is_closed() const override;

private:
    /// Records the asynchronous connection result.
    static err_t connected_callback(void* arg, struct tcp_pcb* pcb,
                                    err_t err);
    /// Delivers received pbuf segments, acknowledges their bytes, and frees the pbuf.
    /// A null packet or error marks the backend closed.
    static err_t receive_callback(void* arg, struct tcp_pcb* pcb,
                                  struct pbuf* packet, err_t err);
    /// Marks a peer-close state so the application can reconnect promptly.
    static err_t poll_callback(void* arg, struct tcp_pcb* pcb);
    /// Clears the PCB and marks the backend closed after an lwIP error.
    static void error_callback(void* arg, err_t err);

    struct tcp_pcb* pcb_;
    DataCallback on_data_;
    void* callback_context_;
    std::atomic<bool> connected_;
    std::atomic<bool> closed_;
};

}  // namespace krpc
