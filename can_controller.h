/*
 * KCAN Controller CAN interface declarations.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

enum class CanControlEventType : std::uint8_t {
    Button,
    ActionGroup,
};

struct CanControlEvent {
    CanControlEventType type;
    union Payload {
        kcan::ButtonEvent button;
        kcan::ActionGroupEvent action_group;
    } payload;
};

void can_controller_init();
void can_core_task();
bool can_receive_control_event(CanControlEvent& event);
bool can_receive_joystick_event(kcan::JoystickEvent& event);
bool can_receive_resource_snapshot_request();
bool can_publish_scene_change(kcan::Scene scene);
bool can_publish_resource_catalog(
    const kcan::ResourceCatalogBegin& catalog);
bool can_publish_resource_name(
    const kcan::ResourceNameFragment& fragment);
bool can_publish_resource_value(const kcan::ResourceValue& value);
void can_set_controller_status(bool wifi_connected, bool krpc_connected);
void can_clear_flight_state();
bool can_set_readout_value(kcan::ReadoutValue value, double measurement);
bool can_clear_readout_value(kcan::ReadoutValue value);

// Scalar flight values published from Core 0. Units: altitude, speed and
// vertical speed in cm or cm/s, delta-v in cm/s, stage as the stage number.
// Out-of-range values are ignored.
enum class CanFlightValue : std::uint8_t {
    Altitude,
    Speed,
    VerticalSpeed,
    ManeuverDeltaV,
    Stage,
};
void can_set_flight_value(CanFlightValue value, std::int64_t amount);
void can_clear_flight_value(CanFlightValue value);
void can_set_navball_status(const kcan::NavballStatus& status,
                            kcan::NavballStatusField updated_field);
void can_clear_navball_status(kcan::NavballStatusField field);
bool can_set_navball_direction(
    std::uint16_t signal_id,
    const kcan::NormalizedVector3& direction);
bool can_clear_navball_direction(std::uint16_t signal_id);
void can_take_traffic_counts(std::uint32_t& rx_frames,
                             std::uint32_t& tx_frames);
