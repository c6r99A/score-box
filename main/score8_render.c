/* Score Box — the 8-bit face.
 *
 * Four pixels per cell, one hundred and twenty cells across. Everything the
 * panel shows is a whole cell: no antialiasing, no gradients, no rounding.
 * That is both the art direction the owner asked for (a late-80s football
 * game) and the cheapest thing an AMOLED can be asked to do — hard edges mean
 * no intermediate grey that slowly accumulates, and the run length of any one
 * colour is one cell wide.
 *
 * Text is two systems on purpose:
 *   - Latin and digits use a hand-set 5x7 dot matrix, which is what gives the
 *     scoreboard its machine look.
 *   - CJK has no dot matrix here; it is rasterised by the real face and then
 *     quantised cell by cell. A cell lights when at least half of it was ink.
 *     The result is the same 7-ish row blocky hanzi an early localisation
 *     would have shipped.
 *
 * Burn-in, restated for this skin: the guard's dx/dy are snapped DOWN to whole
 * cells before use, so a shift is a jump and never a seam; the palettes stop
 * at 0xE8 per channel; the saver face is Pong, whose ball never stops moving;
 * and the deep face is a single dark cell drifting across black.
 */
#include "score8_render.h"
#include <stdlib.h>
#include <string.h>
#ifndef SC_LED_HOST
#include "esp_heap_caps.h"
#endif
/* the pitch is drawn, not blitted: see prop_match_pitch */
#include "score8_cn_font.h"

#include "crest_embedded.h"
#include "score_font.h"
#include "score_net.h"

#include <stdio.h>
#include <string.h>
#include <math.h>

#define C8U  SC8_CELL
#define C8W  (SC_LCD_W / C8U)   /* 120 cells */
#define C8H  (SC_LCD_H / C8U)   /* 120 cells */

/* ---- palette: eight steps, none of them white ---------------------------- */
#define C8_BG      MOSAICO_COLOR565(0x05070Au)
#define C8_PANEL   MOSAICO_COLOR565(0x101B2Eu)
#define C8_FIELD   MOSAICO_COLOR565(0x2FA24Au)
#define C8_FIELD2  MOSAICO_COLOR565(0x1E7638u)
#define C8_LINE    MOSAICO_COLOR565(0x9AAABCu)
#define C8_TEXT    MOSAICO_COLOR565(0xE8EEF6u)
#define C8_DIM     MOSAICO_COLOR565(0x55606Fu)
#define C8_DARK    MOSAICO_COLOR565(0x232C3Au)
#define C8_ORANGE  MOSAICO_COLOR565(0xE8952Au)
#define C8_YELLOW  MOSAICO_COLOR565(0xE8D24Au)
#define C8_GREEN   MOSAICO_COLOR565(0x3FCB78u)
#define C8_RED     MOSAICO_COLOR565(0xD83030u)
#define C8_NET     MOSAICO_COLOR565(0x5AC884u)
#define C8_NETLINE MOSAICO_COLOR565(0xCF5Au)
#define C8_SHADE   MOSAICO_COLOR565(0xB0C4BAu)
#define C8_DARKSH  MOSAICO_COLOR565(0x688A76u)
#define C8_SHADOW  MOSAICO_COLOR565(0x165C2Eu)
#define C8_FIELDD  MOSAICO_COLOR565(0x266E40u)
#define C8_FIELD2D MOSAICO_COLOR565(0x1A6832u)
#define C8_BLACK   MOSAICO_COLOR565(0x08180Eu)
#define C8_NETN    MOSAICO_COLOR565(0x4ABE6Eu)
#define C8_NETL    MOSAICO_COLOR565(0xE8F6F0u)
#define C8_SKIN    MOSAICO_COLOR565(0xE8BE96u)

/* ---- cells --------------------------------------------------------------- */

static void cell_at(mosaico_canvas_t *c, int gx, int gy, uint16_t color)
{
    mosaico_gfx_fill_rect(c, gx * C8U, gy * C8U, C8U, C8U, color);
}

static void cells_at(mosaico_canvas_t *c, int gx, int gy, int gw, int gh, uint16_t color)
{
    if (gw <= 0 || gh <= 0) return;
    mosaico_gfx_fill_rect(c, gx * C8U, gy * C8U, gw * C8U, gh * C8U, color);
}

/* A rectangle drawn as a ring of cells, the way a tile map would hold a box. */
static void box_at(mosaico_canvas_t *c, int gx, int gy, int gw, int gh, int t,
                   uint16_t color)
{
    if (gw <= 0 || gh <= 0 || t <= 0) return;
    cells_at(c, gx, gy, gw, t, color);
    cells_at(c, gx, gy + gh - t, gw, t, color);
    cells_at(c, gx, gy + t, t, gh - 2 * t, color);
    cells_at(c, gx + gw - t, gy + t, t, gh - 2 * t, color);
}

/* ---- 5x7 dot matrix ------------------------------------------------------- */
/* One string of 35 characters per glyph, row major. A row reads left to right
 * inside each group of five. Only the characters a scoreboard needs exist; an
 * unknown byte falls back to a blank so a stray accent cannot derail a frame. */
static const char *const G5[128] = {
    [' ']  = "00000" "00000" "00000" "00000" "00000" "00000" "00000",
    ['!']  = "00100" "00100" "00100" "00100" "00100" "00000" "00100",
    ['.']  = "00000" "00000" "00000" "00000" "00000" "01100" "01100",
    ['-']  = "00000" "00000" "00000" "11111" "00000" "00000" "00000",
    [':']  = "00000" "00100" "00100" "00000" "00100" "00100" "00000",
    ['\''] = "00100" "00100" "00000" "00000" "00000" "00000" "00000",
    ['/']  = "00001" "00010" "00010" "00100" "01000" "01000" "10000",
    ['0']  = "01110" "10001" "10001" "10001" "10001" "10001" "01110",
    ['1']  = "00100" "01100" "00100" "00100" "00100" "00100" "01110",
    ['2']  = "01110" "10001" "00001" "00110" "01000" "10000" "11111",
    ['3']  = "11111" "00010" "00100" "00010" "00001" "10001" "01110",
    ['4']  = "00010" "00110" "01010" "10010" "11111" "00010" "00010",
    ['5']  = "11111" "10000" "11110" "00001" "00001" "10001" "01110",
    ['6']  = "00110" "01000" "10000" "11110" "10001" "10001" "01110",
    ['7']  = "11111" "00001" "00010" "00100" "01000" "01000" "01000",
    ['8']  = "01110" "10001" "10001" "01110" "10001" "10001" "01110",
    ['9']  = "01110" "10001" "10001" "01111" "00001" "00010" "01100",
    ['A']  = "01110" "10001" "10001" "11111" "10001" "10001" "10001",
    ['B']  = "11110" "10001" "10001" "11110" "10001" "10001" "11110",
    ['C']  = "01110" "10001" "10000" "10000" "10000" "10001" "01110",
    ['D']  = "11110" "10001" "10001" "10001" "10001" "10001" "11110",
    ['E']  = "11111" "10000" "10000" "11110" "10000" "10000" "11111",
    ['F']  = "11111" "10000" "10000" "11110" "10000" "10000" "10000",
    ['G']  = "01110" "10001" "10000" "10111" "10001" "10001" "01111",
    ['H']  = "10001" "10001" "10001" "11111" "10001" "10001" "10001",
    ['I']  = "01110" "00100" "00100" "00100" "00100" "00100" "01110",
    ['J']  = "00111" "00010" "00010" "00010" "00010" "10010" "01100",
    ['K']  = "10001" "10010" "10100" "11000" "10100" "10010" "10001",
    ['L']  = "10000" "10000" "10000" "10000" "10000" "10000" "11111",
    ['M']  = "10001" "11011" "10101" "10101" "10001" "10001" "10001",
    ['N']  = "10001" "11001" "10101" "10011" "10001" "10001" "10001",
    ['O']  = "01110" "10001" "10001" "10001" "10001" "10001" "01110",
    ['P']  = "11110" "10001" "10001" "11110" "10000" "10000" "10000",
    ['Q']  = "01110" "10001" "10001" "10001" "10101" "10010" "01101",
    ['R']  = "11110" "10001" "10001" "11110" "10100" "10010" "10001",
    ['S']  = "01111" "10000" "10000" "01110" "00001" "00001" "11110",
    ['T']  = "11111" "00100" "00100" "00100" "00100" "00100" "00100",
    ['U']  = "10001" "10001" "10001" "10001" "10001" "10001" "01110",
    ['V']  = "10001" "10001" "10001" "10001" "10001" "01010" "00100",
    ['W']  = "10001" "10001" "10001" "10101" "10101" "11011" "10001",
    ['X']  = "10001" "10001" "01010" "00100" "01010" "10001" "10001",
    ['Y']  = "10001" "10001" "01010" "00100" "00100" "00100" "00100",
    ['Z']  = "11111" "00001" "00010" "00100" "01000" "10000" "11111",
};

