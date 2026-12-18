/*
 * KCAN Controller firmware entry point.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Build for the Pico W with CMake and configure the values in
 * include/config/local_config.h. This starts CAN handling on Core 1 and runs
 * the Wi-Fi-connected kRPC client on Core 0.
 */
#include "can_controller.h"
#include "krpc_stream.h"
#include "app/wifi_link.h"
#include "status_display.h"
#include "config/runtime_config.h"

#include <cstdio>

#include "pico/cyw43_arch.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"

/// Initializes serial, OLED, CAN, and Wi-Fi, then runs the kRPC task.
/// OLED failure is nonfatal; CYW43 initialization failure returns 1.
int main() {
    stdio_init_all();
    sleep_ms(1500); // Allow USB serial to enumerate
    std::printf("KCAN controller firmware: diagnostics v2 (%s %s)\n",
                __DATE__, __TIME__);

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
    std::printf("Connecting to Wi-Fi: %s...\n", KCAN_WIFI_SSID);
    can_set_controller_status(ensure_wifi_connected(), false);

    while (true) {
        ensure_wifi_connected();
        krpc_stream_task(KCAN_KRPC_HOST, KCAN_KRPC_PORT);
    }
}
