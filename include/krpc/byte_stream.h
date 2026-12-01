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
    virtual ~ByteStream() = default;

    virtual bool send(const std::vector<std::uint8_t>& message) = 0;
    virtual bool receive(std::vector<std::uint8_t>& message) = 0;
    virtual bool is_closed() const = 0;
};

}  // namespace krpc
