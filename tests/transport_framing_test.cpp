/*
 * Host tests for kRPC TCP message framing.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/message_framer.h"
#include "krpc/wire.h"

#include <cassert>
#include <cstdint>
#include <vector>

namespace {

/// Encodes a payload with the same length prefix expected by the framer.
std::vector<std::uint8_t> frame(
    const std::vector<std::uint8_t>& message) {
    std::vector<std::uint8_t> framed;
    krpc::append_varint(framed, message.size());
    framed.insert(framed.end(), message.begin(), message.end());
    return framed;
}

/// Appends the half-open range [begin, end) from bytes to the framer.
void append_range(krpc::MessageFramer& framer,
                  const std::vector<std::uint8_t>& bytes,
                  std::size_t begin, std::size_t end) {
    framer.append(bytes.data() + begin, end - begin);
}

/// Checks that incomplete prefixes and payloads wait for the remaining bytes.
void test_partial_prefix_and_payload() {
    krpc::MessageFramer framer;
    const std::vector<std::uint8_t> message(300, 0xA5);
    const std::vector<std::uint8_t> framed = frame(message);
    std::vector<std::uint8_t> decoded;

    append_range(framer, framed, 0, 1);
    assert(!framer.receive(decoded));
    append_range(framer, framed, 1, 41);
    assert(!framer.receive(decoded));
    append_range(framer, framed, 41, framed.size());
    assert(framer.receive(decoded));
    assert(decoded == message);
    assert(!framer.receive(decoded));
}

/// Checks ordered delivery of several frames, including an empty payload.
void test_multiple_and_empty_messages() {
    krpc::MessageFramer framer;
    const std::vector<std::uint8_t> empty_message;
    const std::vector<std::uint8_t> first = {1, 2, 3};
    const std::vector<std::uint8_t> second = {4};
    std::vector<std::uint8_t> joined = frame(empty_message);
    const std::vector<std::uint8_t> first_frame = frame(first);
    const std::vector<std::uint8_t> second_frame = frame(second);
    joined.insert(joined.end(), first_frame.begin(), first_frame.end());
    joined.insert(joined.end(), second_frame.begin(), second_frame.end());

    framer.append(joined.data(), joined.size());

    std::vector<std::uint8_t> decoded;
    assert(framer.receive(decoded) && decoded.empty());
    assert(framer.receive(decoded) && decoded == first);
    assert(framer.receive(decoded) && decoded == second);
    assert(!framer.receive(decoded));
}

/// Checks that compaction retains a prefix split across input chunks.
void test_compaction_preserves_partial_prefix() {
    krpc::MessageFramer framer;
    const std::vector<std::uint8_t> large_message(1200, 0x5A);
    const std::vector<std::uint8_t> next_message(200, 0xC3);
    const std::vector<std::uint8_t> first_frame = frame(large_message);
    const std::vector<std::uint8_t> next_frame = frame(next_message);
    std::vector<std::uint8_t> first_and_partial_next = first_frame;
    first_and_partial_next.push_back(next_frame.front());

    framer.append(first_and_partial_next.data(),
                  first_and_partial_next.size());

    std::vector<std::uint8_t> decoded;
    assert(framer.receive(decoded) && decoded == large_message);
    assert(!framer.receive(decoded));

    append_range(framer, next_frame, 1, next_frame.size());
    assert(framer.receive(decoded) && decoded == next_message);
    assert(!framer.receive(decoded));
}

/// Checks that reset drops a partially buffered frame.
void test_reset_discards_partial_message() {
    krpc::MessageFramer framer;
    const std::vector<std::uint8_t> message = {7, 8};
    const std::vector<std::uint8_t> framed = frame(message);
    append_range(framer, framed, 0, framed.size() - 1);
    framer.reset();
    append_range(framer, framed, 0, framed.size());

    std::vector<std::uint8_t> decoded;
    assert(framer.receive(decoded) && decoded == message);
    assert(!framer.receive(decoded));
}

}  // namespace

/// Runs the host-side message framing checks.
int main() {
    test_partial_prefix_and_payload();
    test_multiple_and_empty_messages();
    test_compaction_preserves_partial_prefix();
    test_reset_discards_partial_message();
}
