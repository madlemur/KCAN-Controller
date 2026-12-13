/*
 * Host tests for the KCAN joystick input module.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "joystick_module.h"

#include <cassert>
#include <cmath>
#include <cstdint>

/// Checks deadband remapping, independent sequences, and rejected samples.
int main() {
    kcan::modules::JoystickInputModule joystick;
    kcan::Frame frame{};
    kcan::JoystickEvent event{};

    assert(joystick.sample(kcan::Joystick::Rotation, 0.05f, 0.525f,
                           -0.525f, frame));
    assert(kcan::decode_joystick_event(frame, event));
    assert(event.sequence == 0);
    assert(std::fabs(event.x) < 0.0001f);
    assert(std::fabs(event.y - 0.5f) < 0.0001f);
    assert(std::fabs(event.z + 0.5f) < 0.0001f);

    assert(joystick.sample(kcan::Joystick::Translation, 0.525f, 0.0f,
                           -0.525f, frame));
    assert(kcan::decode_joystick_event(frame, event));
    assert(event.sequence == 0);
    assert(std::fabs(event.x - 0.5f) < 0.0001f);
    assert(std::fabs(event.y) < 0.0001f);
    assert(std::fabs(event.z + 0.5f) < 0.0001f);

    assert(!joystick.sample(static_cast<kcan::Joystick>(2), 0.0f, 0.0f,
                            0.0f, frame));
    assert(!joystick.sample(kcan::Joystick::Rotation, 1.1f, 0.0f, 0.0f,
                            frame));
    assert(joystick.sample(kcan::Joystick::Rotation, -0.525f, 0.0f,
                           0.0f, frame));
    assert(kcan::decode_joystick_event(frame, event));
    assert(event.sequence == 1);
    assert(std::fabs(event.x + 0.5f) < 0.0001f);
}
