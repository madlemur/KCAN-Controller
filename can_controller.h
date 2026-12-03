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
void can_set_flight_altitude(std::uint32_t altitude_cm);
void can_set_flight_speed(std::uint32_t speed_cm_per_s);
void can_set_navball_status(const kcan::NavballStatus& status,
                            kcan::NavballStatusField updated_field);
bool can_set_navball_direction(
    std::uint16_t signal_id,
    const kcan::NormalizedVector3& direction);
bool can_clear_navball_direction(std::uint16_t signal_id);
void can_set_flight_vertical_speed(std::int32_t speed_cm_per_s);
void can_set_maneuver_delta_v_cm_per_s(std::uint32_t delta_v_cm_per_s);
void can_clear_maneuver_delta_v();
void can_set_current_stage(std::uint8_t current_stage);
void can_take_traffic_counts(std::uint32_t& rx_frames,
                             std::uint32_t& tx_frames);
