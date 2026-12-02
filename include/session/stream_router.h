/*
 * KCAN Controller kRPC stream ID routing.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>
#include <limits>
#include <vector>

namespace kcan {

constexpr std::uint64_t kInvalidStreamId =
    std::numeric_limits<std::uint64_t>::max();

enum class StreamKind : std::uint8_t {
    Unknown,
    Scene,
    ActiveVessel,
};

class StreamRouter {
public:
    void reset() {
        scene_stream = kInvalidStreamId;
        active_vessel_stream = kInvalidStreamId;
    }

    StreamKind route(std::uint64_t stream_id) const {
        if (stream_id == kInvalidStreamId) return StreamKind::Unknown;
        if (stream_id == scene_stream) return StreamKind::Scene;
        if (stream_id == active_vessel_stream) return StreamKind::ActiveVessel;
        return StreamKind::Unknown;
    }

    std::uint64_t scene_stream = kInvalidStreamId;
    std::uint64_t active_vessel_stream = kInvalidStreamId;
};

}  // namespace kcan
