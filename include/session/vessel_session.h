/*
 * KCAN Controller vessel and scene session state.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "control_bridge.h"
#include "resource_catalog.h"
#include "stream_operations.h"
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
    /// Updates the scene and reports whether it changed and vessel streams need clearing.
    /// Does not remove streams itself.
    SceneTransition update_scene(std::uint32_t scene) {
        const bool changed = scene != last_scene;
        const bool entering_flight =
            changed && scene == static_cast<std::uint32_t>(Scene::Flight);
        if (changed && !entering_flight) {
            observed_active_vessel_id = 0;
            active_vessel_refresh_pending = false;
        }
        if (entering_flight) {
            if (last_scene != std::numeric_limits<std::uint32_t>::max()) {
                observed_active_vessel_id = 0;
                active_vessel_refresh_pending = true;
            }
        }
        if (changed) {
            last_scene = scene;
        }
        const bool should_clear_vessel_streams =
            scene != static_cast<std::uint32_t>(Scene::Flight) &&
            has_vessel_streams();
        return {changed, should_clear_vessel_streams};
    }

    /// Reports whether the last recorded scene is Flight.
    bool is_flight_scene() const {
        return last_scene == static_cast<std::uint32_t>(Scene::Flight);
    }

    /// Reports whether any vessel-specific stream state is present.
    bool has_vessel_streams() const {
        return flight_streams_added ||
               flight_streams.size() > 0 ||
               navball_streams.size() > 0 ||
               readout_streams.size() > 0 ||
               resource_streams.size() > 0 ||
               !resource_catalog.streams.empty();
    }

    /// Reports whether the scene is Flight and flight streams are marked configured.
    bool should_process_flight_streams() const {
        return is_flight_scene() && flight_streams_added;
    }

    /// Replaces the cached SAS, RCS, and aggregate target status flags.
    void set_navball_status(bool sas, bool rcs, bool target) {
        sas_active = sas;
        rcs_active = rcs;
        has_target = target;
    }

    /// Sets a new nonzero vessel ID in Flight and reports whether it changed.
    bool update_active_vessel(std::uint64_t vessel_id) {
        if (!is_flight_scene() || vessel_id == 0 ||
            vessel_id == active_vessel_id) {
            return false;
        }
        active_vessel_id = vessel_id;
        return true;
    }

    /// Records the last reported vessel independently of flight setup.
    bool set_observed_active_vessel(std::uint64_t vessel_id) {
        if (observed_active_vessel_id == vessel_id) return false;
        observed_active_vessel_id = vessel_id;
        return true;
    }

    /// Reports whether the observed vessel still needs flight setup.
    bool needs_vessel_configuration() const {
        return is_flight_scene() && observed_active_vessel_id != 0 &&
               (!flight_streams_added ||
                active_vessel_id != observed_active_vessel_id);
    }

    /// Drops an invalid vessel ID; the next direct Flight query must replace it.
    void invalidate_active_vessel() {
        observed_active_vessel_id = 0;
        active_vessel_id = 0;
        flight_streams_added = false;
        active_vessel_refresh_pending = true;
    }

    /// Sets the maneuver-node ID, including zero, and reports whether it changed.
    bool set_maneuver_node(std::uint64_t node_id) {
        if (node_id == maneuver_node_id) {
            return false;
        }
        maneuver_node_id = node_id;
        return true;
    }

    /// Stores a resource amount or capacity and reports whether both are available.
    /// Returns false for an invalid index or an incomplete reading.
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

    /// Clears vessel-specific cached state and local stream bindings.
    /// Does not remove server streams or reset the scene and session streams.
    void reset_vessel() {
        maneuver_node_id = 0;
        maneuver_nodes_unavailable = false;
        active_vessel_id = 0;
        navball_reference_frame_id = 0;
        surface_hybrid_frame_id = 0;
        readout_hybrid_frame_id = 0;
        vessel_reference_frame_id = 0;
        flight_object_id = 0;
        surface_flight_object_id = 0;
        readout_target_flight_id = 0;
        readout_target_id = 0;
        readout_target_source = FeatureKind::Unknown;
        navball_target_id = 0;
        navball_target_reference_frame_id = 0;
        navball_target_source = FeatureKind::Unknown;
        flight_streams_added = false;
        sas_active = false;
        rcs_active = false;
        has_target = false;
        status_target_vessel = false;
        status_target_body = false;
        status_target_port = false;
        status_target_vessel_valid = false;
        status_target_body_valid = false;
        status_target_port_valid = false;
        resource_catalog.reset();
        control_bridge.reset();

        navball_streams.reset();
        resource_streams.reset();
        flight_streams.reset();
        readout_streams.reset();
    }

    /// Attempts removal of all vessel streams, then resets local vessel state.
    /// Continues after failures and returns false if any removal failed.
    bool remove_vessel_streams(StreamOperations& operations) {
        bool success = true;
        success = resource_streams.remove_all(operations) && success;
        success = navball_streams.remove_all(operations) && success;
        success = flight_streams.remove_all(operations) && success;
        success = readout_streams.remove_all(operations) && success;
        reset_vessel();
        return success;
    }

    StreamRegistry session_streams;
    StreamRegistry navball_streams;
    StreamRegistry resource_streams;
    StreamRegistry flight_streams;
    StreamRegistry readout_streams;
    ResourceCatalog resource_catalog;
    ControlBridge control_bridge;
    std::uint64_t maneuver_node_id = 0;
    bool maneuver_nodes_unavailable = false;
    std::uint64_t active_vessel_id = 0;
    std::uint64_t observed_active_vessel_id = 0;
    bool active_vessel_refresh_pending = false;
    std::uint64_t navball_reference_frame_id = 0;
    std::uint64_t surface_hybrid_frame_id = 0;
    std::uint64_t readout_hybrid_frame_id = 0;
    std::uint64_t vessel_reference_frame_id = 0;
    std::uint64_t flight_object_id = 0;
    std::uint64_t surface_flight_object_id = 0;
    std::uint64_t readout_target_flight_id = 0;
    std::uint64_t readout_target_id = 0;
    FeatureKind readout_target_source = FeatureKind::Unknown;
    std::uint64_t navball_target_id = 0;
    std::uint64_t navball_target_reference_frame_id = 0;
    FeatureKind navball_target_source = FeatureKind::Unknown;
    std::uint32_t last_scene =
        std::numeric_limits<std::uint32_t>::max();
    bool flight_streams_added = false;
    bool sas_active = false;
    bool rcs_active = false;
    bool has_target = false;
    bool status_target_vessel = false;
    bool status_target_body = false;
    bool status_target_port = false;
    bool status_target_vessel_valid = false;
    bool status_target_body_valid = false;
    bool status_target_port_valid = false;
};

}  // namespace kcan
