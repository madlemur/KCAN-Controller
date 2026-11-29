/*
 * KCAN Controller OLED status display.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>

bool status_display_init();
void status_display_set_wifi_status(const char* status);
void status_display_set_ip_address(const char* address);
void status_display_set_krpc_status(const char* status);
void status_display_set_can_status(const char* status);
void status_display_set_traffic(std::uint32_t network_bytes_per_second,
                                std::uint32_t can_frames_per_second);