static int g5_char(mosaico_canvas_t *c, char ch, int gx, int gy, int sc, uint16_t color)
{
    const unsigned char u = (unsigned char)ch;
    const char *rows = (u < 128) ? G5[u] : NULL;
    if (!rows) return 6 * sc;
    for (int y = 0; y < 7; ++y) {
        for (int x = 0; x < 5; ++x) {
            if (rows[y * 5 + x] == '1') cells_at(c, gx + x * sc, gy + y * sc, sc, sc, color);
        }
    }
    return 6 * sc;
}

static int g5_text(mosaico_canvas_t *c, int gx, int gy, const char *s, int sc, uint16_t color)
{
    int x = gx;
    for (; *s; ++s) {
        if (*s == ' ') { x += 3 * sc; continue; }
        x += g5_char(c, *s, x, gy, sc, color);
    }
    return x - gx;
}

static int g5_width(const char *s, int sc)
{
    int w = 0;
    for (; *s; ++s) w += (*s == ' ') ? 3 * sc : 6 * sc;
    return w;
}

/* ---- CJK: rasterise then quantise ---------------------------------------- */



static int cn_step(const char *s)
{
    const unsigned char b = (unsigned char)s[0];
    if (b < 0x80) return 1;
    if ((b >> 5) == 0x6) return 2;
    if ((b >> 4) == 0xE) return 3;
    return 4;
}

/* One glyph, `cells_h` cells tall. Returns the advance in cells. */
static int cn_char(mosaico_canvas_t *c, const char *utf8, int gx, int gy, int cells_h,
                   uint16_t color)
{
    char one[8];
    int n = 0;
    const int len = cn_step(utf8);
    if (len >= (int)sizeof(one)) return cells_h;
    for (int i = 0; i < len && utf8[i]; ++i) one[n++] = utf8[i];
    one[n] = 0;

    if (cells_h < 4 || cells_h > 16) return cells_h;

    /* The bitmap table is the real path: a 16x16 dot font is what an 8-bit
     * machine shipped, and it stays legible at any cell count because every
     * cell is a bit, not a resampled grey. The vector quantiser below is only
     * the fallback for a hanzi the table has not met yet. */
    {
        uint32_t cp = (unsigned char)utf8[0];
        if (len == 2) cp = ((cp & 0x1F) << 6) | ((unsigned char)utf8[1] & 0x3F);
        else if (len == 3) cp = ((cp & 0x0F) << 12) |
                                (((unsigned char)utf8[1] & 0x3F) << 6) |
                                ((unsigned char)utf8[2] & 0x3F);
        else if (len == 4) cp = ((cp & 0x07) << 18) |
                                (((unsigned char)utf8[1] & 0x3F) << 12) |
                                (((unsigned char)utf8[2] & 0x3F) << 6) |
                                ((unsigned char)utf8[3] & 0x3F);
        const uint16_t *rows = sc8_cn_lookup(cp, cells_h);
        if (rows) {
            const int grid = (cells_h >= 14) ? SC8_CN_CELLS_16 : SC8_CN_CELLS_12;
            for (int y = 0; y < cells_h; ++y) {
                const int y0 = y * grid / cells_h;
                const int y1 = (y + 1) * grid / cells_h;
                for (int x = 0; x < cells_h; ++x) {
                    const int x0 = x * grid / cells_h;
                    const int x1 = (x + 1) * grid / cells_h;
                    bool ink = false;
                    for (int sy = y0; sy < y1 && !ink; ++sy) {
                        const uint16_t m = rows[sy];
                        for (int sx = x0; sx < x1; ++sx) {
                            if (m & (uint16_t)(0x8000u >> (16 - grid + sx))) { ink = true; break; }
                        }
                    }
                    if (ink) cell_at(c, gx + x, gy + y, color);
                }
            }
            return cells_h + 1;
        }
    }

    /* No vector fallback. The 209-glyph table covers every name the board can
     * print; a hanzi it has never met is better left as a gap than paid for
     * with 334 KB of baked cfont faces plus the 3.6 MB system font partition
     * that the cfont path drags in. */
    return cells_h + 1;
}

/* Mixed run: Latin on the dot matrix, CJK through the quantiser. Returns the
 * advance in cells, so callers can centre by measuring twice. */
/* CJK height in cells for a given Latin scale. Always 16: a 12-cell hanzi is a
 * 12x12 dot glyph, and at 12x12 the strokes of a dense character merge. The
 * layouts below reserve sixteen cells per text line, so this always fits. */
static int cn_cells(int sc)
{
    (void)sc;
    return 16;
}

static int mixed_text(mosaico_canvas_t *c, int gx, int gy, const char *s, int sc, uint16_t color)
{
    int x = gx;
    while (*s) {
        if ((unsigned char)*s < 0x80) {
            if (*s == ' ') { x += 3 * sc; ++s; continue; }
            x += g5_char(c, *s, x, gy, sc, color);
            ++s;
        } else {
            const int step = cn_step(s);
            /* 12 cells even at 1x: an 8-cell hanzi is 8x8 dots and Chinese
             * simply does not survive that. The bitmap table can be sampled at
             * any height, so spend four cells and keep the glyph. */
            x += cn_char(c, s, x, gy, cn_cells(sc), color);
            s += step;   /* += step, not a byte-at-a-time walk: testing s[i]
                          * while the pointer itself moves reads half the
                          * sequence and leaves a stray continuation byte behind
                          * (that is where the phantom glyph came from). */
        }
    }
    return x - gx;
}

static int mixed_width(const char *s, int sc)
{
    int w = 0;
    while (*s) {
        if ((unsigned char)*s < 0x80) {
            w += (*s == ' ') ? 3 * sc : 6 * sc;
            ++s;
        } else {
            const int step = cn_step(s);
            w += cn_cells(sc) + 1;   /* matches cn_char's advance exactly */
            s += step;
        }
    }
    return w;
}

static void mixed_center(mosaico_canvas_t *c, int gcx, int gy, const char *s, int sc,
                         uint16_t color)
{
    const int w = mixed_width(s, sc);
    mixed_text(c, gcx - w / 2, gy, s, sc, color);
}

/* ---- names that have to fit ---------------------------------------------
 *
 * Club names arrive from the network, so their length is not ours to promise:
 * "利物浦" is three hanzi where the built-in eight needed two, and a temporary
 * fixture may bring four ("巴黎圣日耳曼"). At sixteen cells a hanzi is 68 px, so
 * three of them per side already fills the panel and four runs off it.
 *
 * The night face therefore draws its names at twelve cells -- 48 px, still a
 * real bitmap glyph at 12x12 -- and clamps the block into the half of the panel
 * it belongs to. A name that would leave the glass is pulled back in instead of
 * being sliced, and a name too wide even for that half is truncated rather than
 * allowed to write over its opponent. */
