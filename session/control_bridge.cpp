/*
 * KCAN Controller session control RPC command generation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/control_bridge.h"

#include "krpc/client.h"
#include "krpc/wire.h"

#include <cstring>

namespace kcan {

namespace {

std::vector<std::uint8_t> encode_u64_argument(std::uint64_t value) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, value);
    return argument;
}

std::vector<std::uint8_t> encode_bool_argument(bool value) {
    return encode_u64_argument(value ? 1 : 0);
}

std::vector<std::uint8_t> encode_float_argument(float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    std::vector<std::uint8_t> argument;
    krpc::append_u32(argument, bits);
    return argument;
}

}  // namespace

const char* ControlBridge::button_setter(std::uint8_t control_id) {
    switch (static_cast<VesselControl>(control_id)) {
        case VesselControl::SAS:
            return "Control_set_SAS";
        case VesselControl::RCS:
            return "Control_set_RCS";
        case VesselControl::Gear:
            return "Control_set_Gear";
        case VesselControl::Brakes:
            return "Control_set_Brakes";
        case VesselControl::Lights:
            return "Control_set_Lights";
        case VesselControl::Abort:
            return "Control_set_Abort";
        case VesselControl::ReactionWheels:
            return "Control_set_ReactionWheels";
        case VesselControl::EngineGimbals:
            return "Control_set_EngineGimbals";
        case VesselControl::Legs:
            return "Control_set_Legs";
        case VesselControl::Antennas:
            return "Control_set_Antennas";
        case VesselControl::CargoBays:
            return "Control_set_CargoBays";
        case VesselControl::Intakes:
            return "Control_set_Intakes";
        case VesselControl::Parachutes:
            return "Control_set_Parachutes";
        case VesselControl::Radiators:
            return "Control_set_Radiators";
        case VesselControl::ResourceHarvestersActive:
            return "Control_set_ResourceHarvestersActive";
        case VesselControl::SolarPanels:
            return "Control_set_SolarPanels";
    }
    return nullptr;
}

bool ControlBridge::make_button_call(
    const ButtonEvent& event,
    std::vector<std::uint8_t>& call) const {
    const char* procedure = button_setter(event.button_id);
    if (procedure == nullptr) {
        return false;
    }

    call = krpc::RpcClient::encode_procedure_call(
        "SpaceCenter", procedure,
        {encode_u64_argument(control_object_id),
         encode_bool_argument(event.state == ButtonState::Pressed)});
    return true;
}

bool ControlBridge::make_action_group_call(
    const ActionGroupEvent& event,
    std::vector<std::uint8_t>& call) const {
    call = krpc::RpcClient::encode_procedure_call(
        "SpaceCenter", "Control_ToggleActionGroup",
        {encode_u64_argument(control_object_id),
         encode_u64_argument(event.group_id)});
    return true;
}

bool ControlBridge::make_joystick_calls(
    Joystick joystick, float x, float y, float z,
    std::vector<std::vector<std::uint8_t>>& calls) const {
    const char* setters[3] = {};
    if (joystick == Joystick::Rotation) {
        setters[0] = "Control_set_Pitch";
        setters[1] = "Control_set_Yaw";
        setters[2] = "Control_set_Roll";
    } else if (joystick == Joystick::Translation) {
        setters[0] = "Control_set_Right";
        setters[1] = "Control_set_Up";
        setters[2] = "Control_set_Forward";
    } else {
        calls.clear();
        return false;
    }

    const float axes[3] = {x, y, z};
    calls.clear();
    calls.reserve(3);
    for (std::size_t i = 0; i < 3; ++i) {
        calls.push_back(krpc::RpcClient::encode_procedure_call(
            "SpaceCenter", setters[i],
            {encode_u64_argument(control_object_id),
             encode_float_argument(axes[i])}));
    }
    return true;
}

}  // namespace kcan
