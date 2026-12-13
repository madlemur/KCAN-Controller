/*
 * KCAN Controller session control event handling.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <cstdint>
#include <vector>

namespace kcan {

class VesselSession;
struct ControlEvent;

using RpcCallSender =
    bool (*)(const std::vector<std::vector<std::uint8_t>>& calls);

/// Applies a sequenced button or action-group event while flight controls are active.
/// Ignores parachute releases and action-group releases; extended groups require
/// support. Logs send failures, but accepted sequence numbers are not rolled back.
void apply_control_event(VesselSession& session,
                         const ControlEvent& event,
                         RpcCallSender send_calls);
/// Sends three sequenced joystick axes while flight controls are active.
/// Records activity only after a successful send; a failed send still consumes
/// the sequence and is logged.
void apply_joystick_event(VesselSession& session,
                          const JoystickEvent& event,
                          std::uint32_t now_ms,
                          RpcCallSender send_calls);
/// Sends zero axes for active joysticks whose last update reached timeout.
/// Failed sends are logged and retried after another timeout; outside flight
/// or without a control object, this does nothing.
void clear_stale_joystick_axes(VesselSession& session,
                               std::uint32_t now_ms,
                               std::uint32_t timeout_ms,
                               RpcCallSender send_calls);

}  // namespace kcan