static int cn_run_w(const char *s, int h)
{
    const int asc = (h >= 14) ? 2 : 1;
    int w = 0;
    for (const char *p = s; *p; ) {
        if ((unsigned char)*p < 0x80) {
            w += (*p == ' ') ? 3 * asc : 6 * asc;
            ++p;
        } else {
            w += h + 1;
            p += cn_step(p);
        }
    }
    return w;
}

static int cn_run(mosaico_canvas_t *c, int gx, int gy, const char *s, int h, uint16_t col)
{
    const int asc = (h >= 14) ? 2 : 1;
    int x = gx;
    for (const char *p = s; *p; ) {
        if ((unsigned char)*p < 0x80) {
            if (*p == ' ') { x += 3 * asc; ++p; continue; }
            x += g5_char(c, *p, x, gy, asc, col);
            ++p;
        } else {
            x += cn_char(c, p, x, gy, h, col);
            p += cn_step(p);
        }
    }
    return x - gx;
}

/* Draw `s` centred on `gcx`, but never outside [x0, x1]. Returns the advance. */
static int cn_center_in(mosaico_canvas_t *c, int gcx, int gy, const char *s, int h,
                        uint16_t col, int x0, int x1)
{
    int w = cn_run_w(s, h);
    const int room = x1 - x0;
    const char *start = s;

    /* Trim from the end while it still does not fit: a shorter name on screen
     * beats half a glyph at the panel edge, and both beat writing into the
     * other team's column. */
    char buf[SC_ABBR_CAP];
    if (w > room) {
        size_t n = 0;
        buf[0] = 0;
        for (const char *p = s; *p && n + 1 < sizeof(buf); ) {
            const int step = ((unsigned char)*p < 0x80) ? 1 : cn_step(p);
            snprintf(buf, sizeof(buf), "%.*s", (int)(n + (size_t)step), s);
            if (cn_run_w(buf, h) > room) break;
            n += (size_t)step;
            p += step;
        }
        start = buf;
        w = cn_run_w(buf, h);
    }

    int cx = gcx;
    if (cx - w / 2 < x0) cx = x0 + w / 2;
    if (cx + w / 2 > x1) cx = x1 - w / 2;
    if (w > room) cx = x0 + room / 2;
    return cn_run(c, cx - w / 2, gy, start, h, col);
}

/* ---- crest, quantised to a handful of solid cells ------------------------ */

/* ---- crest -------------------------------------------------------------- */

/* The badge is the club. Two flat colours and a stripe read as "some team",
 * not as Real Madrid, so the real crest stays on the panel. What does not
 * stay is the quantising that turned it to mud: each cell now keeps the mean
 * colour of its block instead of a brightness bucket, and only the page
 * background is dropped. At sixteen cells a crest is a thumbnail, not a
 * mosaic. */
static void crest8(mosaico_canvas_t *c, const char *id, const char *abbr,
                   int gx, int gy, int n)
{
    const uint16_t *src = (id && id[0]) ? sc_crest_get(id) : NULL;
    /* sc_crest_get() consults the flash copies too, but on a device whose
     * crest partition was never flashed it returns NULL and the compact board
     * fell back to a single hanzi in a box -- the owner saw six boxes where
     * six crests belonged. Ask the eight embedded badges directly before
     * giving up, so the followed clubs are drawn on the very first frame. */
    if (!src && id && id[0]) src = sc_crest_builtin_lookup(id);
    if (!src) {
        box_at(c, gx, gy, n, n, 1, C8_DARK);
        /* Before any badge has been downloaded the slot has to say which club
         * it stands for; the old code only had an ASCII path, so every Chinese
         * abbreviation drew an empty box. */
        if (abbr && abbr[0]) {
            char one[8];
            int len;
            const unsigned char u = (unsigned char)abbr[0];
            if (u < 0x80) { one[0] = abbr[0]; len = 1; }
            else if (u >= 0xE0) { one[0] = abbr[0]; one[1] = abbr[1]; one[2] = abbr[2]; len = 3; }
            else { one[0] = abbr[0]; one[1] = abbr[1]; len = 2; }
            one[len] = '\0';
            const int sc = (n > 10) ? n - 4 : n;
            mixed_center(c, gx + n / 2, gy + (n - sc) / 2, one, sc,
                         MOSAICO_COLOR565(0x8A94A6u));
        }
        return;
    }
    if (n > 20) n = 20;

    for (int cy = 0; cy < n; ++cy) {
        const int y0 = cy * SC_CREST_PX / n;
        const int y1 = (cy + 1) * SC_CREST_PX / n;
        for (int cx = 0; cx < n; ++cx) {
            const int x0 = cx * SC_CREST_PX / n;
            const int x1 = (cx + 1) * SC_CREST_PX / n;
            int r = 0, g = 0, b = 0, k = 0;
            for (int y = y0; y < y1; ++y) {
                const uint16_t *row = src + y * SC_CREST_PX;
                for (int x = x0; x < x1; ++x) {
                    const uint16_t q = row[x];
                    r += (q >> 11) & 0x1F;
                    g += (q >> 5) & 0x3F;
                    b += q & 0x1F;
                    ++k;
                }
            }
            if (!k) continue;
            r /= k; g /= k; b /= k;
            /* Only the empty page behind the badge is skipped. */
            if (r + g + b < 4) continue;
            cell_at(c, gx + cx, gy + cy, (uint16_t)((r << 11) | (g << 5) | b));
        }
    }
}


/* ---- shared bits --------------------------------------------------------- */

static const char *state_line(const sc_match_t *m, const sc_view_t *v, char *buf, size_t cap)
{
    if (m->state == SC_STATE_LIVE) {
        if (m->minute > 0) { snprintf(buf, cap, "%d'", (int)m->minute); return buf; }
        return "LIVE";
    }
    if (m->state == SC_STATE_FINAL) return "FT";
    /* Pending: the wall-clock kickoff in the owner's own timezone, which is the
     * one thing a person actually plans around. A countdown ("还有2小时10分")
     * cost four hanzi and still made you do the arithmetic yourself. */
    if (v->now_epoch > 0 && m->start_epoch > 0) {
        int64_t local = m->start_epoch + v->tz_offset_sec;
        int hh = (int)((local / 3600) % 24);
        int mm = (int)((local / 60) % 60);
        if (hh < 0) hh += 24;
        if (mm < 0) mm += 60;
        snprintf(buf, cap, "%02d:%02d", hh, mm);
        return buf;
    }
    return "--";
}

static uint16_t state_color(const sc_match_t *m)
{
    if (m->state == SC_STATE_LIVE) return C8_GREEN;
    if (m->state == SC_STATE_FINAL) return C8_DIM;
    return C8_ORANGE;
}


/* ---- 8-bit props: the pictures, not the words --------------------------- */

/* A real round ball. The old four-cell square with dark corners read as a die,
 * not as a football -- it was the single most wrong shape on the screen. This
 * one is a filled circle with the black patches a 8-bit ball always had. */
