/*
 * KCAN Controller CAN interface declarations.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "can/control_event.h"

/// Initializes the 32-entry transmit queue and resets connection flags.
/// Does not reset flight state, event queues, or traffic counters.
void can_controller_init();
/// Initializes the MCP2515 for 1 Mbps CAN and runs the Core 1 loop indefinitely.
/// Initialization or periodic encoding errors log and halt this core.
void can_core_task();
/// Removes the oldest queued button or action-group event, if present.
bool can_receive_control_event(kcan::ControlEvent& event);
/// Removes the next pending joystick event, if present.
bool can_receive_joystick_event(kcan::JoystickEvent& event);
/// Consumes the coalesced resource-snapshot request flag.
bool can_receive_resource_snapshot_request();
/// Queues a scene change; false means the queue is unavailable or full.
bool can_publish_scene_change(kcan::Scene scene);
/// Queues a resource catalog header; encoding and transmission happen later.
bool can_publish_resource_catalog(
    const kcan::ResourceCatalogBegin& catalog);
/// Queues a resource-name fragment; encoding and transmission happen later.
bool can_publish_resource_name(
    const kcan::ResourceNameFragment& fragment);
/// Queues a resource value; encoding and transmission happen later.
bool can_publish_resource_value(const kcan::ResourceValue& value);
/// Updates connection flags; on either disconnect clears flight and scene state
/// and attempts to queue an empty resource catalog, ignoring enqueue failure.
void can_set_controller_status(bool wifi_connected, bool krpc_connected);
/// Clears all cached flight values and availability.
void can_clear_flight_state();
/// Stores a finite readout measurement with the current timestamp.
bool can_set_readout_value(kcan::ReadoutValue value, double measurement);
/// Marks a valid readout slot unavailable.
bool can_clear_readout_value(kcan::ReadoutValue value);

// Scalar flight values published from Core 0. Units: altitude in cm,
// vertical speed and delta-v in cm/s, stage as the stage number.
// Out-of-range values are ignored.
enum class CanFlightValue : std::uint8_t {
    Altitude,
    VerticalSpeed,
    ManeuverDeltaV,
    Stage,
};
/// Stores an in-range scalar flight value with the current timestamp.
/// Unsupported or out-of-range values are ignored.
void can_set_flight_value(CanFlightValue value, std::int64_t amount);
/// Marks the selected scalar flight value unavailable.
void can_clear_flight_value(CanFlightValue value);
/// Stores the selected navball status field with the current timestamp.
void can_set_navball_status(const kcan::NavballStatus& status,
                            kcan::NavballStatusField updated_field);
/// Marks the selected navball status field unavailable.
void can_clear_navball_status(kcan::NavballStatusField field);
/// Normalizes, quantizes, and stores a valid marker direction.
bool can_set_navball_direction(
    std::uint16_t signal_id,
    const kcan::NormalizedVector3& direction);
/// Marks a valid navball marker unavailable.
bool can_clear_navball_direction(std::uint16_t signal_id);
/// Normalizes, quantizes, and stores a valid vessel-attitude quaternion.
bool can_set_navball_attitude(const kcan::UnitQuaternion& attitude);
/// Marks the vessel-attitude quaternion unavailable.
void can_clear_navball_attitude();
/// Atomically takes and clears each traffic counter, though not as a single pair.
/// RX counts all read frames; TX counts successful MCP2515 send calls.
void can_take_traffic_counts(std::uint32_t& rx_frames,
                             std::uint32_t& tx_frames);
