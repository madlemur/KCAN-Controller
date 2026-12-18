/*
 * KCAN Controller CAN heartbeat scheduling.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <cstdint>

namespace kcan {

/// Reserves MCP2515 TXB2 for heartbeat; telemetry uses TXB0 and TXB1.
/// The READ STATUS bits 2, 4 and 6 indicate pending TX requests.
inline int select_mcp2515_tx_buffer(std::uint8_t status, bool heartbeat) {
    if (heartbeat) return (status & (1U << 6)) == 0 ? 2 : -1;
    if ((status & (1U << 2)) == 0) return 0;
    if ((status & (1U << 4)) == 0) return 1;
    return -1;
}

class HeartbeatSchedule {
public:
    bool due(Scene scene, std::uint32_t now_ms) const {
        if (!attempted_ || scene != last_scene_) return true;
        if (pending_) return now_ms - last_attempt_ms_ >= kRetryMs;
        return now_ms - last_attempt_ms_ >= kPeriodMs;
    }

    void attempted(Scene scene, std::uint32_t now_ms) {
        attempted_ = true;
        pending_ = true;
        last_scene_ = scene;
        last_attempt_ms_ = now_ms;
    }

    void sent() { pending_ = false; }

private:
    static constexpr std::uint32_t kPeriodMs = 1000;
    static constexpr std::uint32_t kRetryMs = 50;
    bool attempted_ = false;
    bool pending_ = false;
    Scene last_scene_ = Scene::Unknown;
    std::uint32_t last_attempt_ms_ = 0;
};

}  // namespace kcan
