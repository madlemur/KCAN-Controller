/*
 * KCAN Controller Wi-Fi link.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

/// Reports whether the station interface currently reports link up.
bool wifi_link_is_up();
/// Blocks until Wi-Fi is up or a reconnect succeeds, logging retries.
/// Each attempt can take 30 seconds; failed attempts sleep for five seconds.
bool ensure_wifi_connected();
