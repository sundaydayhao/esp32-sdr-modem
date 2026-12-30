#pragma once
#include <stdlib.h>
#define MALLOC_CAP_8BIT 0
#define heap_caps_malloc(size, caps) malloc(size)
#define heap_caps_aligned_alloc(alignment, size, caps) malloc(size)
#define heap_caps_free(ptr) free(ptr)
