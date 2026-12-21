// SPDX-License-Identifier: OFL-1.1
/* Baked bitmap font faces (derived from Archivo Extended, Inter, Noto Sans CJK SC,
   SIL OFL 1.1). Decoupled from the old Pocket wrapper; glyph type is the SDK cfont glyph. */
#pragma once
#include "mosaico_canvas_font.h"
#include <stdint.h>

typedef struct {
    uint8_t line_height;
    uint8_t ascent;
    uint16_t glyph_count;
    const mosaico_cfont_glyph_t *glyphs;
    const uint8_t *bitmap;
} mb_font_face_t;

typedef enum {
    MB_FONT_SM = 0,    /* 18px labels / captions */
    MB_FONT_BODY,      /* 24px body */
    MB_FONT_LG,        /* 30px list row primary */
    MB_FONT_DISP_24,   /* 24px body face reuse */
    MB_FONT_DISP_48,   /* 48px clock / score */
    MB_FONT_DISP_80,   /* 80px hero numerals */
    MB_FONT_COUNT
} mb_font_id_t;

extern const mb_font_face_t g_mb_fonts[MB_FONT_COUNT];
