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
    /// Buffers bytes and queues complete varint-length-prefixed payloads in order.
    /// bytes must point to length readable bytes when length is nonzero.
    /// No size limit or malformed-prefix recovery is enforced.
    void append(const std::uint8_t* bytes, std::size_t length);
    /// Removes the next queued payload into message; leaves it unchanged if none exists.
    bool receive(std::vector<std::uint8_t>& message);
    /// Discards all queued messages and partial input.
    void reset();

private:
    /// Reclaims consumed input without discarding a partial frame.
    void compact_if_needed();

    std::deque<std::vector<std::uint8_t>> messages_;
    std::vector<std::uint8_t> received_bytes_;
    std::size_t read_offset_ = 0;
};

}  // namespace krpc
