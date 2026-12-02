#pragma once
#include "driver/rmt_tx.h"
#include <stdbool.h>
typedef struct { int gpio_num; rmt_clock_source_t clk_src; uint32_t resolution_hz; size_t mem_block_symbols;
                 struct { uint32_t invert_in : 1; uint32_t with_dma : 1; } flags; } rmt_rx_channel_config_t;
typedef struct { rmt_symbol_word_t *received_symbols; size_t num_symbols; } rmt_rx_done_event_data_t;
typedef bool (*rmt_rx_done_callback_t)(rmt_channel_handle_t ch, const rmt_rx_done_event_data_t *ed, void *ctx);
typedef struct { rmt_rx_done_callback_t on_recv_done; } rmt_rx_event_callbacks_t;
typedef struct { uint32_t signal_range_min_ns; uint32_t signal_range_max_ns; } rmt_receive_config_t;
esp_err_t rmt_new_rx_channel(const rmt_rx_channel_config_t *c, rmt_channel_handle_t *h);
esp_err_t rmt_rx_register_event_callbacks(rmt_channel_handle_t h, const rmt_rx_event_callbacks_t *cb, void *ctx);
esp_err_t rmt_receive(rmt_channel_handle_t h, void *buf, size_t sz, const rmt_receive_config_t *c);
