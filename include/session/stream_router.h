/*
 * KCAN Controller kRPC stream ID routing.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>
#include <vector>

namespace kcan {

enum class StreamKind : std::uint8_t {
    Unknown,
    Scene,
    ActiveVessel,
    SAS,
    RCS,
    Target,
    VerticalSpeed,
    Stage,
    Nodes,
    ManeuverDeltaV,
    Altitude,
    Speed,
};

class StreamRouter {
public:
    void reset() {
        scene_stream = 0;
        active_vessel_stream = 0;
        altitude_stream = 0;
        speed_stream = 0;
        vertical_speed_stream = 0;
        sas_stream = 0;
        rcs_stream = 0;
        target_stream = 0;
        stage_stream = 0;
        nodes_stream = 0;
        maneuver_delta_v_stream = 0;
        resource_streams.clear();
    }

    StreamKind route(std::uint64_t stream_id) const {
        if (stream_id == 0) return StreamKind::Unknown;
        if (stream_id == scene_stream) return StreamKind::Scene;
        if (stream_id == active_vessel_stream) return StreamKind::ActiveVessel;
        if (stream_id == sas_stream) return StreamKind::SAS;
        if (stream_id == rcs_stream) return StreamKind::RCS;
        if (stream_id == target_stream) return StreamKind::Target;
        if (stream_id == vertical_speed_stream) return StreamKind::VerticalSpeed;
        if (stream_id == stage_stream) return StreamKind::Stage;
        if (stream_id == nodes_stream) return StreamKind::Nodes;
        if (stream_id == maneuver_delta_v_stream) return StreamKind::ManeuverDeltaV;
        if (stream_id == altitude_stream) return StreamKind::Altitude;
        if (stream_id == speed_stream) return StreamKind::Speed;
        for (std::uint64_t resource_stream : resource_streams) {
            if (stream_id == resource_stream) return StreamKind::Unknown;
        }
        return StreamKind::Unknown;
    }

    bool is_resource(std::uint64_t stream_id) const {
        for (std::uint64_t resource_stream : resource_streams) {
            if (stream_id == resource_stream) return true;
        }
        return false;
    }

    std::uint64_t scene_stream = 0;
    std::uint64_t active_vessel_stream = 0;
    std::uint64_t altitude_stream = 0;
    std::uint64_t speed_stream = 0;
    std::uint64_t vertical_speed_stream = 0;
    std::uint64_t sas_stream = 0;
    std::uint64_t rcs_stream = 0;
    std::uint64_t target_stream = 0;
    std::uint64_t stage_stream = 0;
    std::uint64_t nodes_stream = 0;
    std::uint64_t maneuver_delta_v_stream = 0;
    std::vector<std::uint64_t> resource_streams;
};

}  // namespace kcan
