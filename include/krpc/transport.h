/*
 * KCAN Controller kRPC TCP transport.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/byte_stream.h"
#include "krpc/lock.h"
#include "krpc/message_framer.h"
#include "krpc/tcp_backend.h"

#include <cstddef>
#include <cstdint>
#include <atomic>
#include <vector>

namespace krpc {

class Transport : public ByteStream {
public:
    Transport(TcpBackend& backend, Lock& receive_lock);

    bool connect(const char* host, unsigned short port);
    void close();
    bool send(const std::vector<std::uint8_t>& message) override;
    bool receive(std::vector<std::uint8_t>& message) override;
    bool is_closed() const override;
    std::uint32_t take_rx_bytes();
    std::uint32_t take_tx_bytes();

private:
    static void receive_callback(void* context,
                                 const std::uint8_t* bytes,
                                 std::size_t length);

    TcpBackend& backend_;
    Lock& receive_lock_;
    MessageFramer message_framer_;
    std::atomic<std::uint32_t> rx_bytes_{0};
    std::atomic<std::uint32_t> tx_bytes_{0};
};

}  // namespace krpc
