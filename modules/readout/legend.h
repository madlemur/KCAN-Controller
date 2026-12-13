/*
 * Encoding for the EC Buying four-character alphanumeric display.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace kcan::modules {

constexpr std::size_t kLegendBytes = 9;
/// Encode four supported uppercase or space glyphs after the RAM address, in
/// little-endian order. Reject unsupported glyphs or a missing terminator;
/// failure may leave output partially or fully modified.
bool encode_legend(const char (&label)[5], std::uint8_t (&output)[kLegendBytes]);

/// Call attempt with numbers 1 through at most 3 until it returns zero.
/// Invoke wait(1500 ms) between failed attempts; return the last result.
template <typename Attempt, typename Wait>
int retry_legend_init(Attempt attempt, Wait wait) {
    constexpr int kAttempts = 3;
    constexpr std::uint32_t kRetryDelayMs = 1500;
    int result = attempt(1);
    for (int i = 2; result != 0 && i <= kAttempts; ++i) {
        wait(kRetryDelayMs);
        result = attempt(i);
    }
    return result;
}

}  // namespace kcan::modules
