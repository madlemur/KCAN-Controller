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
    virtual ~StreamOperations() = default;

    virtual bool add_stream(
        const char* service, const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments,
        std::uint64_t& stream_id) = 0;
    virtual bool remove_stream(std::uint64_t stream_id) = 0;
    virtual bool set_stream_rate(std::uint64_t stream_id, float rate) = 0;
};

}  // namespace kcan
