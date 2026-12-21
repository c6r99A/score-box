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

#ifdef __cplusplus
}
#endif
#endif /* SCORE8_RENDER_H */
