/*
 * KCAN Controller vessel and scene session state.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "control_bridge.h"
#include "resource_catalog.h"
#include "stream_operations.h"
#include "stream_router.h"
#include "stream_registry.h"

#include <cstdint>
#include <limits>
#include <vector>

namespace kcan {

struct SceneTransition {
    bool changed;
    bool clear_vessel_streams;
};

class VesselSession {
public:
    SceneTransition update_scene(std::uint32_t scene) {
        const bool changed = scene != last_scene;
        if (changed) {
            last_scene = scene;
        }
        const bool should_clear_vessel_streams =
            scene != static_cast<std::uint32_t>(Scene::Flight) &&
            has_vessel_streams();
        return {changed, should_clear_vessel_streams};
    }

    bool is_flight_scene() const {
        return last_scene == static_cast<std::uint32_t>(Scene::Flight);
    }

    bool has_vessel_streams() const {
        return flight_streams_added || !resource_catalog.streams.empty();
    }

    bool should_process_flight_streams() const {
        return is_flight_scene() && flight_streams_added;
    }

    void set_navball_status(bool sas, bool rcs, bool target) {
        sas_active = sas;
        rcs_active = rcs;
        has_target = target;
    }

    bool update_active_vessel(std::uint64_t vessel_id) {
        if (!is_flight_scene() || vessel_id == 0 ||
            vessel_id == active_vessel_id) {
            return false;
        }
        active_vessel_id = vessel_id;
        return true;
    }

    bool set_maneuver_node(std::uint64_t node_id) {
        if (node_id == maneuver_node_id) {
            return false;
        }
        maneuver_node_id = node_id;
        return true;
    }

    bool set_resource_value(std::size_t resource_index,
                            bool is_capacity,
                            float value) {
        if (resource_index >= resource_catalog.readings.size()) {
            return false;
        }
        ResourceReading& reading =
            resource_catalog.readings[resource_index];
        if (is_capacity) {
            reading.capacity = value;
            reading.has_capacity = true;
        } else {
            reading.amount = value;
            reading.has_amount = true;
        }
        return reading.has_amount && reading.has_capacity;
    }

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

        streams.altitude_stream = kInvalidStreamId;
        streams.speed_stream = kInvalidStreamId;
        streams.vertical_speed_stream = kInvalidStreamId;
        streams.stage_stream = kInvalidStreamId;
        streams.nodes_stream = kInvalidStreamId;
        streams.maneuver_delta_v_stream = kInvalidStreamId;
        navball_streams.reset();
        resource_streams.reset();
    }

    bool remove_vessel_streams(StreamOperations& operations) {
        bool success = true;
        const auto remove = [&operations, &success](std::uint64_t stream_id) {
            if (stream_id != kInvalidStreamId &&
                !operations.remove_stream(stream_id)) {
                success = false;
            }
        };

        if (resource_streams.size() == 0) {
            for (const ResourceStream& stream : resource_catalog.streams) {
                remove(stream.stream_id);
            }
        } else {
            success = resource_streams.remove_all(operations) && success;
        }
        success = navball_streams.remove_all(operations) && success;
        remove(streams.maneuver_delta_v_stream);
        for (const std::uint64_t stream_id : flight_stream_ids) {
            remove(stream_id);
        }
        reset_vessel();
        return success;
    }

    StreamRouter streams;
    StreamRegistry navball_streams;
    StreamRegistry resource_streams;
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
