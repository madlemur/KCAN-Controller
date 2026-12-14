/*
 * KCAN Controller Pico kRPC runtime support.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/clock.h"
#include "krpc/lock.h"
#include "krpc/transport.h"

#include "pico/critical_section.h"

#include <cstdint>

namespace kcan {
namespace app {

class PicoClock final : public krpc::Clock {
public:
    std::uint32_t now_ms() const override;
    void sleep_ms(std::uint32_t duration_ms) override;
};

class PicoLock final : public krpc::Lock {
public:
    PicoLock();
    void lock() override;
    void unlock() override;

private:
    critical_section_t section_;
};

std::uint32_t rate_per_second(
    std::uint64_t count, std::uint32_t elapsed_ms);

void update_traffic_display(
    std::uint32_t now_ms,
    std::uint32_t& last_update_ms,
    krpc::Transport& transport);

}  // namespace app
}  // namespace kcan
