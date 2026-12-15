/*
 * KCAN Controller Pico kRPC runtime support implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "app/pico_krpc_support.h"

#include "can_controller.h"
#include "status_display.h"

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"

#include <algorithm>
#include <cstdio>

namespace kcan {
namespace app {

std::uint32_t PicoClock::now_ms() const {
    return to_ms_since_boot(get_absolute_time());
}

void PicoClock::sleep_ms(std::uint32_t duration_ms) {
    while (duration_ms > 0) {
        cyw43_arch_poll();
        const std::uint32_t slice_ms =
            duration_ms < 10 ? duration_ms : 10;
        ::sleep_ms(slice_ms);
        cyw43_arch_poll();
        duration_ms -= slice_ms;
    }
}

PicoLock::PicoLock() {
    critical_section_init(&section_);
}

void PicoLock::lock() {
    critical_section_enter_blocking(&section_);
}

void PicoLock::unlock() {
    critical_section_exit(&section_);
}

std::uint32_t rate_per_second(
    std::uint64_t count, std::uint32_t elapsed_ms) {
    if (elapsed_ms == 0) return 0;
    const std::uint64_t rate = count * 1000 / elapsed_ms;
    return static_cast<std::uint32_t>(
        std::min<std::uint64_t>(rate, UINT32_MAX));
}

void update_traffic_display(
    std::uint32_t now_ms,
    std::uint32_t& last_update_ms,
    krpc::Transport& transport) {
    constexpr std::uint32_t kTrafficUpdateIntervalMs = 2000;
    const std::uint32_t elapsed_ms = now_ms - last_update_ms;
    if (elapsed_ms < kTrafficUpdateIntervalMs) return;
    last_update_ms = now_ms;

    const std::uint64_t network_bytes =
        static_cast<std::uint64_t>(transport.take_rx_bytes()) +
        transport.take_tx_bytes();
    std::uint32_t can_rx_frames = 0;
    std::uint32_t can_tx_frames = 0;
    can_take_traffic_counts(can_rx_frames, can_tx_frames);

    const std::uint64_t can_frames =
        static_cast<std::uint64_t>(can_rx_frames) + can_tx_frames;
    status_display_set_traffic(
        rate_per_second(network_bytes, elapsed_ms),
        rate_per_second(can_frames, elapsed_ms));
}

}  // namespace app
}  // namespace kcan
