/*
 * MCU-independent KCAN joystick input module.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "joystick_module.h"

#include <cmath>
#include <cstdint>

#ifndef KCAN_JOYSTICK_ROTATION_DEADBAND
#define KCAN_JOYSTICK_ROTATION_DEADBAND 0.05
#endif
#ifndef KCAN_JOYSTICK_TRANSLATION_DEADBAND
#define KCAN_JOYSTICK_TRANSLATION_DEADBAND 0.05
#endif

namespace kcan::modules {
namespace {

constexpr float kRotationDeadband = KCAN_JOYSTICK_ROTATION_DEADBAND;
constexpr float kTranslationDeadband = KCAN_JOYSTICK_TRANSLATION_DEADBAND;
static_assert(kRotationDeadband >= 0.0f && kRotationDeadband < 1.0f);
static_assert(kTranslationDeadband >= 0.0f && kTranslationDeadband < 1.0f);

}  // namespace

float JoystickInputModule::apply_deadband(float value, float deadband) {
    const float magnitude = std::fabs(value);
    if (magnitude <= deadband) {
        return 0.0f;
    }

    const float remapped = (magnitude - deadband) / (1.0f - deadband);
    return value < 0.0f ? -remapped : remapped;
}

bool JoystickInputModule::sample(Joystick joystick, float x, float y,
                                 float z, kcan::Frame& frame) {
    std::uint16_t* sequence = nullptr;
    float deadband = 0.0f;
    if (joystick == kcan::Joystick::Rotation) {
        sequence = &rotation_sequence_;
        deadband = kRotationDeadband;
    } else if (joystick == kcan::Joystick::Translation) {
        sequence = &translation_sequence_;
        deadband = kTranslationDeadband;
    } else {
        return false;
    }

    const kcan::JoystickEvent event = {
        joystick,
        apply_deadband(x, deadband),
        apply_deadband(y, deadband),
        apply_deadband(z, deadband),
        *sequence,
    };
    if (!kcan::encode_joystick_event(event, frame)) {
        return false;
    }

    ++(*sequence);
    return true;
}

}  // namespace kcan::modules
