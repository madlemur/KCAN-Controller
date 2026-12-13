/*
 * KCAN Controller bounded CAN queue publishing.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/clock.h"

#include <cstdio>
#include <cstdint>

namespace kcan {
namespace app {

/// Retries publishing after failures, sleeping 1 ms between attempts.
/// Logs and returns false if a failed attempt reaches the 100 ms timeout;
/// a successful attempt is accepted even if the timeout has elapsed.
template <typename Message, typename Publisher>
bool enqueue_can_message(krpc::Clock& clock, Publisher publisher,
                         const Message& message) {
    constexpr std::uint32_t kTimeoutMs = 100;
    const std::uint32_t started_ms = clock.now_ms();
    while (!publisher(message)) {
        if (clock.now_ms() - started_ms >= kTimeoutMs) {
            std::printf("Dropped CAN publish message: queue timeout\n");
            return false;
        }
        clock.sleep_ms(1);
    }
    return true;
}

}  // namespace app
}  // namespace kcan