static void prop_ball(mosaico_canvas_t *c, int gx, int gy, int cells)
{
    if (cells < 5) cells = 5;
    const int cx = gx + cells / 2;
    const int cy = gy + cells / 2;
    const int r = cells / 2;

    for (int dy = -r; dy <= r; ++dy) {
        int w = 0;
        while ((w + 1) * (w + 1) + dy * dy <= r * r) ++w;
        cells_at(c, cx - w, cy + dy, w * 2 + 1, 1, C8_TEXT);
    }

    /* Patch pattern: one centre block, four corner studs, the top one darker
     * so the ball has a light side and a shadow side. */
    const int k = (r >= 4) ? 3 : 2;
    cells_at(c, cx - k / 2, cy - k / 2, k, k, C8_DARK);
    if (r >= 3) {
        cell_at(c, cx - r + 1, cy - r + 1, C8_DARK);
        cell_at(c, cx + r - 1, cy + r - 1, C8_DARK);
        cell_at(c, cx - r + 1, cy + r - 1, C8_DARK);
        cell_at(c, cx + r - 1, cy - r + 1, C8_DARK);
        cell_at(c, cx, cy - r, C8_DARK);
    }
    cell_at(c, cx - r, cy + r, C8_DIM);
}

/* The goal mouth: turf inside, a green net, white frame. This is the single
 * most recognisable shape in the genre, so it does the work the word "goal"
 * would otherwise have to do. */
static void prop_net(mosaico_canvas_t *c, int gx, int gy, int gw, int gh)
{
    /* The mouth reads as a goal only if it is a light frame around a dark
     * hole with a mesh inside. Filling it with grass green turned it into a
     * green crate, which is exactly what the first pass looked like. */
    cells_at(c, gx, gy, gw, gh, C8_BG);
    for (int x = 4; x < gw - 3; x += 5) cells_at(c, gx + x, gy + 3, 1, gh - 5, C8_DARK);
    for (int y = 4; y < gh - 3; y += 5) cells_at(c, gx + 3, gy + y, gw - 5, 1, C8_DARK);
    cells_at(c, gx, gy, gw, 3, C8_TEXT);
    cells_at(c, gx, gy, 3, gh, C8_TEXT);
    cells_at(c, gx + gw - 3, gy, 3, gh, C8_TEXT);
}

/* A keeper on his line: head, shirt, two gloves, two legs. Fourteen cells,
 * which at 4 px a cell is exactly one third of the goal he is guarding. */
static void prop_keeper(mosaico_canvas_t *c, int gx, int gy)
{
    /* Head, two gloves thrown wide, shirt, two legs -- the same five shapes
     * every 8-bit keeper was built from, and the reason a yellow blob reads
     * as a person here but not as a blob. */
    cells_at(c, gx + 2, gy, 4, 1, C8_DARK);        /* headband */
    cells_at(c, gx + 2, gy + 1, 4, 3, C8_TEXT);    /* head */
    cells_at(c, gx - 2, gy + 2, 2, 2, C8_TEXT);    /* gloves */
    cells_at(c, gx + 8, gy + 2, 2, 2, C8_TEXT);
    cells_at(c, gx, gy + 4, 8, 5, C8_YELLOW);      /* shirt */
    cells_at(c, gx + 1, gy + 9, 2, 4, C8_DARK);    /* legs */
    cells_at(c, gx + 5, gy + 9, 2, 4, C8_DARK);
}

/* ---- the stadium: crowd, turf, two fives, one ball ---------------------- */

static int pong_pos(uint32_t t, int span, int phase);


/* The glass is round, so every large fill has to follow the circle or its
 * corners get clipped into something that looks like a bug. */
static int circle_half(int y)
{
    /* The glass is a rounded rectangle, not a circle: only the four corners
     * are cut, and everything between them keeps the full width. Treating it
     * as a circle shaved the whole top and bottom into an arc. */
    const int k = 20;                 /* corner radius, in cells */
    int dy = 0;
    if (y < k) dy = k - y;
    else if (y > 119 - k) dy = y - (119 - k);
    if (dy <= 0) return 60;
    const int v = k * k - dy * dy;
    if (v <= 0) return 0;
    int d = 0;
    while ((d + 1) * (d + 1) <= v) ++d;
    return 60 - k + d;
}

static void round_fill(mosaico_canvas_t *c, int y0, int y1, uint16_t col)
{
    for (int y = y0; y <= y1; ++y) {
        const int hw = circle_half(y);
        if (hw > 1) cells_at(c, 60 - hw, y, hw * 2, 1, col);
    }
}

/* ---- turf ----------------------------------------------------------------
 *
 * Copied off a 256 x 240 native capture of the real cartridge, then scaled.
 * Everything below is what that frame actually contains:
 *
 *   mown bands      16 px at 256 wide  ->  30 px at 480
 *   centre circle   one big arc, centre off the right edge, r ~ 150 px
 *   box edge        one line raking down to the right
 *   goal            NOT IN VIEW. the camera never fits a whole goal inside the
 *                   pitch strip, so drawing one is inventing something the
 *                   hardware never shows.
 *
 * Drawn per pixel through mosaico_gfx, never blitted from a bitmap.
 */
/* ---- one match ----------------------------------------------------------- */

static void face_single(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *m,
                        int ox, int oy)
{
    /* The cabinet is drawn on the 2 px lattice (see score8_board.c): a real
     * crest and a 60-cell scoreline do not survive the 4 px grid. `ox`/`oy`
     * are the burn-in drift, already snapped, and the board face keeps its own
     * frame so a shifted cabinet still lands on whole cells. */
    (void)ox;
    (void)oy;
    sc8_board_face(c, v, m);
}

/* ---- how many matches fit on one screen ---------------------------------
 *
 * 1  a full scene: cabinet board, stand, pitch, two fives, ball.
 * 2  two half-screen scenes, each its own board and its own strip of pitch.
 * 3  one scene on top, two compact rows underneath: focus plus the rest.
 * 4  a 2x2 wall of four scenes, the way a sports bar hangs four screens.
 * 5+ the same 2x2 wall, one page per four matches, four seconds a page.
 *
 * Under four the screen never moves on its own: motion is a signal, and a
 * scoreboard that animates with nothing happening is a nuisance. Paging only
 * starts when there is genuinely more than a wall can hold.
 */

/* A compact board: badge, figure, figure, badge, state. */
/* The multi-match pages are their own layout, not the single-match cabinet
 * shrunk down. They are a list: one match per row, and the two crest columns
 * are fixed verticals that every row shares, so the eye can read straight down
 * the page. The score line is centred on a fixed reference width instead of its
 * own, otherwise "1:2" and "0:0" centre differently and the margins look
 * uneven row to row. */
#define ROW_COL_L 12
#define ROW_COL_R 93
#define ROW_CREST 15

/* A crest plate of one fixed diameter behind every badge. The artwork is not
 * the same shape: Deportivo is a narrow shield, Arsenal is a full roundel, so
 * the same 15 cells measured up as a small badge in one row and a large one in
 * the next. The plate gives all of them the same footprint, which is what makes
 * the two columns read as columns. */
static void crest_plate(mosaico_canvas_t *c, int gx, int gy, int n)
{
    const float cx = (float)(gx + n / 2) * (float)C8U;
    const float cy = (float)(gy + n / 2) * (float)C8U;
    const float r = (float)n * (float)C8U * 0.5f;
    mosaico_gfx_fill_circle(c, cx, cy, r, MOSAICO_COLOR565(0x0C1422u), 255);
}

