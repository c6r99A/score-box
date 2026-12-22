/* Score Box — 8-bit skin.
 *
 * The owner asked for the look of a late-80s football game on a machine that
 * could not afford many colours: chunky blocks, four-step palettes, crests
 * reduced to a few solid cells, square-wave goal horns. Everything here is
 * drawn on a 4 px cell grid (120 x 120 cells over the 480 x 480 panel), so the
 * picture is quantised by construction rather than by a post filter.
 *
 * The AMOLED constraint does not relax for style: no pure white, no large area
 * held still. The whole composition is shifted by WHOLE CELLS (the guard's dx
 * and dy snap down to the grid), so a burn-in offset never smears a block edge
 * into a grey seam. The saver face is a Pong court whose ball never stops.
 */
#ifndef SCORE8_RENDER_H
#define SCORE8_RENDER_H

#include "score_render.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The cell grid step, in pixels. Exposed so listeners (the LED ring, the
 * tests) can reason about the same lattice the picture uses. */
#define SC8_CELL 4

void sc8_render(mosaico_canvas_t *c, const sc_view_t *v);

/* One match, drawn as a stadium cabinet on the finer 2 px lattice.
 * Kept separate from sc8_render because a 44-cell crest and a 60-cell digit
 * cannot be expressed at 4 px without turning to porridge; the rest of the
 * product keeps its cheaper 120-cell grid. */
void sc8_board_face(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *m);

void sc8_roof(mosaico_canvas_t *c);

/* One of the five competition marks at twelve cells, top-left at (gx, gy). */
void sc8_league_mark(mosaico_canvas_t *c, uint8_t idx, int gx, int gy);

/* The same cabinet with a caption instead of a scoreline: no match on today, or
 * a kickoff inside the half hour. */
void sc8_board_plain(mosaico_canvas_t *c, const sc_view_t *v,
                     const sc_match_t *m, const char *head, const char *sub);

/* Dot-matrix text, in physical pixels. The multi-match and standby faces use
 * these instead of the 4-bit cfont: that path needed `mb_fonts_data.c` plus the
 * 3.6 MB system font partition to draw half a dozen team names.
 *   cells = glyph box height in 2 px cells (9 -> 18 px, 15 -> 30 px)
 *   align = 0 left, 1 centre (px is the centre line), 2 right (px is the edge) */
int  sc8_text_width(const char *s, int cells);
void sc8_text(mosaico_canvas_t *c, int px, int py, const char *s, int cells,
              int align, uint16_t col);

#ifdef __cplusplus
}
#endif
#endif /* SCORE8_RENDER_H */
