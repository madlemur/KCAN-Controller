/*
 * KCAN Controller kRPC byte stream contract.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>
#include <vector>

namespace krpc {

class ByteStream {
public:
    /// Destroys the interface; concrete implementations own their cleanup policy.
    virtual ~ByteStream() = default;

    /// Sends one complete message; returns false if the implementation cannot send it.
    virtual bool send(const std::vector<std::uint8_t>& message) = 0;
    /// Removes the next available message into message; returns false if none is available.
    virtual bool receive(std::vector<std::uint8_t>& message) = 0;
    /// Reports whether the underlying stream is closed.
    virtual bool is_closed() const = 0;
};

}  // namespace krpc
