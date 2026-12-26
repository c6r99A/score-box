/* Score Box — PNG badge decode.
 *
 * The eight followed clubs arrive as a 52x52 RGB565 .raw that this project
 * bakes ahead of time, because their ids never change. A temporary fixture has
 * no such id and nobody is going to hand-convert a PNG at 03:00 before a
 * friendly kicks off, so the board learns to read a plain PNG instead: the
 * contributor uploads a normal square image and the panel does the rest.
 *
 * Deliberately narrow: 8-bit, non-interlaced, grey / RGB / palette / RGBA. That
 * is what every image editor emits by default; anything else is refused rather
 * than half-decoded into a smear. Transparency is flattened over black, which is
 * exactly what the panel background is. */
#ifndef SCORE_PNG_DECODE_H
#define SCORE_PNG_DECODE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SC_PNG_BADGE_PX 52

/* Decode `png` into `out` as SC_PNG_BADGE_PX * SC_PNG_BADGE_PX RGB565, box
 * filtered down to the badge size. Returns false on anything unexpected, and
 * the caller then keeps whatever it had (initials shield or the old badge). */
bool sc_png_decode_badge(const uint8_t *png, size_t len, uint16_t *out);

#ifdef __cplusplus
}
#endif
#endif /* SCORE_PNG_DECODE_H */
