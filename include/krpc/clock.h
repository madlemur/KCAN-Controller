/*
 * KCAN Controller kRPC clock contract.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>

namespace krpc {

class Clock {
public:
    /// Destroys the clock interface.
    virtual ~Clock() = default;

    /// Returns the implementation's millisecond counter, which may wrap.
    virtual std::uint32_t now_ms() const = 0;
    /// Waits or advances simulated time by the requested duration.
    virtual void sleep_ms(std::uint32_t duration_ms) = 0;
};

}  // namespace krpc
