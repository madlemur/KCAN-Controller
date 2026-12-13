/*
 * MCU-independent KCAN joystick input module.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <cstdint>

namespace kcan::modules {

class JoystickInputModule {
public:
    /// Applies per-joystick deadbands and encodes a CAN joystick frame.
    /// Each joystick has its own wrapping sequence, incremented only on success.
    /// Invalid joystick IDs or unencodable axes return false without updating frame.
    bool sample(Joystick joystick, float x, float y, float z,
                kcan::Frame& frame);

private:
    /// Maps values within the deadband to zero and rescales values outside it.
    /// Does not clamp or validate the input.
    static float apply_deadband(float value, float deadband);

    std::uint16_t rotation_sequence_ = 0;
    std::uint16_t translation_sequence_ = 0;
};

}  // namespace kcan::modules
