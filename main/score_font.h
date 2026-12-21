// SPDX-License-Identifier: OFL-1.1
/* Thin wrapper around SDK `mosaico_canvas_font` over the baked `g_mb_fonts`
   faces copied from the reviewed Mini Box product (Archivo Extended / Inter /
   Noto Sans CJK SC, SIL OFL 1.1). No system/FreeType fallback on host. */
#pragma once

#include "mosaico_canvas_font.h"
#include "gen/mb_fonts_data.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SC_FONT_SM = MB_FONT_SM,         /* 18px captions */
    SC_FONT_BODY = MB_FONT_BODY,     /* 24px body */
    SC_FONT_LG = MB_FONT_LG,         /* 30px row primary */
    SC_FONT_DIGIT = MB_FONT_DISP_48, /* 48px score digits */
    SC_FONT_HERO = MB_FONT_DISP_80,  /* 80px hero numerals */
    SC_FONT_COUNT = MB_FONT_COUNT
} sc_font_id_t;

void sc_font_init(void);
void sc_font_deinit(void);

int sc_font_measure(sc_font_id_t id, const char *utf8);
int sc_font_line_height(sc_font_id_t id);

void sc_font_draw(mosaico_canvas_t *c, sc_font_id_t id, int x, int y,
                  const char *utf8, uint16_t color, uint8_t alpha);
void sc_font_draw_aligned(mosaico_canvas_t *c, sc_font_id_t id, int x, int y,
                          int max_w, mosaico_align_t align,
                          const char *utf8, uint16_t color, uint8_t alpha);

#ifdef __cplusplus
}
#endif
