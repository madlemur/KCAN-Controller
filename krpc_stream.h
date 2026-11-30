/*
 * KCAN Controller kRPC task declaration.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

void krpc_stream_task(const char* host, unsigned short port);
bool wifi_link_is_up();
bool ensure_wifi_connected();
