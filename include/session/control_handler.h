/*
 * KCAN Controller session control event handling.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <cstdint>
#include <vector>

struct CanControlEvent;

namespace kcan {

class VesselSession;

using RpcCallSender =
    bool (*)(const std::vector<std::vector<std::uint8_t>>& calls);

void apply_control_event(VesselSession& session,
                         const ::CanControlEvent& event,
                         RpcCallSender send_calls);
void apply_joystick_event(VesselSession& session,
                          const JoystickEvent& event,
                          std::uint32_t now_ms,
                          RpcCallSender send_calls);
void clear_stale_joystick_axes(VesselSession& session,
                               std::uint32_t now_ms,
                               std::uint32_t timeout_ms,
                               RpcCallSender send_calls);

}  // namespace kcan
