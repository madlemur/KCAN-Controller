/*
 * KCAN Controller raw TCP backend contract.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace krpc {

class TcpBackend {
public:
    using DataCallback =
        void (*)(void* context, const std::uint8_t* bytes, std::size_t length);

    /// Destroys the interface; implementations determine whether cleanup is needed.
    virtual ~TcpBackend() = default;

    /// Connects to host and registers a callback for received bytes.
    /// The callback context must remain valid while callbacks can occur.
    /// Returns false if the connection cannot be established.
    virtual bool connect(const char* host, unsigned short port,
                         DataCallback on_data,
                         void* context) = 0;
    /// Closes the connection according to the backend's cleanup policy.
    virtual void close() = 0;
    /// Attempts to send length bytes; false does not guarantee no bytes were queued.
    virtual bool send(const std::uint8_t* bytes, std::size_t length) = 0;
    /// Reports whether the backend considers the connection closed.
    virtual bool is_closed() const = 0;
};

}  // namespace krpc
