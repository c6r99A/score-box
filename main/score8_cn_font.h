#pragma once
#include <stdint.h>

#define SC8_CN_GLYPHS 209u
#define SC8_CN_CELLS_16 16
extern const uint16_t sc8_cn_16[][16];

#define SC8_CN_CELLS_12 12
extern const uint16_t sc8_cn_12[][12];

typedef struct { uint16_t cp; } sc8_cn_glyph_t;
extern const sc8_cn_glyph_t sc8_cn_index[SC8_CN_GLYPHS];

/* Returns the row table for `cp` at `cells` (16 or 12), or null. */
const uint16_t *sc8_cn_lookup(uint32_t cp, int cells);
