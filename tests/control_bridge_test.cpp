/*
 * Host tests for session control RPC command generation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/control_bridge.h"
#include "session/control_handler.h"
#include "session/vessel_session.h"
#include "can/control_event.h"

#include "krpc/client.h"
#include "krpc/wire.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {

std::vector<std::vector<std::vector<std::uint8_t>>> sent_batches;

/// Records an RPC batch and reports successful sending.
bool record_calls(
    const std::vector<std::vector<std::uint8_t>>& calls) {
    sent_batches.push_back(calls);
    return true;
}

/// Encodes an unsigned test argument as a varint.
std::vector<std::uint8_t> u64_argument(std::uint64_t value) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, value);
    return argument;
}

/// Encodes a boolean test argument as a varint.
std::vector<std::uint8_t> bool_argument(bool value) {
    return u64_argument(value ? 1 : 0);
}

/// Encodes a float's bits as a little-endian test argument.
std::vector<std::uint8_t> float_argument(float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    std::vector<std::uint8_t> argument;
    krpc::append_u32(argument, bits);
    return argument;
}

/// Checks button and action-group procedure calls and an unsupported button ID.
void test_button_and_action_group_calls() {
    kcan::ControlBridge bridge;
    bridge.control_object_id = 0x1234;

    const kcan::ButtonEvent button = {
        static_cast<std::uint8_t>(kcan::VesselControl::SAS),
        kcan::ButtonState::Pressed,
        1,
    };
    std::vector<std::uint8_t> call;
    assert(bridge.make_button_call(button, call));
    assert(call == krpc::RpcClient::encode_procedure_call(
                       "SpaceCenter", "Control_set_SAS",
                       {u64_argument(bridge.control_object_id),
                        bool_argument(true)}));
    assert(kcan::ControlBridge::button_setter(255) == nullptr);

    const kcan::ActionGroupEvent action_group = {
        10, kcan::ButtonState::Pressed, 2,
    };
    assert(bridge.make_action_group_call(action_group, call));
    assert(call == krpc::RpcClient::encode_procedure_call(
                       "SpaceCenter", "Control_ToggleActionGroup",
                       {u64_argument(bridge.control_object_id),
                        u64_argument(10)}));
}

/// Checks rotation and translation axis calls and rejection of an invalid joystick.
void test_joystick_axis_calls() {
    kcan::ControlBridge bridge;
    bridge.control_object_id = 42;
    std::vector<std::vector<std::uint8_t>> calls;

    assert(bridge.make_joystick_calls(
        kcan::Joystick::Rotation, 0.25f, -0.5f, 1.0f, calls));
    assert(calls.size() == 3);
    const char* rotation_setters[] = {
        "Control_set_Pitch", "Control_set_Yaw", "Control_set_Roll",
    };
    const float rotation_axes[] = {0.25f, -0.5f, 1.0f};
    for (std::size_t i = 0; i < calls.size(); ++i) {
        assert(calls[i] == krpc::RpcClient::encode_procedure_call(
                               "SpaceCenter", rotation_setters[i],
                               {u64_argument(42),
                                float_argument(rotation_axes[i])}));
    }

    assert(bridge.make_joystick_calls(
        kcan::Joystick::Translation, -0.25f, 0.5f, -1.0f, calls));
    const char* translation_setters[] = {
        "Control_set_Right", "Control_set_Up", "Control_set_Forward",
    };
    const float translation_axes[] = {-0.25f, 0.5f, -1.0f};
    for (std::size_t i = 0; i < calls.size(); ++i) {
        assert(calls[i] == krpc::RpcClient::encode_procedure_call(
                               "SpaceCenter", translation_setters[i],
                               {u64_argument(42),
                                float_argument(translation_axes[i])}));
    }

    assert(!bridge.make_joystick_calls(
        static_cast<kcan::Joystick>(2), 0.0f, 0.0f, 0.0f, calls));
    assert(calls.empty());
}

/// Checks event deduplication, control restrictions, and stale-axis clearing.
void test_control_event_handling_and_stale_axes() {
    kcan::VesselSession session;
    session.update_scene(static_cast<std::uint32_t>(kcan::Scene::Flight));
    session.control_bridge.control_object_id = 42;
    sent_batches.clear();

    kcan::ControlEvent button{};
    button.type = kcan::ControlEventType::Button;
    button.payload.button = {
        static_cast<std::uint8_t>(kcan::VesselControl::SAS),
        kcan::ButtonState::Pressed,
        1,
    };
    kcan::apply_control_event(session, button, record_calls);
    kcan::apply_control_event(session, button, record_calls);
    assert(sent_batches.size() == 1);
    assert(sent_batches.back().size() == 1);

    kcan::ControlEvent parachute_release{};
    parachute_release.type = kcan::ControlEventType::Button;
    parachute_release.payload.button = {
        static_cast<std::uint8_t>(kcan::VesselControl::Parachutes),
        kcan::ButtonState::Released,
        1,
    };
    kcan::apply_control_event(session, parachute_release, record_calls);
    assert(sent_batches.size() == 1);

    kcan::ControlEvent extended_group{};
    extended_group.type = kcan::ControlEventType::ActionGroup;
    extended_group.payload.action_group = {
        10, kcan::ButtonState::Pressed, 1,
    };
    kcan::apply_control_event(session, extended_group, record_calls);
    assert(sent_batches.size() == 1);
    session.control_bridge.extended_action_groups_available = true;
    extended_group.payload.action_group.sequence = 2;
    kcan::apply_control_event(session, extended_group, record_calls);
    assert(sent_batches.size() == 2);

    const kcan::JoystickEvent joystick = {
        kcan::Joystick::Rotation, 0.5f, 0.0f, -0.5f, 1,
    };
    kcan::apply_joystick_event(session, joystick, 100, record_calls);
    assert(sent_batches.size() == 3);
    assert(sent_batches.back().size() == 3);
    kcan::clear_stale_joystick_axes(session, 149, 50, record_calls);
    assert(sent_batches.size() == 3);
    kcan::clear_stale_joystick_axes(session, 150, 50, record_calls);
    assert(sent_batches.size() == 4);
    assert(sent_batches.back().size() == 3);
    assert(!session.control_bridge.joystick_input_active[0]);
}

}  // namespace

/// Runs control call generation and event handling checks.
int main() {
    test_button_and_action_group_calls();
    test_joystick_axis_calls();
    test_control_event_handling_and_stale_axes();
}