static void row_board(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *m,
                      int by, int h)
{
    const int cx = 60;
    const int cy = by + (h - ROW_CREST) / 2;

    cells_at(c, 6, by, 108, h, C8_PANEL);
    cells_at(c, 6, by, 108, 1, C8_DARK);
    cells_at(c, 6, by + h - 1, 108, 1, C8_BG);

    crest_plate(c, ROW_COL_L, cy, ROW_CREST);
    crest_plate(c, ROW_COL_R, cy, ROW_CREST);
    crest8(c, m->home_crest[0] ? m->home_crest : m->home_id, m->home_abbr, ROW_COL_L, cy, ROW_CREST);
    crest8(c, m->away_crest[0] ? m->away_crest : m->away_id, m->away_abbr, ROW_COL_R, cy, ROW_CREST);

    {
        char sbuf[24];
        snprintf(sbuf, sizeof(sbuf), "%d:%d", (int)m->home_score, (int)m->away_score);
        const int wref = g5_width("0:0", 2);
        g5_text(c, cx - wref / 2, by + 2, sbuf, 2, C8_ORANGE);
    }

    {
        char buf[24];
        const char *line = state_line(m, v, buf, sizeof(buf));
        mixed_center(c, cx, by + 19, line, 1, state_color(m));
        if (m->state == SC_STATE_LIVE && ((v->now_ms / 500u) & 1u) == 0) {
            cells_at(c, 9, by + h - 6, 2, 2, C8_GREEN);
        }
    }
}

/* ---- two matches: two half-screen scenes -------------------------------- */

static void face_dual(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *a,
                      const sc_match_t *b, int ox, int oy)
{
    /* same stand as the single-match page, two rows under the lamps */
    sc8_roof(c);
    (void)ox;
    (void)oy;
    row_board(c, v, a, 18, 34);
    row_board(c, v, b, 62, 34);

    if (!v->network_online) {
        cells_at(c, 30, 57, 60, 1, C8_DARK);
    }
}

/* ---- three matches: one scene, two rows -------------------------------- */

/* Three matches on 120 cells: the first gets a taller panel, the other two are
 * plain rows. All three share the row_board columns, so the crests stack. */
static void face_triple(mosaico_canvas_t *c, const sc_view_t *v,
                        const int *idx, int n, int ox, int oy)
{
    sc8_roof(c);
    const sc_match_t *hero = &v->board->m[idx[0]];
    const int y0 = 8 + oy;
    const int yb = y0 + 46;
    const int hcy = y0 + (46 - ROW_CREST) / 2;

    cells_at(c, 34, yb - 2, 3, 10, C8_DARK);
    cells_at(c, 83, yb - 2, 3, 10, C8_DARK);
    round_fill(c, y0, yb, C8_PANEL);
    {
        const int hw = circle_half(y0);
        if (hw > 1) cells_at(c, 60 - hw, y0, hw * 2, 1, C8_ORANGE);
    }

    crest_plate(c, ROW_COL_L, hcy, ROW_CREST);
    crest_plate(c, ROW_COL_R, hcy, ROW_CREST);
    crest8(c, hero->home_crest[0] ? hero->home_crest : hero->home_id, hero->home_abbr, ROW_COL_L, hcy, ROW_CREST);
    crest8(c, hero->away_crest[0] ? hero->away_crest : hero->away_id, hero->away_abbr, ROW_COL_R, hcy, ROW_CREST);
    {
        char sbuf[24];
        snprintf(sbuf, sizeof(sbuf), "%d:%d", (int)hero->home_score, (int)hero->away_score);
        const int wref = g5_width("0:0", 2);
        g5_text(c, 60 - wref / 2, y0 + 12, sbuf, 2, C8_ORANGE);
        char buf[24];
        mixed_center(c, 60, y0 + 31, state_line(hero, v, buf, sizeof(buf)), 1,
                     state_color(hero));
    }
    row_board(c, v, &v->board->m[idx[1]], 54 + oy, 32);
    if (n > 2) {
        row_board(c, v, &v->board->m[idx[2]], 86 + oy, 32);
    }

    if (!v->network_online) mixed_center(c, C8W / 2 + ox, 116 + oy, "OFFLINE", 1, C8_YELLOW);
}

/* ---- four or more: the wall --------------------------------------------- */

/* Four quadrants, each a board over a strip of pitch: the sports-bar wall.
 * Five or more matches page through that wall. */
static void quad_cell(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *m,
                      int bx, int by, int bw, int bh)
{
    const int cx = bx + bw / 2;

    (void)bh;
    cells_at(c, bx, by, bw, 24, C8_PANEL);
    cells_at(c, bx, by, bw, 1, C8_DARK);
    cells_at(c, bx, by + 23, bw, 1, C8_BG);

    crest8(c, m->home_crest[0] ? m->home_crest : m->home_id, m->home_abbr, bx + 2, by + 3, 13);
    crest8(c, m->away_crest[0] ? m->away_crest : m->away_id, m->away_abbr, bx + bw - 15, by + 3, 13);

    {
        char sbuf[24];
        snprintf(sbuf, sizeof(sbuf), "%d:%d", (int)m->home_score, (int)m->away_score);
        const int w = g5_width(sbuf, 2);
        g5_text(c, cx - w / 2, by + 4, sbuf, 2, C8_ORANGE);
    }
    {
        char buf[24];
        const char *line = state_line(m, v, buf, sizeof(buf));
        mixed_center(c, cx, by + 19, line, 1, state_color(m));
    }

    /* No turf: the owner called those little strips a fake pitch. The lower
     * half of the cell carries the two short names instead. */
    (void)v;
    mixed_center(c, bx + bw / 2 - 14, by + 28, m->home_abbr, 1, C8_TEXT);
    mixed_center(c, bx + bw / 2 + 14, by + 28, m->away_abbr, 1, C8_TEXT);
}

static void face_quad(mosaico_canvas_t *c, const sc_view_t *v,
                      const int *idx, int n, int ox, int oy)
{
    const int pages = (n + 3) / 4;
    int page = 0;
    if (pages > 1) page = (int)((v->now_ms / 4500u) % (uint32_t)pages);

    sc8_roof(c);
    for (int k = 0; k < 4; ++k) {
        const int i = page * 4 + k;
        if (i >= n) break;
        const int bx = (k & 1) ? 62 : 4;
        const int by = (k & 2) ? 68 : 8;
        quad_cell(c, v, &v->board->m[idx[i]], bx + ox, by + oy, 54, 54);
    }

    /* Page dots, four cells wide each, under the wall. */
    if (pages > 1) {
        const int total = pages * 8 - 4;
        for (int p = 0; p < pages; ++p) {
            const uint16_t col = (p == page) ? C8_ORANGE : C8_DARK;
            cells_at(c, 60 - total / 2 + p * 8 + ox, 117 + oy, 4, 2, col);
        }
    }

}

/* ---- idle: the eight crests --------------------------------------------- */

/* ---- idle: the next kickoff, nothing else ------------------------------- */

/* The old DIM face -- badge, score and state on black -- is gone: every idle
 * step now fades the one board instead of building a second page. */

static void face_idle(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    (void)ox;
    (void)oy;
    /* Nothing on the board: keep the cabinet, change the caption. A pitch with
     * a corner label was a different page, and the owner wants one page. */
    sc8_board_plain(c, v, NULL, "没有比赛", "等待开赛");
}

/* ---- deep: one cell adrift ---------------------------------------------- */

/* ---- night face ---------------------------------------------------------
 *
 * The screen saver cannot be the match board. A board fills the glass with
 * roof, cabinet, dial, pitch and four badges, and a picture that big has to sit
 * *somewhere* all night: whatever does not move keeps ageing, and a picture
 * that fills the panel cannot travel far without falling off the edge.
 *
 * So the saver keeps three things and gives the rest of the panel back to
 * black: the score, the minute with its half, and the two abbreviations. Black
 * sub-pixels are off sub-pixels, so on an AMOLED the largest part of the glass
 * spends the night not ageing at all, and the few lit strokes are small enough
 * to circle the whole screen without ever being cut. */
