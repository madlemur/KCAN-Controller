/*
 * Encoding for the EC Buying four-character alphanumeric display.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "legend.h"

namespace kcan::modules {

bool encode_legend(const char (&label)[5], std::uint8_t (&output)[kLegendBytes]) {
    output[0] = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        std::uint16_t glyph;
        switch (label[i]) {
            case 'A': glyph = 0x00f7; break;
            case 'G': glyph = 0x00bd; break;
            case 'L': glyph = 0x0038; break;
            case ' ': glyph = 0; break;
            default: return false;
        }
        output[1 + i * 2] = static_cast<std::uint8_t>(glyph);
        output[2 + i * 2] = static_cast<std::uint8_t>(glyph >> 8);
    }
    return label[4] == '\0';
}

}  // namespace kcan::modules
