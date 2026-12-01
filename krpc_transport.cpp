/*
 * KCAN Controller kRPC framed transport implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/transport.h"

#include "krpc/wire.h"

#include <utility>

namespace krpc {

Transport::Transport(TcpBackend& backend, Lock& receive_lock)
    : backend_(backend), receive_lock_(receive_lock) {}

bool Transport::connect(const char* host, unsigned short port) {
    {
        LockGuard guard(receive_lock_);
        message_framer_.reset();
    }

    const bool connected = backend_.connect(
        host, port, receive_callback, this);
    return connected && !backend_.is_closed();
}

void Transport::close() {
    backend_.close();
}

bool Transport::send(const std::vector<std::uint8_t>& message) {
    std::vector<std::uint8_t> framed;
    append_varint(framed, message.size());
    framed.insert(framed.end(), message.begin(), message.end());

    if (!backend_.send(framed.data(), framed.size())) {
        return false;
    }
    tx_bytes_.fetch_add(static_cast<std::uint32_t>(framed.size()),
                        std::memory_order_relaxed);
    return true;
}

bool Transport::receive(std::vector<std::uint8_t>& message) {
    LockGuard guard(receive_lock_);
    return message_framer_.receive(message);
}

bool Transport::is_closed() const {
    return backend_.is_closed();
}

std::uint32_t Transport::take_rx_bytes() {
    return rx_bytes_.exchange(0, std::memory_order_acq_rel);
}

std::uint32_t Transport::take_tx_bytes() {
    return tx_bytes_.exchange(0, std::memory_order_acq_rel);
}

void Transport::receive_callback(void* context,
                                 const std::uint8_t* bytes,
                                 std::size_t length) {
    Transport* transport = static_cast<Transport*>(context);
    if (transport == nullptr) {
        return;
    }
    LockGuard guard(transport->receive_lock_);
    transport->message_framer_.append(bytes, length);
    transport->rx_bytes_.fetch_add(static_cast<std::uint32_t>(length),
                                   std::memory_order_relaxed);
}

}  // namespace krpc
