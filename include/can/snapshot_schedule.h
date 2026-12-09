/*
 * KCAN Controller snapshot request coalescing and timing.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <cstdint>

namespace kcan {

class SnapshotSchedule {
public:
    static bool includes(std::uint32_t groups, SnapshotGroup group) {
        return is_valid_snapshot_group(static_cast<std::uint16_t>(group)) &&
               (groups & group_bit(group)) != 0;
    }

    bool request(SnapshotGroup group, std::uint32_t now_ms) {
        if (!is_valid_snapshot_group(static_cast<std::uint16_t>(group))) {
            return false;
        }
        pending_groups_ |= group_bit(group);
        last_request_ms_ = now_ms;
        return true;
    }

    void queue_rebroadcast(std::uint32_t now_ms) {
        if (now_ms - last_rebroadcast_ms_ < kRebroadcastPeriodMs) {
            return;
        }
        last_rebroadcast_ms_ = now_ms;
        pending_groups_ |= group_bit(SnapshotGroup::Scene) |
                           group_bit(SnapshotGroup::Resources);
    }

    std::uint32_t take_due(std::uint32_t now_ms) {
        if (pending_groups_ == 0 ||
            now_ms - last_request_ms_ < kSettleMs ||
            now_ms - last_reply_ms_ < kReplyGapMs) {
            return 0;
        }
        last_reply_ms_ = now_ms;
        const std::uint32_t groups = pending_groups_;
        pending_groups_ = 0;
        return groups;
    }

private:
    static constexpr std::uint32_t group_bit(SnapshotGroup group) {
        return 1U << (static_cast<std::uint32_t>(group) - 1U);
    }

    static constexpr std::uint32_t kRebroadcastPeriodMs = 30000;
    static constexpr std::uint32_t kSettleMs = 50;
    static constexpr std::uint32_t kReplyGapMs = 250;

    std::uint32_t pending_groups_ = 0;
    std::uint32_t last_rebroadcast_ms_ = 0;
    std::uint32_t last_reply_ms_ = 0;
    std::uint32_t last_request_ms_ = 0;
};

}  // namespace kcan
