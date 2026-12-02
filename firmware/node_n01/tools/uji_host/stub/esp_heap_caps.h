#pragma once
#include <stdlib.h>
#define MALLOC_CAP_DMA 1
#define MALLOC_CAP_INTERNAL 2
static inline void *heap_caps_calloc(size_t n, size_t sz, unsigned caps) { (void)caps; return calloc(n, sz); }
