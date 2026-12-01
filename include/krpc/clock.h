/*
 * KCAN Controller kRPC clock contract.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>

namespace krpc {

class Clock {
public:
    virtual ~Clock() = default;

    virtual std::uint32_t now_ms() const = 0;
    virtual void sleep_ms(std::uint32_t duration_ms) = 0;
};

}  // namespace krpc
