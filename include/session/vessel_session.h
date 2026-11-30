/*
 * KCAN Controller vessel and scene session state.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "control_bridge.h"
#include "resource_catalog.h"
#include "stream_router.h"

#include <cstdint>
#include <limits>
#include <vector>

namespace kcan {

class VesselSession {
public:
    void reset_vessel() {
        maneuver_node_id = 0;
        active_vessel_id = 0;
        flight_streams_added = false;
        sas_active = false;
        rcs_active = false;
        has_target = false;
        flight_stream_ids.clear();
        resource_catalog.reset();
        control_bridge.reset();

        streams.altitude_stream = 0;
        streams.speed_stream = 0;
        streams.vertical_speed_stream = 0;
        streams.sas_stream = 0;
        streams.rcs_stream = 0;
        streams.target_stream = 0;
        streams.stage_stream = 0;
        streams.nodes_stream = 0;
        streams.maneuver_delta_v_stream = 0;
        streams.resource_streams.clear();
    }

    StreamRouter streams;
    ResourceCatalog resource_catalog;
    ControlBridge control_bridge;
    std::vector<std::uint64_t> flight_stream_ids;
    std::uint64_t maneuver_node_id = 0;
    std::uint64_t active_vessel_id = 0;
    std::uint32_t last_scene =
        std::numeric_limits<std::uint32_t>::max();
    bool flight_streams_added = false;
    bool sas_active = false;
    bool rcs_active = false;
    bool has_target = false;
};

}  // namespace kcan
