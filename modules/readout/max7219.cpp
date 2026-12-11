/*
 * MAX7219 chain encoding for four eight-digit displays.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "max7219.h"

namespace kcan::modules {

bool max7219_digit_command(const ReadoutRow (&rows)[ReadoutModule::kRows],
                           std::size_t digit,
                           std::uint8_t (&command)[kMax7219ChainBytes],
                           std::size_t count) {
    if (digit >= 8 || count == 0 || count > ReadoutModule::kRows) return false;
    for (std::size_t slot = 0; slot < count; ++slot) {
        const ReadoutRow& row = rows[count - 1 - slot];
        const std::size_t position = 7 - digit;
        std::uint8_t value = 0x0f;  // Code B blank.
        if (row.state == ReadoutState::Overflow) {
            value = 0x0a;  // Code B minus.
        } else if (row.state == ReadoutState::Available) {
            const char glyph = row.digits[position];
            if (glyph >= '0' && glyph <= '9') {
                value = static_cast<std::uint8_t>(glyph - '0');
            } else if (glyph == '-') {
                value = 0x0a;
            } else if (glyph != ' ') {
                return false;
            }
            if (row.decimal_after == static_cast<int>(position)) value |= 0x80;
        } else if (row.state != ReadoutState::Unavailable) {
            return false;
        }
        command[slot * 2] = static_cast<std::uint8_t>(digit + 1);
        command[slot * 2 + 1] = value;
    }
    return true;
}

bool max7219_broadcast_command(std::uint8_t address, std::uint8_t value,
                               std::uint8_t (&command)[kMax7219ChainBytes],
                               std::size_t count) {
    if (count == 0 || count > ReadoutModule::kRows) return false;
    for (std::size_t slot = 0; slot < count; ++slot) {
        command[slot * 2] = address;
        command[slot * 2 + 1] = value;
    }
    return true;
}

}  // namespace kcan::modules
