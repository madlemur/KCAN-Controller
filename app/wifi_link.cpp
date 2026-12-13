/*
 * KCAN Controller Wi-Fi link implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "app/wifi_link.h"

#include "status_display.h"
#include "config/runtime_config.h"

#include "lwip/ip_addr.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "cyw43.h"

#include <cstdio>

namespace {

/// Attempts a Wi-Fi connection and updates the OLED status and IP address.
/// On failure logs, displays FAILED, sleeps five seconds, and returns false.
bool reconnect_wifi() {
    status_display_set_wifi_status("CONNECTING");
    if (!cyw43_arch_wifi_connect_timeout_ms(
            KCAN_WIFI_SSID, KCAN_WIFI_PASSWORD,
            CYW43_AUTH_WPA2_AES_PSK, 30000)) {
        status_display_set_wifi_status("CONNECTED");
        const char* ip_address =
            ip4addr_ntoa(netif_ip4_addr(netif_default));
        status_display_set_ip_address(ip_address);
        std::printf("Wi-Fi reconnected. IP: %s\n", ip_address);
        return true;
    }

    std::printf("Wi-Fi reconnect failed; retrying\n");
    status_display_set_wifi_status("FAILED");
    sleep_ms(5000);
    return false;
}

}  // namespace

bool wifi_link_is_up() {
    return cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) ==
           CYW43_LINK_UP;
}

bool ensure_wifi_connected() {
    while (!wifi_link_is_up()) {
        std::printf("Wi-Fi disconnected; reconnecting\n");
        if (reconnect_wifi()) {
            return true;
        }
    }
    return true;
}
