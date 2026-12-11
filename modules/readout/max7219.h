/*
 * MAX7219 chain encoding for four eight-digit displays.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "readout_module.h"

#include <cstddef>
#include <cstdint>

namespace kcan::modules {

// Row 0 is nearest the MCU. Digit 0 is the rightmost display position.
constexpr std::size_t kMax7219ChainBytes = ReadoutModule::kRows * 2;
bool max7219_digit_command(const ReadoutRow (&rows)[ReadoutModule::kRows],
                           std::size_t digit,
                           std::uint8_t (&command)[kMax7219ChainBytes],
                           std::size_t count = ReadoutModule::kRows);
bool max7219_broadcast_command(std::uint8_t address, std::uint8_t value,
                               std::uint8_t (&command)[kMax7219ChainBytes],
                               std::size_t count = ReadoutModule::kRows);

}  // namespace kcan::modules
