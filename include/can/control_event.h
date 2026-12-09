/*
 * KCAN Controller control event shared by the CAN and session layers.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

namespace kcan {

enum class ControlEventType : std::uint8_t {
    Button,
    ActionGroup,
};

struct ControlEvent {
    ControlEventType type;
    union Payload {
        ButtonEvent button;
        ActionGroupEvent action_group;
    } payload;
};

}  // namespace kcan
