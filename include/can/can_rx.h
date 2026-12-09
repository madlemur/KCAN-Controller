/*
 * KCAN Controller CAN receive decoding and dispatch.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <cstdint>

namespace kcan {

enum class RxKind : std::uint8_t {
    Unsupported,
    Button,
    ActionGroup,
    Joystick,
    SnapshotRequest,
};

struct RxDispatch {
    RxKind kind = RxKind::Unsupported;
    union Payload {
        ButtonEvent button;
        ActionGroupEvent action_group;
        JoystickEvent joystick;
        SnapshotRequest snapshot_request;
    } payload = {};
};

RxDispatch dispatch_rx(const Frame& frame);

}  // namespace kcan
