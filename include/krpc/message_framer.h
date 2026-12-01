/*
 * KCAN Controller kRPC length-prefixed message framer.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace krpc {

class MessageFramer {
public:
    void append(const std::uint8_t* bytes, std::size_t length);
    bool receive(std::vector<std::uint8_t>& message);
    void reset();

private:
    void compact_if_needed();

    std::deque<std::vector<std::uint8_t>> messages_;
    std::vector<std::uint8_t> received_bytes_;
    std::size_t read_offset_ = 0;
};

}  // namespace krpc
