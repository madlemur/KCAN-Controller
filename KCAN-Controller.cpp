/*
 * KCAN Controller firmware entry point.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Build for the Pico W with CMake and configure WIFI_SSID, WIFI_PASSWORD,
 * KRPC_HOST, and KRPC_PORT. This starts CAN handling on Core 1 and runs the
 * Wi-Fi-connected kRPC client on Core 0.
 */
#include "can_controller.h"
#include "krpc_stream.h"
#include "status_display.h"

#include <cstdio>

#include "pico/cyw43_arch.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"

int main() {
    stdio_init_all();
    sleep_ms(1500); // Allow USB serial to enumerate

    if (!status_display_init()) {
        std::printf("OLED initialization failed; continuing without display\n");
    }
    status_display_set_wifi_status("CONNECTING");
    status_display_set_krpc_status("WAITING");

    can_controller_init();
    multicore_launch_core1(can_core_task);

    if (cyw43_arch_init()) {
        std::printf("cyw43_arch_init failed\n");
        return 1;
    }

    cyw43_arch_enable_sta_mode();
    std::printf("Connecting to Wi-Fi: %s...\n", WIFI_SSID);
    while (cyw43_arch_wifi_connect_timeout_ms(
        WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK, 30000)) {
        std::printf("Wi-Fi connection failed; retrying\n");
        status_display_set_wifi_status("FAILED");
        sleep_ms(5000);
        status_display_set_wifi_status("CONNECTING");
    }

    const char* ip_address = ip4addr_ntoa(netif_ip4_addr(netif_default));
    std::printf("Connected. IP: %s\n", ip_address);
    status_display_set_wifi_status("CONNECTED");
    status_display_set_ip_address(ip_address);

    while (true) {
        krpc_stream_task(KRPC_HOST, KRPC_PORT);
    }
}