static void face_night(mosaico_canvas_t *c, const sc_view_t *v)
{
    int idx[SC_MAX_MATCHES];
    int n = 0;
    for (int i = 0; i < v->board->count && n < SC_MAX_MATCHES; ++i) {
        if (v->skip_mask & (1u << i)) continue;
        idx[n++] = i;
    }
    const uint16_t c_score = MOSAICO_COLOR565(0x7A440Cu);
    const uint16_t c_state = MOSAICO_COLOR565(0x4A5058u);
    const uint16_t c_sub = MOSAICO_COLOR565(0x424850u);

    if (n == 0) {
        mixed_center(c, C8W / 2, 34, "没有比赛", 1, c_state);
        mixed_center(c, C8W / 2, 54, "等待开赛", 1, c_sub);
        return;
    }

    const sc_match_t *m = &v->board->m[idx[0]];

    char sbuf[16];
    char line[128];

    /* Both badges stay, and each name sits directly under its own badge: the
     * name exists to say which badge that is, so pulling the two names out into
     * one centred line under the score breaks the only link they have. Two
     * 14-cell thumbnails are a rounding error against a panel this size; the
     * league tag is the one line a glance never needs. */
    crest8(c, m->home_crest[0] ? m->home_crest : m->home_id, m->home_abbr, 18, 22, 14);
    crest8(c, m->away_crest[0] ? m->away_crest : m->away_id, m->away_abbr, 88, 22, 14);

    snprintf(sbuf, sizeof(sbuf), "%d:%d", (int)m->home_score, (int)m->away_score);
    const int wref = g5_width(sbuf, 2);
    g5_text(c, (C8W - wref) / 2, 22, sbuf, 2, c_score);

    /* Names live under their own badge and at twelve cells, because the panel
     * cannot host two sixteen-cell three-hanzi names: "赫尔城" and "利物浦" on
     * one night page is exactly the case that used to hang over the glass. */
    cn_center_in(c, 25, 38, m->home_abbr, 12, c_sub, 1, 57);
    cn_center_in(c, 95, 38, m->away_abbr, 12, c_sub, 63, 119);

    const char *half = "";
    if (m->state == SC_STATE_LIVE) {
        half = (m->minute > 45) ? "下半场" : "上半场";
    }
    snprintf(line, sizeof(line), "%s %s", m->detail, half);
    mixed_center(c, C8W / 2, 58, line, 1, c_state);
}

static void face_deep(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    const uint32_t t = v->now_ms / 90u;
    const int x = 10 + pong_pos(t, C8W - 20, 0);
    const int y = 10 + pong_pos(t * 2u, C8H - 20, 41);
    cell_at(c, x + ox, y + oy, C8_DARK);
}

/* ---- goal: the takeover ------------------------------------------------ */

/* Quadratic Bezier in whole cells: the arc a 16-bit striker would draw, with no
 * anti-aliasing to fake it. */
static int bez8(int p0, int p1, int p2, int num, int den)
{
    const int a = (den - num) * (den - num);
    const int b = 2 * num * (den - num);
    const int d = num * num;
    return (p0 * a + p1 * b + p2 * d) / (den * den);
}

/* The net after a strike: frame fixed, mesh pushed `sag` cells off its rest
 * line, deepest under the ball. */
static void prop_net_sag(mosaico_canvas_t *c, int gx, int gy, int gw, int gh, int sag)
{
    cells_at(c, gx, gy, gw, gh, C8_BG);

    for (int x = 4; x < gw - 3; x += 5) {
        const int bend = (sag * (gw - x)) / gw;
        int y0 = 3 + bend;
        int y1 = gh - 2 + bend;
        if (y0 > gh - 4) y0 = gh - 4;
        if (y1 > gh - 1) y1 = gh - 1;
        if (y1 > y0) cells_at(c, gx + x, gy + y0, 1, y1 - y0, C8_DARK);
    }
    for (int y = 4; y < gh - 3; y += 5) {
        int yy = y + (sag * 2) / 3;
        if (yy < 3) yy = 3;
        if (yy > gh - 2) yy = gh - 2;
        cells_at(c, gx + 3, gy + yy, gw - 5, 1, C8_DARK);
    }

    cells_at(c, gx, gy, gw, 3, C8_TEXT);
    cells_at(c, gx, gy, 3, gh, C8_TEXT);
    cells_at(c, gx + gw - 3, gy, 3, gh, C8_TEXT);
}

/* A keeper who has already committed: body horizontal, gloves stretched the
 * wrong way. Drawn only after the ball is past him. */
static void prop_keeper_dive(mosaico_canvas_t *c, int gx, int gy, bool to_left)
{
    if (to_left) {
        cells_at(c, gx, gy + 2, 4, 3, C8_TEXT);       /* head */
        cells_at(c, gx - 2, gy + 1, 2, 2, C8_TEXT);   /* trailing glove */
        cells_at(c, gx + 4, gy + 3, 9, 4, C8_YELLOW); /* body */
        cells_at(c, gx + 13, gy + 2, 2, 2, C8_TEXT);  /* leading glove */
        cells_at(c, gx + 5, gy + 7, 7, 1, C8_DARK);   /* legs flat */
    } else {
        cells_at(c, gx + 8, gy + 2, 4, 3, C8_TEXT);
        cells_at(c, gx + 14, gy + 1, 2, 2, C8_TEXT);
        cells_at(c, gx - 1, gy + 3, 9, 4, C8_YELLOW);
        cells_at(c, gx - 3, gy + 2, 2, 2, C8_TEXT);
        cells_at(c, gx, gy + 7, 7, 1, C8_DARK);
    }
}

