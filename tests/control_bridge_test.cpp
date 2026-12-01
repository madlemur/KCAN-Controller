/*
 * Host tests for session control RPC command generation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/control_bridge.h"

#include "krpc/client.h"
#include "krpc/wire.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

std::vector<std::uint8_t> u64_argument(std::uint64_t value) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, value);
    return argument;
}

std::vector<std::uint8_t> bool_argument(bool value) {
    return u64_argument(value ? 1 : 0);
}

std::vector<std::uint8_t> float_argument(float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    std::vector<std::uint8_t> argument;
    krpc::append_u32(argument, bits);
    return argument;
}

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

}  // namespace

int main() {
    test_button_and_action_group_calls();
    test_joystick_axis_calls();
}
