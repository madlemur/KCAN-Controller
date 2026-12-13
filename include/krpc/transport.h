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
    /// Uses the supplied backend and receive lock, which must outlive this object.
    Transport(TcpBackend& backend, Lock& receive_lock);

    /// Discards buffered input and connects the backend, registering this as callback context.
    /// Byte counters are not reset, even when connecting fails.
    bool connect(const char* host, unsigned short port);
    /// Closes the backend; queued messages and counters remain until otherwise consumed or reset.
    void close();
    /// Sends a length-prefixed message and counts its framed bytes on success.
    /// A failed backend send may still have queued bytes.
    bool send(const std::vector<std::uint8_t>& message) override;
    /// Removes the next complete payload under the receive lock, if available.
    bool receive(std::vector<std::uint8_t>& message) override;
    /// Reports the backend's current closed state.
    bool is_closed() const override;
    /// Atomically returns and clears the received framed-byte counter.
    std::uint32_t take_rx_bytes();
    /// Atomically returns and clears the successfully sent framed-byte counter.
    std::uint32_t take_tx_bytes();

private:
    /// Buffers received bytes and updates the receive counter under the receive lock.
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
