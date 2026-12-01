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

    virtual ~TcpBackend() = default;

    virtual bool connect(const char* host, unsigned short port,
                         DataCallback on_data,
                         void* context) = 0;
    virtual void close() = 0;
    virtual bool send(const std::uint8_t* bytes, std::size_t length) = 0;
    virtual bool is_closed() const = 0;
};

}  // namespace krpc
