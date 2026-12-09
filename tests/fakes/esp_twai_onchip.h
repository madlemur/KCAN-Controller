#pragma once
#include "esp_twai.h"
using gpio_num_t = int;
constexpr gpio_num_t GPIO_NUM_NC = -1;
struct twai_onchip_node_config_t {
    struct { gpio_num_t tx, rx, quanta_clk_out, bus_off_indicator; } io_cfg;
    struct { std::uint32_t bitrate; } bit_timing;
    int fail_retry_cnt;
    std::uint32_t tx_queue_depth;
};
esp_err_t twai_new_node_onchip(const twai_onchip_node_config_t*, twai_node_handle_t*);
