/*
 * Hardware-independent readout demonstration.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "readout_module.h"

namespace kcan::modules {

/// Rotate row selections every five seconds and write synthetic measurements.
/// Return false on the first failure, possibly after changing earlier rows.
/// This direct update bypasses the module's scene-frame gate.
inline bool update_readout_demo(ReadoutModule& module, std::uint32_t elapsed_ms,
                                std::uint32_t now_ms) {
    constexpr std::uint32_t kLegendPeriodMs = 5000;
    constexpr std::uint32_t kValuePeriodMs = 100;
    const std::size_t first = (elapsed_ms / kLegendPeriodMs) % kReadoutValueCount;
    const double measurement = 100.0 + (elapsed_ms / kValuePeriodMs % 9000) / 10.0;
    for (std::size_t row = 0; row < ReadoutModule::kRows; ++row) {
        const auto value = static_cast<ReadoutValue>((first + row) % kReadoutValueCount);
        if (!module.select(row, value) || !module.update(value, measurement, now_ms)) {
            return false;
        }
    }
    return true;
}

}  // namespace kcan::modules