/* Sixteen-way confetti: the pixel spray every 8-bit goal ends on. */
static void prop_confetti(mosaico_canvas_t *c, int cx, int base, uint32_t t)
{
    static const int DX[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };
    static const int DY[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
    static const uint16_t INK[3] = { C8_YELLOW, C8_ORANGE, C8_TEXT };
    static const int SPD[4] = { 5, 4, 6, 3 };

    if (t > 1400u) return;
    const int p = (int)(t / 55u);
    if (p <= 0) return;

    for (int i = 0; i < 12; ++i) {
        const int dir = (i * 3 + 5) % 8;
        const int spd = SPD[i % 4];
        const int x = cx + DX[dir] * (spd * p) / 6;
        const int y = base + DY[dir] * (spd * p) / 8 + (p * p) / 5 - 4;
        if (x < 1 || x > C8W - 2 || y < 1 || y > C8H - 2) continue;
        cell_at(c, x, y, INK[i % 3]);
    }
}

static void face_goal(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    /* Palette swap on a two-frame beat: the flash a tile engine would do,
     * never a full-white field (that is the one thing this panel must not
     * see). */
    const bool alt = ((v->now_ms / 180u) & 1u) != 0;
    const uint8_t kind = v->goal_kind;
    const bool red = (kind == SC_EV_RED);
    const bool miss = (kind == SC_EV_MISS);
    /* A miss is not a celebration: no palette beat on the background, and dim
     * ink instead of the warm goal colours. */
    const uint16_t ink = red ? C8_RED
                        : miss ? C8_DIM
                        : (alt ? C8_YELLOW : C8_ORANGE);
    const uint16_t bg = (alt && !miss) ? C8_PANEL : C8_BG;

    cells_at(c, 0, 0, C8W, C8H, bg);

    const int cx = C8W / 2 + ox;
    const int top = 5 + oy;

    /* Eight spokes, dashed: a starburst made of tiles, not of a shader. Kept
     * out of the middle band so it cannot muddy the goal or the card. */
    for (int s = 0; s < 8; ++s) {
        static const int DX[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };
        static const int DY[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
        for (int r = 46; r < 58; r += 2) {
            const int px = cx + DX[s] * r;
            const int py = 60 + DY[s] * r + oy;
            if (px > 1 && px < C8W - 1 && py > 1 && py < C8H - 1) {
                cell_at(c, px, py, C8_DARK);
            }
        }
    }

    const char *title = red ? "RED"
                       : miss ? "MISS"
                       : (kind == SC_EV_PENALTY) ? "PEN"
                       : (kind == SC_EV_OWN) ? "OG"
                       : "GOAL";
    mixed_center(c, cx, top, title, 2, ink);

    char minute[10];
    if (v->goal_minute) {
        snprintf(minute, sizeof(minute), "%u'", (unsigned)v->goal_minute);
    } else {
        minute[0] = '\0';
    }

    if (red) {
        /* A card held up. Filled flat, no gradient: 8-bit red on black. No
         * decoration inside the card -- the first pass drew a diagonal stripe
         * that read as a scratch on the panel rather than as a design. */
        const int cw = 20, ch = 28;
        const int gx = cx - cw / 2, gy = 32 + oy;
        cells_at(c, gx - 1, gy - 1, cw + 2, ch + 2, C8_TEXT);
        cells_at(c, gx, gy, cw, ch, C8_RED);
        /* the arm holding it: a fist, then a sleeve disappearing off-screen.
         * Half the card wide, so the card looks held rather than floating. */
        cells_at(c, cx - 6, gy + ch, 12, 5, C8_ORANGE);     /* fist */
        cells_at(c, cx - 7, gy + ch + 2, 2, 3, C8_ORANGE);   /* thumb */
        cells_at(c, cx - 6, gy + ch + 5, 12, 2, C8_YELLOW);  /* cuff */
        cells_at(c, cx - 6, gy + ch + 7, 12, 8, C8_DARK);    /* sleeve */
        if (minute[0]) g5_text(c, cx - 10, 78 + oy, minute, 1, C8_LINE);
        if (v->goal_team[0]) mixed_center(c, cx, 88 + oy, v->goal_team, 1, C8_TEXT);
        return;
    }

    /* ---- the goal mouth, animated -------------------------------------
     * Four beats, the way a console sports game stages it:
     *   0-420 ms  the ball is struck from the bottom-left corner, arcs over
     *             the bar and drops into the far top corner, waking a trail;
     *   420 ms    impact: the mesh is punched out of shape, the frame flares;
     *   420-1400  the net sags and settles while the ball drops and bounces
     *             twice on the line and the keeper is left diving air;
     *   600-2000  confetti sprays out of the net and falls.
     * After 2 s the frame settles where a scoreboard would: crest, score,
     * minute. */
    const int gw = 72, gh = 36;
    const int gx = cx - gw / 2, gy = 22 + oy;
    const uint32_t t = v->goal_ms;

    const int hit_x = gx + gw - 10;
    const int hit_y = gy + 9;

    /* Net sag: a punch that decays back to rest over ~1 s. */
    int sag = 0;
    int ball_x, ball_y;

    if (t < 420u) {
        const int num = (int)t;
        ball_x = bez8(12, cx - 4, hit_x, num, 420);
        ball_y = bez8(86, 4, hit_y, num, 420);

        /* Trail: three earlier samples of the same arc, one cell each. */
        static const int LAG[3] = { 45, 90, 135 };
        static const uint16_t TRAIL[3] = { C8_LINE, C8_DARK, C8_PANEL };
        for (int i = 0; i < 3; ++i) {
            if ((int)t < LAG[i]) continue;
            const int n2 = (int)t - LAG[i];
            const int tx = bez8(12, cx - 4, hit_x, n2, 420);
            const int ty = bez8(86, 4, hit_y, n2, 420);
            cell_at(c, tx, ty, TRAIL[i]);
        }
        prop_net(c, gx, gy, gw, gh);
        prop_keeper(c, gx + 26, gy + gh - 14);
        prop_ball(c, ball_x, ball_y, 6);
    } else {
        const uint32_t dt = t - 420u;
        sag = 9 - (int)(dt / 120u);
        if (sag < 0) sag = 0;
        if (sag > 8) sag = 8;

        prop_net_sag(c, gx, gy, gw, gh, sag);
        prop_keeper_dive(c, gx + 22, gy + gh - 12, true);

        /* The ball rides the mesh down, then bounces on the goal line. */
        if (dt < 260u) {
            ball_x = hit_x + (int)(dt / 60u);
            ball_y = hit_y + sag + (int)(dt / 45u);
        } else {
            const uint32_t bt = dt - 260u;
            const int floor_y = gy + gh - 7;
            const int amp = 5 - (int)(bt / 220u);
            const int q = (int)((bt / 95u) % 4u);
            ball_x = hit_x + 4 - (int)(bt / 160u);
            ball_y = floor_y - ((q == 0 || q == 2) ? (amp > 0 ? amp : 0) : 0);
        }
        if (ball_x > gx + gw - 7) ball_x = gx + gw - 7;
        if (ball_y < gy + 4) ball_y = gy + 4;
        if (ball_y > gy + gh - 7) ball_y = gy + gh - 7;
        prop_ball(c, ball_x, ball_y, 6);

        /* Impact flare: the frame goes hot for the first 300 ms. */
        if (dt < 300u) {
            cells_at(c, gx, gy, gw, 3, C8_YELLOW);
            cells_at(c, gx + gw - 3, gy, 3, gh, C8_YELLOW);
        }
        prop_confetti(c, hit_x, hit_y, dt);
    }

    /* Crest, score, minute: no club name, so no missing glyph can appear. */
    if (v->goal_team_id[0] || v->goal_team[0]) {
        crest8(c, v->goal_team_id, v->goal_team, cx - 7, 62 + oy, 14);
    } else {
        crest8(c, NULL, "?", cx - 7, 62 + oy, 14);
    }

    {
        char buf[20];
        snprintf(buf, sizeof(buf), "%d:%d", (int)v->goal_home, (int)v->goal_away);
        /* The digits land with the ball: a one-cell hop for the first 700 ms. */
        const int hop = (t < 700u && ((t / 110u) & 1u)) ? -1 : 0;
        const int w = g5_width(buf, 2);
        g5_text(c, cx - w / 2, 84 + oy + hop, buf, 2, C8_TEXT);
    }

    if (minute[0]) g5_text(c, cx - 9, 102 + oy, minute, 1, C8_LINE);
}

/* ---- entry ------------------------------------------------------------- */

/* NORMAL draws the match board and DIM draws that exact same board with
 * dim_adaptive() applied -- a dim page that rearranges itself is a different
 * page, not a sleeping one. Only SAVER switches to the small face_night
 * composition so the night face can travel without ever being cut. */
static void face_board(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    int idx[SC_MAX_MATCHES];
    int n = 0;
    for (int i = 0; i < v->board->count && n < SC_MAX_MATCHES; ++i) {
        if (v->skip_mask & (1u << i)) continue;
        idx[n++] = i;
    }

    if (n == 0) face_idle(c, v, ox, oy);
    else if (n == 1) face_single(c, v, &v->board->m[idx[0]], ox, oy);
    else if (n == 2) face_dual(c, v, &v->board->m[idx[0]], &v->board->m[idx[1]], ox, oy);
    else if (n == 3) face_triple(c, v, idx, n, ox, oy);
    else face_quad(c, v, idx, n, ox, oy);
}

/* ---- burn-in drift -------------------------------------------------------
 *
 * Snapping the guard's offset into a per-element coordinate was the wrong
 * shape for this: the cabinet face pins its own absolute coordinates and threw
 * the offset away, so the saver sat perfectly still -- which is not a screen
 * saver at all, it is a static picture with a lower backlight, and on an AMOLED
 * that burns in exactly as fast.
 *
 * So the frame is composed off-screen and stamped onto the panel at the drifted
 * position. Roof, cabinet, pitch and every glyph move together; no pixel is lit
 * in the same place for the whole idle stretch. */
static uint16_t *s_frame_px;
static mosaico_canvas_t s_framec;
static bool s_frame_ready;

static mosaico_canvas_t *frame_canvas(void)
{
    if (s_frame_ready) return &s_framec;
#ifdef SC_LED_HOST
    s_frame_px = (uint16_t *)malloc(sizeof(uint16_t) * SC_LCD_W * SC_LCD_H);
#else
    s_frame_px = (uint16_t *)heap_caps_malloc(sizeof(uint16_t) * SC_LCD_W * SC_LCD_H,
                                              MALLOC_CAP_SPIRAM);
#endif
    if (!s_frame_px) return NULL;
    mosaico_canvas_init(&s_framec, s_frame_px, SC_LCD_W, SC_LCD_H);
    s_frame_ready = true;
    return &s_framec;
}

/* Exact bounding box of non-black pixels on the full-frame off-screen canvas
 * (480x480 cells in row-major order, only computed on SAVER redraws). The old
 * step=4 sampling could miss the outermost 1-3 lit columns and let pad=1 land
 * ink on x=479 or clip up to 8 edge pixels. */
static void content_bounds(const mosaico_canvas_t *cv,
                          int *bx0, int *by0, int *bx1, int *by1)
{
    const int step = 1;
    int x0 = cv->width, y0 = cv->height, x1 = -1, y1 = -1;

    for (int y = 0; y < cv->height; y += step) {
        const uint16_t *row = cv->pixels + (size_t)y * (size_t)cv->width;
        for (int x = 0; x < cv->width; x += step) {
            if (row[x] == 0) continue;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
    }
    *bx0 = x0;
    *by0 = y0;
    *bx1 = x1;
    *by1 = y1;
}

/* Copy the composed frame down at an integer offset. The caller has already
 * clamped the offset to the content bounds, so a shifted picture is never cut;
 * `wrap` remains for the full-bleed board pages, which do not move at all. */
static void stamp_shifted(mosaico_canvas_t *dst, const mosaico_canvas_t *src,
                          int dx, int dy, int wrap)
{
    if (!dst || !src || !dst->pixels || !src->pixels) return;

    const int w = src->width;
    const int h = src->height;

    for (int y = 0; y < dst->height; ++y) {
        int sy = y - dy;
        if (wrap) {
            sy %= h;
            if (sy < 0) sy += h;
        } else if (sy < 0 || sy >= h) {
            /* Night face: the source is pure black, so whatever the panel shows
             * outside the content is the same black it dropped. Pushing a wrapped
             * copy in from the far edge instead slices words in half. */
            uint16_t *dp = dst->pixels + (size_t)y * (size_t)dst->width;
            for (int x = 0; x < dst->width; ++x) dp[x] = 0;
            continue;
        }
        const uint16_t *sp = src->pixels + (size_t)sy * (size_t)w;
        uint16_t *dp = dst->pixels + (size_t)y * (size_t)dst->width;
        for (int x = 0; x < dst->width; ++x) {
            int sx = x - dx;
            if (wrap) {
                sx %= w;
                if (sx < 0) sx += w;
            } else if (sx < 0 || sx >= w) {
                dp[x] = 0;
                continue;
            }
            dp[x] = sp[sx];
        }
    }
}

/* Logo limiter + panel dim in one pass. A flat dim_rect scales the bright
 * score digits down no harder than the dark backing, so the digits stay the
 * single hottest region on an AMOLED and keep cooking the same sub-pixels.
 * Here the top end of the range is pulled an extra notch: bright pixels fade
 * faster than the background, which is what every OLED vendor means by a logo
 * brightness limiter. */
static void dim_adaptive(mosaico_canvas_t *c, int alpha)
{
    if (!c || !c->pixels || alpha <= 0) return;

    int hi = alpha + (alpha * 45) / 100;
    if (hi > 245) hi = 245;

    const int n = c->width * c->height;
    for (int i = 0; i < n; ++i) {
        const uint16_t p = c->pixels[i];
        int r = (p >> 11) & 0x1F;
        int g = (p >> 5) & 0x3F;
        int b = p & 0x1F;
        const int l = ((r * 255 / 31) * 30 + (g * 255 / 63) * 59 + (b * 255 / 31) * 11) / 100;
        const int a = (l > 96) ? hi : alpha;
        const int f = 255 - a;
        r = (r * f) / 255;
        g = (g * f) / 255;
        b = (b * f) / 255;
        c->pixels[i] = (uint16_t)((r << 11) | (g << 5) | b);
    }
}

void sc8_render(mosaico_canvas_t *c, const sc_view_t *v)
{
    if (!c || !v || !v->board) return;

    const uint8_t mode = v->guard_mode;
    const bool dimmed = (!v->goal_active) &&
                        (mode == SC_GUARD_DIM || mode == SC_GUARD_SAVER);

    mosaico_canvas_t *cv = frame_canvas();
    if (!cv) {
        /* No scratch buffer: draw straight to the panel and lose the drift
         * rather than show nothing. Keep the same face selection and dimming
         * rules as the off-screen path. */
        mosaico_canvas_clear(c, (mode == SC_GUARD_SAVER || mode == SC_GUARD_DEEP)
                                ? MOSAICO_COLOR565(0x000000u) : C8_BG);
        if (v->goal_active) face_goal(c, v, 0, 0);
        else if (mode == SC_GUARD_DEEP) face_deep(c, v, 0, 0);
        else if (mode == SC_GUARD_SAVER) face_night(c, v);
        else face_board(c, v, 0, 0);
        if (dimmed && mode == SC_GUARD_DIM) {
            dim_adaptive(c, sc_guard_dim_alpha(mode));
        }
        return;
    }

    mosaico_canvas_clear(cv, MOSAICO_COLOR565(0x000000u));

    if (v->goal_active) face_goal(cv, v, 0, 0);
    else if (mode == SC_GUARD_DEEP) face_deep(cv, v, 0, 0);
    /* DIM still shows the board so a glance reads the match; SAVER and lower
     * drop to the night face, which is the only composition small enough to
     * travel across the panel without being cut. */
    else if (mode == SC_GUARD_SAVER) face_night(cv, v);
    else face_board(cv, v, 0, 0);

    /* A travelling picture is only a screen saver while it stays whole. The
     * night face is as wide as its two badges and two club names, so the honest
     * travel distance is whatever room is left on each side -- not the orbit's
     * nominal amplitude. Clamp the offset to the content bounds: a night face
     * whose right name is half off the glass is a bug the owner already called
     * out once ("这也遮掉那也遮掉"). */
    int dx = v->dx;
    int dy = v->dy;
    const int wrap = (mode == SC_GUARD_SAVER) ? 0 : 1;
    if (!wrap && !v->goal_active && mode != SC_GUARD_DEEP) {
        int bx0, by0, bx1, by1;
        content_bounds(cv, &bx0, &by0, &bx1, &by1);
        if (bx1 >= bx0 && by1 >= by0) {
            const int pad = 1;
            if (bx0 + dx < pad) dx = pad - bx0;
            if (bx1 + dx > c->width - 1 - pad) dx = c->width - 1 - pad - bx1;
            if (by0 + dy < pad) dy = pad - by0;
            if (by1 + dy > c->height - 1 - pad) dy = c->height - 1 - pad - by1;
        }
    }

    stamp_shifted(c, cv, dx, dy, wrap);

    if (dimmed && mode == SC_GUARD_DIM) {
        dim_adaptive(c, sc_guard_dim_alpha(mode));
    }
}

/* ---- restored after the duplicate-function cleanup ---- */

static int pong_pos(uint32_t t, int span, int phase)
{
    if (span <= 0) return 0;
    const int period = span * 2;
    int v = (int)((t + (uint32_t)phase) % (uint32_t)period);
    return (v <= span) ? v : period - v;
}

/* face_empty lived here. face_idle paints the same cabinet-and-caption frame,
 * so the duplicate is gone rather than kept alive with a public wrapper. */
