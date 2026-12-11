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
            case 'B': glyph = 0x128f; break;
            case 'D': glyph = 0x120f; break;
            case 'E': glyph = 0x00f9; break;
            case 'F': glyph = 0x00f1; break;
            case 'G': glyph = 0x00bd; break;
            case 'I': glyph = 0x1209; break;
            case 'L': glyph = 0x0038; break;
            case 'M': glyph = 0x0536; break;
            case 'N': glyph = 0x2136; break;
            case 'O': glyph = 0x003f; break;
            case 'P': glyph = 0x00f3; break;
            case 'R': glyph = 0x20f3; break;
            case 'S': glyph = 0x00ed; break;
            case 'T': glyph = 0x1201; break;
            case 'U': glyph = 0x003e; break;
            case ' ': glyph = 0; break;
            default: return false;
        }
        output[1 + i * 2] = static_cast<std::uint8_t>(glyph);
        output[2 + i * 2] = static_cast<std::uint8_t>(glyph >> 8);
    }
    return label[4] == '\0';
}

}  // namespace kcan::modules
