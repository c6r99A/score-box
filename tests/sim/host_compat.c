#include "host_compat.h"
#include <stdlib.h>

void *mb_aligned_alloc(size_t alignment, size_t size)
{
    if (size == 0u) return NULL;
    if (alignment < sizeof(void *)) alignment = sizeof(void *);
    /* Simulator-only fallback: plain allocation, no strict alignment. */
    return malloc(size + alignment);
}
