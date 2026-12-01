/*
 * KCAN Controller kRPC length-prefixed message framer implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/message_framer.h"

#include "krpc/wire.h"

#include <utility>

namespace krpc {

namespace {
constexpr std::size_t kCompactionThreshold = 1024;
}

void MessageFramer::append(const std::uint8_t* bytes, std::size_t length) {
    if (length != 0) {
        received_bytes_.insert(received_bytes_.end(), bytes, bytes + length);
    }

    while (read_offset_ < received_bytes_.size()) {
        std::size_t position = read_offset_;
        std::uint64_t message_size = 0;
        if (!read_varint(received_bytes_.data(), received_bytes_.size(),
                         position, message_size) ||
            message_size > received_bytes_.size() - position) {
            break;
        }

        const std::size_t payload_size =
            static_cast<std::size_t>(message_size);
        messages_.emplace_back(
            received_bytes_.begin() + position,
            received_bytes_.begin() + position + payload_size);
        read_offset_ = position + payload_size;
    }

    compact_if_needed();
}

bool MessageFramer::receive(std::vector<std::uint8_t>& message) {
    if (messages_.empty()) {
        return false;
    }
    message = std::move(messages_.front());
    messages_.pop_front();
    return true;
}

void MessageFramer::reset() {
    messages_.clear();
    received_bytes_.clear();
    read_offset_ = 0;
}

void MessageFramer::compact_if_needed() {
    if (read_offset_ == 0) {
        return;
    }
    if (read_offset_ == received_bytes_.size()) {
        received_bytes_.clear();
        read_offset_ = 0;
        return;
    }
    if (read_offset_ >= kCompactionThreshold &&
        read_offset_ >= received_bytes_.size() / 2) {
        received_bytes_.erase(
            received_bytes_.begin(),
            received_bytes_.begin() + read_offset_);
        read_offset_ = 0;
    }
}

}  // namespace krpc
