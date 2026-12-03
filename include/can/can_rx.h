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
    SceneChange,
    Button,
    ActionGroup,
    Joystick,
    Telemetry,
    SnapshotRequest,
};

struct RxDispatch {
    RxKind kind = RxKind::Unsupported;
    union Payload {
        SceneChange scene_change;
        ButtonEvent button;
        ActionGroupEvent action_group;
        JoystickEvent joystick;
        Telemetry telemetry;
        SnapshotRequest snapshot_request;
    } payload = {};
};

RxDispatch dispatch_rx(const Frame& frame);

}  // namespace kcan
