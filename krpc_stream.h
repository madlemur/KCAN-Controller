/*
 * KCAN Controller kRPC task declaration.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

/// Runs the kRPC connection and vessel-stream loop indefinitely.
/// host must remain valid while the task runs; the backend expects numeric IPv4.
void krpc_stream_task(const char* host, unsigned short port);
