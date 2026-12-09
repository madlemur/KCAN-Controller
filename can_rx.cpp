/*
 * KCAN Controller CAN receive decoding implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "can/can_rx.h"

namespace kcan {

RxDispatch dispatch_rx(const Frame& frame) {
    RxDispatch dispatch;

    SnapshotRequest snapshot_request = {};
    if (decode_snapshot_request(frame, snapshot_request)) {
        dispatch.kind = RxKind::SnapshotRequest;
        dispatch.payload.snapshot_request = snapshot_request;
        return dispatch;
    }

    ButtonEvent button = {};
    if (decode_button_event(frame, button)) {
        dispatch.kind = RxKind::Button;
        dispatch.payload.button = button;
        return dispatch;
    }

    ActionGroupEvent action_group = {};
    if (decode_action_group_event(frame, action_group)) {
        dispatch.kind = RxKind::ActionGroup;
        dispatch.payload.action_group = action_group;
        return dispatch;
    }

    JoystickEvent joystick = {};
    if (decode_joystick_event(frame, joystick)) {
        dispatch.kind = RxKind::Joystick;
        dispatch.payload.joystick = joystick;
        return dispatch;
    }

    return dispatch;
}

}  // namespace kcan
