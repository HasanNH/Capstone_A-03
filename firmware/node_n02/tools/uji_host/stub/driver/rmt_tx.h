/* Stub RMT untuk simulasi host tangkapan IR (uji F1). Bukan driver sebenarnya. */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
typedef struct { uint32_t duration0 : 15; uint32_t level0 : 1; uint32_t duration1 : 15; uint32_t level1 : 1; } rmt_symbol_word_t;
typedef struct stub_rmt_ch *rmt_channel_handle_t;
typedef struct stub_rmt_enc *rmt_encoder_handle_t;
typedef int rmt_clock_source_t;
#define RMT_CLK_SRC_DEFAULT 0
typedef struct { int gpio_num; rmt_clock_source_t clk_src; uint32_t resolution_hz; size_t mem_block_symbols; size_t trans_queue_depth;
                 struct { uint32_t invert_out : 1; uint32_t with_dma : 1; } flags; } rmt_tx_channel_config_t;
typedef struct { uint32_t frequency_hz; float duty_cycle; struct { uint32_t polarity_active_low : 1; } flags; } rmt_carrier_config_t;
typedef struct { int dummy; } rmt_copy_encoder_config_t;
typedef struct { int loop_count; struct { uint32_t eot_level : 1; } flags; } rmt_transmit_config_t;
esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t *c, rmt_channel_handle_t *h);
esp_err_t rmt_new_copy_encoder(const rmt_copy_encoder_config_t *c, rmt_encoder_handle_t *h);
esp_err_t rmt_enable(rmt_channel_handle_t h);
esp_err_t rmt_disable(rmt_channel_handle_t h);
esp_err_t rmt_apply_carrier(rmt_channel_handle_t h, const rmt_carrier_config_t *c);
esp_err_t rmt_transmit(rmt_channel_handle_t h, rmt_encoder_handle_t e, const void *d, size_t sz, const rmt_transmit_config_t *c);
esp_err_t rmt_tx_wait_all_done(rmt_channel_handle_t h, int ms);
