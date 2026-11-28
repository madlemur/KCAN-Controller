
#include "can_controller.h"
#include "krpc_stream.h"

#include <cstdio>

#include "pico/cyw43_arch.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"

int main() {
    stdio_init_all();
    sleep_ms(1500); // Allow USB serial to enumerate

    can_controller_init();
    multicore_launch_core1(can_core_task);

    if (cyw43_arch_init()) {
        std::printf("cyw43_arch_init failed\n");
        return 1;
    }

    cyw43_arch_enable_sta_mode();
    std::printf("Connecting to Wi-Fi: %s...\n", WIFI_SSID);
    if (cyw43_arch_wifi_connect_timeout_ms(WIFI_SSID, WIFI_PASSWORD,
                                            CYW43_AUTH_WPA2_AES_PSK, 30000)) {
        std::printf("Wi-Fi connection failed\n");
        return 1;
    }

    std::printf("Connected. IP: %s\n",
                  ip4addr_ntoa(netif_ip4_addr(netif_default)));

    while (true) {
        krpc_stream_task(KRPC_HOST, KRPC_PORT);
    }
}
