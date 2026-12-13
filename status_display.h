/*
 * KCAN Controller OLED status display.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>

/// Initializes I2C, the display mutex, and the OLED; returns false on I2C failure.
/// Call before the status setters.
bool status_display_init();
/// Copies Wi-Fi status and redraws the display; text is truncated to 15 bytes.
void status_display_set_wifi_status(const char* status);
/// Copies the IP address and redraws the display; text is truncated to 15 bytes.
void status_display_set_ip_address(const char* address);
/// Copies kRPC status and redraws the display; text is truncated to 15 bytes.
void status_display_set_krpc_status(const char* status);
/// Copies CAN status and redraws the display; text is truncated to 15 bytes.
void status_display_set_can_status(const char* status);
/// Stores traffic rates and redraws; displayed rates above 999 are shown as MAX.
void status_display_set_traffic(std::uint32_t network_bytes_per_second,
                                std::uint32_t can_frames_per_second);
