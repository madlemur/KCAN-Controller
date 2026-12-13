/*
 * KCAN Controller session stream RPC boundary.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>
#include <vector>

namespace kcan {

class StreamOperations {
public:
    /// Destroys the stream operations interface.
    virtual ~StreamOperations() = default;

    /// Creates a stream for the specified procedure and writes its ID on success.
    virtual bool add_stream(
        const char* service, const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments,
        std::uint64_t& stream_id) = 0;
    /// Requests removal of a stream; returns whether the operation succeeded.
    virtual bool remove_stream(std::uint64_t stream_id) = 0;
    /// Requests a stream update rate; returns whether the operation succeeded.
    virtual bool set_stream_rate(std::uint64_t stream_id, float rate) = 0;
};

}  // namespace kcan
