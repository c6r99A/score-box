/* Host-only MinGW compatibility shim: MinGW runtime has no standard
 * aligned_alloc(). The SDK zlib host branch calls it; we back it with plain
 * malloc (strict alignment is a PSRAM performance detail the simulator does
 * not need). */
#pragma once
#include <stddef.h>

void *mb_aligned_alloc(size_t alignment, size_t size);
