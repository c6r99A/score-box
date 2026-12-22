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
/* the pitch is drawn, not blitted: see prop_match_pitch */
#include "score8_cn_font.h"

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
    ['0']  = "01110" "10001" "10011" "10101" "11001" "10001" "01110",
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
    if (!src) {
        box_at(c, gx, gy, n, n, 1, C8_DARK);
        if (abbr && (unsigned char)abbr[0] < 0x80 && abbr[0]) {
            char lc[2] = { abbr[0], '\0' };
            g5_text(c, gx + (n - 6) / 2, gy + n / 2 - 3, lc, 1, C8_DIM);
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

static const int CIR16[16][2] = {
    { 16, 0 }, { 15, 6 }, { 11, 11 }, { 6, 15 },
    { 0, 16 }, { -6, 15 }, { -11, 11 }, { -15, 6 },
    { -16, 0 }, { -15, -6 }, { -11, -11 }, { -6, -15 },
    { 0, -16 }, { 6, -15 }, { 11, -11 }, { 15, -6 },
};

static void ring8(mosaico_canvas_t *c, int cx, int cy, int r, uint16_t col)
{
    for (int i = 0; i < 16; ++i) {
        const int j = (i + 1) & 15;
        const int x0 = cx + CIR16[i][0] * r / 16;
        const int y0 = cy + CIR16[i][1] * r / 16;
        const int x1 = cx + CIR16[j][0] * r / 16;
        const int y1 = cy + CIR16[j][1] * r / 16;
        cell_at(c, x0, y0, col);
        cell_at(c, (x0 + x1) / 2, (y0 + y1) / 2, col);
    }
}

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

static void round_rows(mosaico_canvas_t *c, int y0, int y1, int band,
                       uint16_t a, uint16_t b)
{
    for (int y = y0; y <= y1; ++y) {
        const int hw = circle_half(y);
        if (hw > 1) {
            cells_at(c, 60 - hw, y, hw * 2, 1,
                     (((y - y0) / band) & 1) ? b : a);
        }
    }
}

/* A stand of spectators behind the goal: three greys of heads, two rows deep,
 * re-seeded every few seconds so the crowd is never a still image. */
static void prop_stand(mosaico_canvas_t *c, const sc_view_t *v, int y0)
{
    round_fill(c, y0, y0 + 7, C8_PANEL);

    const uint32_t seed = v->now_ms / 2500u;
    for (int x = 4; x < 116; x += 3) {
        const int hw = circle_half(y0 + 3) - 3;
        if (x < 60 - hw || x > 60 + hw) continue;
        for (int k = 0; k < 2; ++k) {
            const uint32_t h = (uint32_t)(x * 7 + k * 31) + seed * 13u;
            const uint16_t ink = (h % 3u == 0) ? C8_LINE
                               : (h % 3u == 1) ? C8_DIM : C8_DARK;
            cells_at(c, x + (int)(h % 2u), y0 + 2 + k * 2, 2, 1, ink);
        }
    }
}

/* A goal mouth seen from the side of the pitch: thick white frame, a dark green
 * mouth, two strands of net. Earlier passes tiled it with a fine mesh, which
 * read as a window frame; a goal needs empty air inside it. */
/* The trick used by every playable sprite football: you do not model the net
 * as a solid. You stand a lit net face on the goal line and run two short white
 * diagonals from its corners back to the line. Those two lines are the whole
 * illusion of depth -- with them the goal is a box on the grass, without them
 * it is a picture of a window stuck on the turf. */
static void px_line(mosaico_canvas_t *c, int x0, int y0, int x1, int y1,
                    uint16_t col)
{
    const int dx = x1 - x0, dy = y1 - y0;
    int n = (dx < 0 ? -dx : dx);
    if ((dy < 0 ? -dy : dy) > n) n = (dy < 0 ? -dy : dy);
    if (n == 0) {
        cell_at(c, x0, y0, col);
        return;
    }
    for (int i = 0; i <= n; ++i) {
        cell_at(c, x0 + (dx * i) / n, y0 + (dy * i) / n, col);
    }
}

/* One goal, built like the arcade cabinets did: a lit net face stood on the
 * goal line, the dark side wall of the box showing behind it, and two white
 * rails raking back from the frame to the line. Fine mesh: two cells. */
/* The goal, drawn the way the arcade draws it: one tall box standing on the
 * goal line, mouth facing the middle, the dark inside of the box showing
 * behind the frame, a white crossbar through the middle, and fine white mesh
 * over the lit green. Tall and narrow -- twice as tall as it is wide. */
/* The goal exactly as the reference builds it: not one frame but two net
 * panels stacked with a narrow seam, white frame round each, fine white mesh
 * over lit green inside, and a dark side wall on the mouth side so the box has
 * thickness. The whole thing stands on the goal line, mouth to the middle. */
/* The reference goal, measured off the screenshot: each panel is a
 * parallelogram, not a rectangle. Its far edge sits a couple of cells higher
 * than the near edge, and both the vertical and horizontal mesh lines run along
 * that slant, so the net reads as a box seen from above-left. Frame is 2 cells.
 * slant is how far the far edge is lifted (negative lifts up-right). */
/* Measured off the reference at 4 px per cell: frame 1 cell (the shot has
 * 4 px), mesh pitch 2 cells (8 px), panel 14 cells tall, and the far edge
 * lifted 3 cells so the net runs as a parallelogram. */
/* Measured off the reference by slicing the goal area on a 4 px grid: it is
 * not two aligned panels. The far (upper) panel starts 5 cells off the goal
 * line, the near (lower) panel only 1 cell, so the box is skewed toward the
 * touchline as it comes at you. Frame 1 cell, mesh pitch 2 cells. */
/* At 4 px per cell the reference net cannot be drawn as a mesh - a mesh here
 * becomes a white grid and reads as a window. Downsampled to our own density
 * the reference goal is a pale slab with a white frame, a seam across the
 * middle, a horizontal weave, and the near panel shifted toward the touchline.
 * That is what this draws: 13 cells wide, 33 tall, standing 7 cells inside the
 * goal line so the grass shows behind it. */

/* One box, not two panels. Measured off the reference against the pitch:
 * 19% of pitch width, 48% of pitch height, standing 8 cells inside the goal
 * line, near panel one cell closer to the touchline than the far one, whole
 * box tipped one cell. Outline runs the full height with a single fold across
 * the middle; inside is pale net green with a white weave on a 3 cell pitch. */
/* Measured off the reference against the pitch: goal 14 cells wide, 34 cells
 * tall (1:2.39, the reference is 90:215 over 720x450), standing 8 cells inside
 * the goal line so grass shows behind it, near panel one cell nearer the
 * touchline, whole box tipped one cell. One outline runs the full height with a
 * single fold across the middle; net is pale green with a white weave, 2 cell
 * pitch. */

/* Traced from the reference at our own density. The reference goal downsamples
 * to a white frame around a pale green slab with faint weave - the mesh itself
 * cannot survive 4 px cells, so drawing mesh lines is what made it read as a
 * window. This draws the slab: pale green field, one lighter weave row every
 * four, white frame running the full height, one fold across the middle, near
 * panel flush with the line. 15 cells wide, 35 tall. */

/* The 8-bit way: the goal is a chunk of bitmap, not something the code builds.
 * goal_blit.h holds the reference screenshot's goal cropped, scaled to its real
 * size on this panel and quantised to RGB565 - every pixel came from the image.
 * All this does is blit it, one run of equal pixels at a time. */
/* ---------- the goal ----------
 * Drawn, not pasted. Each goal is a box: the net is pushed back over the byline
 * and the mouth is pulled toward it a shade wider, a waist bar joins the two, the
 * thickness steps out on the out-of-play side, and a kick plate runs along the
 * bottom. Frame four device pixels, mesh lines one, mesh pitch eight - the
 * density the reference net has once it is scaled down to this glass. */

static uint16_t grass_px(int py, int gy0)
{
    return ((((py >> 2) - gy0) / 6) & 1) ? C8_FIELD2 : C8_FIELD;
}
static void net_face(mosaico_canvas_t *c, int fx, int fy, int fw, int fh)
{
    /* Cord strung in a hollow frame. The squares stay open so the grass shows
     * through - that is what separates a goal net from a white panel. */
    const int M = 7, T = 6;

    for (int i = T + M; i < fh - T; i += M)
        mosaico_gfx_fill_rect(c, fx + T, fy + i, fw - 2 * T, 1, C8_NETL);
    for (int i = T + M; i < fw - T; i += M)
        mosaico_gfx_fill_rect(c, fx + i, fy + T, 1, fh - 2 * T, C8_NETL);

    mosaico_gfx_fill_rect(c, fx, fy, fw, T, C8_TEXT);
    mosaico_gfx_fill_rect(c, fx, fy + fh - T, fw, T, C8_TEXT);
    mosaico_gfx_fill_rect(c, fx, fy, T, fh, C8_TEXT);
    mosaico_gfx_fill_rect(c, fx + fw - T, fy, T, fh, C8_TEXT);

    mosaico_gfx_fill_rect(c, fx, fy + T, fw, 2, C8_SHADE);
    mosaico_gfx_fill_rect(c, fx + fw - 2, fy, 2, fh, C8_SHADE);

    mosaico_gfx_fill_rect(c, fx - 1, fy - 1, fw + 2, 1, C8_BLACK);
    mosaico_gfx_fill_rect(c, fx - 1, fy + fh, fw + 2, 1, C8_BLACK);
    mosaico_gfx_fill_rect(c, fx - 1, fy, 1, fh, C8_BLACK);
    mosaico_gfx_fill_rect(c, fx + fw, fy, 1, fh, C8_BLACK);
}
static void prop_player8(mosaico_canvas_t *c, int cx, int cy, uint16_t kit)
{
    const int x = cx, y = cy;
    for (int q = 0; q < 8; q++) cell_at(c, x + q, y + 19, C8_SHADOW);
    for (int r = 1; r < 7; r++)
        for (int q = 1; q < 7; q++) cell_at(c, x + q, y + r, C8_SKIN);
    cell_at(c, x + 2, y + 2, C8_DARK);
    cell_at(c, x + 5, y + 2, C8_DARK);
    for (int r = 6; r < 14; r++)
        for (int q = 0; q < 8; q++) cell_at(c, x + q, y + r, kit);
    for (int r = 7; r < 13; r++) {
        cell_at(c, x - 1, y + r, C8_SKIN);
        cell_at(c, x + 8, y + r, C8_SKIN);
    }
    for (int r = 14; r < 19; r++) {
        for (int q = 0; q < 3; q++) cell_at(c, x + q, y + r, kit);
        for (int q = 5; q < 8; q++) cell_at(c, x + q, y + r, kit);
    }
    for (int q = 0; q < 3; q++) {
        cell_at(c, x + q, y + 19, C8_DARK);
        cell_at(c, x + 5 + q, y + 19, C8_DARK);
    }
}

static void goal_face(mosaico_canvas_t *c, int x, int y, int w, int h, int thick)
{
    /* Thick white frame, square mesh inside, stepped skirt down the right edge.
     * Measured off the reference at tile resolution. */
    for (int r = 0; r < h; r++) {
        for (int q = 0; q < w; q++) {
            const int border = (q < 2 || q >= w - 2 || r < 2 || r >= h - 2);
            const int inside = (q >= 2 && q < w - 2 && r >= 2 && r < h - 2);
            const int mesh = inside && (((q - 2) % 3) == 0 || ((r - 2) % 3) == 0);
            if (border || mesh) cell_at(c, x + q, y + r, C8_TEXT);
        }
    }
    for (int r = 0; r < h; r += 3) {
        const int d = 1 + (r * thick) / h;
        const int rr_max = (r + 3 <= h) ? 3 : (h - r);
        for (int rr = 0; rr < rr_max; rr++) {
            cell_at(c, x + w - 1 + d, y + r + rr,
                    (d >= thick) ? C8_BLACK : C8_SHADE);
        }
    }
}




/* ---- trapezoid pitch, exactly the shape measured off the reference ----
 * far edge 20..78 at row 29, near edge 13..85 at row 101. Every mark is placed
 * in pitch space (u across, v along) and projected, so the touchlines converge
 * the way they do in the captured frame instead of running dead vertical. */
#define PN_T  29
#define PN_B  101
#define PN_TL 20.0f
#define PN_TR 78.0f
#define PN_BL 13.0f
#define PN_BR 85.0f

static void pn_pt(mosaico_canvas_t *c, float u, float v, uint16_t col)
{
    const float xl = PN_TL + (PN_BL - PN_TL) * v;
    const float xr = PN_TR + (PN_BR - PN_TR) * v;
    const int x = (int)(xl + (xr - xl) * u + 0.5f);
    const int y = (int)(PN_T + (PN_B - PN_T) * v + 0.5f);
    cell_at(c, x, y, col);
}

static void pn_line(mosaico_canvas_t *c, float u0, float v0, float u1, float v1,
                    uint16_t col)
{
    for (int i = 0; i <= 200; ++i) {
        const float t = (float)i / 200.0f;
        pn_pt(c, u0 + (u1 - u0) * t, v0 + (v1 - v0) * t, col);
    }
}

static void prop_goal_box(mosaico_canvas_t *c, int xline, int y0, int y1)
{
    /* A box standing beyond the byline: front face, top face, right-hand wall. */
    const int fx0 = 86, fx1 = 100, fy0 = 67, fy1 = 109;
    const int D = 6;

    for (int y = fy0; y <= fy1; ++y) {
        for (int x = fx0; x <= fx1; ++x) {
            const int edge = (x == fx0 || x == fx1 || y == fy0 || y == fy1);
            const int mesh = (((x - fx0) % 3) == 0) && (((y - fy0) % 3) == 0);
            if (edge || mesh) cell_at(c, x, y, edge ? C8_TEXT : C8_SHADE);
        }
    }
    for (int k = 0; k <= D; ++k) {
        for (int x = fx0; x <= fx1; ++x) {
            const int edge = (k == 0 || k == D || x == fx0 || x == fx1);
            const int mesh = ((k & 1) == 0) && (((x - fx0) % 3) == 0);
            if (edge || mesh)
                cell_at(c, x + k, fy0 - k, edge ? C8_TEXT : C8_SHADE);
        }
    }
    for (int k = 0; k <= D; ++k) {
        for (int y = fy0; y <= fy1 - k; ++y) {
            const int edge = (k == 0 || k == D || y == fy0);
            const int mesh = ((k & 1) == 0) && (((y - fy0) % 3) == 0);
            if (edge || mesh) cell_at(c, fx1 + k, y - k, C8_SHADE);
        }
    }
    (void)xline; (void)y0; (void)y1;
}

static void pline(mosaico_canvas_t *c, int x0, int y0, int x1, int y1, uint16_t col)
{
    const int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    const int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    const int sx = x0 < x1 ? 1 : -1;
    const int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        cell_at(c, x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

/* One goal: a white frame, a net of dots inside, a wall of depth down the
 * right, and -- only on the upper one -- the roof face that makes the whole
 * thing read as a box standing on the turf instead of a pasted rectangle. */
static void goal_box(mosaico_canvas_t *c, int x0, int x1, int yt, int yb,
                     int depth, bool with_roof)
{
    const uint16_t frame = C8_TEXT;
    const uint16_t mesh = C8_SHADE;

    pline(c, x0, yt, x1, yt, frame);
    pline(c, x0, yb, x1, yb, frame);
    pline(c, x0, yt, x0, yb, frame);
    pline(c, x1, yt, x1, yb, frame);

    for (int x = x0 + 2; x < x1; x += 3)
        for (int y = yt + 2; y < yb; y += 3) {
            cell_at(c, x, y, mesh);
            if (x + 1 < x1) cell_at(c, x + 1, y, mesh);
        }

    for (int k = 1; k <= depth; ++k) {
        pline(c, x1 + k, yt - k, x1 + k, yb - k, k == depth ? frame : mesh);
        if (k == depth) {
            pline(c, x0 + k, yt - k, x0 + k, yb - k, frame);
        }
    }
    pline(c, x1, yt, x1 + depth, yt - depth, frame);
    pline(c, x1, yb, x1 + depth, yb - depth, frame);
    pline(c, x0, yt, x0 + depth, yt - depth, frame);
    pline(c, x0, yb, x0 + depth, yb - depth, frame);

    if (with_roof) {
        pline(c, x0, yt, x0 + depth, yt - depth, frame);
        pline(c, x0 + depth, yt - depth, x1 + depth, yt - depth, frame);
        pline(c, x1 + depth, yt - depth, x1, yt, frame);
        for (int k = 1; k < depth; ++k)
            pline(c, x0 + k, yt - k, x1 + k, yt - k, mesh);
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
#define PX_W 480
#define PX_TOP 220
#define PX_BOT 480

static void prop_match_pitch(mosaico_canvas_t *c, const sc_view_t *v, int y0, int y1)
{
    (void)v; (void)y0; (void)y1;

    const uint16_t LIGHT  = MOSAICO_COLOR565(0x62D833u);
    const uint16_t DARK   = MOSAICO_COLOR565(0x3EA81Bu);
    const uint16_t LIGHT2 = MOSAICO_COLOR565(0x5ECD31u);
    const uint16_t DARK2  = MOSAICO_COLOR565(0x3CA01Au);
    const uint16_t LINE   = MOSAICO_COLOR565(0xFCFCFCu);

    /* Mown bands. The ROM lays one band every two nametable rows, so 16 px on
     * a 240 px tall picture; the strip is 260 px tall, hence 17. */
    for (int b = 0;; ++b) {
        const int ys = PX_TOP + b * 17;
        if (ys >= PX_BOT) break;
        int ye = ys + 17;
        if (ye > PX_BOT) ye = PX_BOT;
        const uint16_t base = (b & 1) ? DARK : LIGHT;
        mosaico_gfx_fill_rect(c, 0, ys, PX_W, ye - ys, base);

        /* turf grain: the ROM tiles carry a 3 px light / 1 px dark rhythm, one
         * tile every 8 px -- 15 px at this width. Only the light bands show it. */
        if ((b & 1) == 0) {
            const uint16_t alt = LIGHT2;
            for (int x = 11; x < PX_W; x += 15)
                mosaico_gfx_fill_rect(c, x, ys, 4, ye - ys, alt);
        } else {
            for (int x = 11; x < PX_W; x += 15)
                mosaico_gfx_fill_rect(c, x, ys, 4, ye - ys, DARK2);
        }
    }

    /* penalty area: top line, and the vertical it drops into */
    mosaico_gfx_fill_rect(c, 0, 322, 452, 2, LINE);
    mosaico_gfx_fill_rect(c, 450, 322, 2, 97, LINE);

    /* centre circle: one big arc coming in from the right edge */
    mosaico_gfx_stroke_circle(c, 424.0f, 452.0f, 116.0f, 2.0f, LINE, 255);
}
static void prop_scoreboard(mosaico_canvas_t *c, const sc_view_t *v,
                            const sc_match_t *m, int oy)
{
    /* Squashed to 25 cells so the pitch gets the room it needs. The reference
     * gives its turf three quarters of the glass; a cabinet that eats half of
     * it can never grow a goal that reads. */
    const int x0 = 10, y0 = 4 + oy, w = 100, h = 25;

    cells_at(c, x0, y0, w, h, C8_PANEL);
    cells_at(c, x0, y0, w, 1, C8_ORANGE);
    cells_at(c, x0, y0 + h - 1, w, 1, C8_BG);

    {
        char buf[24];
        const char *line = state_line(m, v, buf, sizeof(buf));
        uint16_t ink = state_color(m);
        if (!v->network_online) { line = "OFFLINE"; ink = C8_YELLOW; }
        else if (v->data_stale) { line = "STALE"; ink = C8_YELLOW; }
        mixed_center(c, 60, y0 + 1, line, 1, ink);

        if (m->state == SC_STATE_LIVE && ((v->now_ms / 500u) & 1u) == 0) {
            cells_at(c, x0 + 2, y0 + 2, 1, 1, C8_GREEN);
            cells_at(c, x0 + w - 3, y0 + 2, 1, 1, C8_GREEN);
        }
    }

    crest8(c, m->home_id, m->home_abbr, x0 + 3, y0 + 4, 14);
    crest8(c, m->away_id, m->away_abbr, x0 + w - 17, y0 + 4, 14);

    cells_at(c, x0 + 22, y0 + 4, 56, 15, C8_BG);
    cells_at(c, x0 + 22, y0 + 4, 56, 1, C8_DARK);
    cells_at(c, x0 + 22, y0 + 18, 56, 1, C8_DARK);

    {
        const int lw = g5_width(m->home_abbr, 1);
        const int aw = g5_width(m->away_abbr, 1);
        g5_text(c, x0 + 10 - lw / 2, y0 + 19, m->home_abbr, 1,
                m->state == SC_STATE_LIVE ? C8_TEXT : C8_DIM);
        g5_text(c, x0 + w - 10 - aw / 2, y0 + 19, m->away_abbr, 1,
                m->state == SC_STATE_LIVE ? C8_TEXT : C8_DIM);
    }

    {
        char hb[8], ab[8];
        snprintf(hb, sizeof(hb), "%d", (int)m->home_score);
        snprintf(ab, sizeof(ab), "%d", (int)m->away_score);
        const int hw2 = g5_width(hb, 2);
        const int aw2 = g5_width(ab, 2);
        const int gap = 12;
        const int total = hw2 + gap + aw2;
        const int sx = 60 - total / 2;
        g5_text(c, sx, y0 + 7, hb, 2, C8_ORANGE);
        g5_text(c, sx + hw2 + gap - 4, y0 + 11, ":", 1, C8_DIM);
        g5_text(c, sx + hw2 + gap, y0 + 7, ab, 2, C8_ORANGE);
    }
}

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

/* A compact board: badge, figure, figure, badge, state underneath. */
static void mini_board(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *m,
                       int bx, int by, int bw)
{
    const int cx = bx + bw / 2;

    cells_at(c, bx, by, bw, 28, C8_PANEL);
    cells_at(c, bx, by, bw, 1, C8_DARK);
    cells_at(c, bx, by + 27, bw, 1, C8_BG);

    crest8(c, m->home_id, m->home_abbr, bx + 5, by + 4, 16);
    crest8(c, m->away_id, m->away_abbr, bx + bw - 21, by + 4, 16);

    {
        char sbuf[24];
        snprintf(sbuf, sizeof(sbuf), "%d:%d", (int)m->home_score, (int)m->away_score);
        const int w = g5_width(sbuf, 2);
        g5_text(c, cx - w / 2, by + 5, sbuf, 2, C8_ORANGE);
    }

    {
        char buf[24];
        const char *line = state_line(m, v, buf, sizeof(buf));
        mixed_center(c, cx, by + 19, line, 1, state_color(m));
        if (m->state == SC_STATE_LIVE && ((v->now_ms / 500u) & 1u) == 0) {
            cells_at(c, bx + 3, by + 20, 2, 2, C8_GREEN);
        }
    }
}

/* A strip of pitch: mown bands, a halfway line, a small centre circle, a goal
 * hanging off each end, three a side and the ball. Enough to read as football
 * at a third of the height of the real thing. */
static void mini_pitch(mosaico_canvas_t *c, const sc_view_t *v, int y0, int y1)
{
    const int h = y1 - y0;
    const int my = y0 + h / 2;

    round_rows(c, y0, y1, 4, C8_FIELD, C8_FIELD2);

    for (int y = y0; y <= y1; ++y) {
        const int hw = circle_half(y) - 2;
        if (hw > 6) {
            cell_at(c, 60 - hw, y, C8_LINE);
            cell_at(c, 60 + hw, y, C8_LINE);
        }
    }
    const int ehw = circle_half(my) - 2;
    for (int x = 60 - ehw; x <= 60 + ehw; ++x) cell_at(c, x, my, C8_LINE);
    ring8(c, 60, my, (h > 20) ? 7 : 5, C8_LINE);

    cells_at(c, 60 - ehw - 2, my - 4, 2, 9, C8_BG);
    cell_at(c, 60 - ehw - 1, my - 4, C8_TEXT);
    cell_at(c, 60 - ehw - 1, my + 4, C8_TEXT);
    cells_at(c, 60 + ehw + 1, my - 4, 2, 9, C8_BG);
    cell_at(c, 60 + ehw + 2, my - 4, C8_TEXT);
    cell_at(c, 60 + ehw + 2, my + 4, C8_TEXT);

    for (int i = 0; i < 3; ++i) {
        const int t = (int)(v->now_ms / 280u);
        const int hx = 30 + i * 7 + ((t + i * 19) % 3) - 1;
        const int hy = y0 + 4 + i * (h - 8) / 3 + (((t + i * 11) / 3) % 2);
        cells_at(c, hx, hy, 2, 2, C8_ORANGE);

        const int ax = 82 - i * 7 + ((t + i * 17) % 3) - 1;
        const int ay = y0 + 4 + i * (h - 8) / 3 + (((t + i * 7) / 3) % 2);
        cells_at(c, ax, ay, 2, 2, C8_TEXT);
    }

    const int bx = 38 + pong_pos(v->now_ms / 100u, 44, 13);
    const int by = y0 + 3 + pong_pos(v->now_ms / 140u, h - 6, 9);
    prop_ball(c, bx, by, 2);
}

/* ---- two matches: two half-screen scenes -------------------------------- */

static void face_dual(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *a,
                      const sc_match_t *b, int ox, int oy)
{
    mini_board(c, v, a, 6 + ox, 2 + oy, 108);
    mini_pitch(c, v, 31 + oy, 57 + oy);
    mini_board(c, v, b, 6 + ox, 62 + oy, 108);
    mini_pitch(c, v, 91 + oy, 117 + oy);

    if (!v->network_online) {
        cells_at(c, 30 + ox, 59 + oy, 60, 1, C8_DARK);
    }
}

/* ---- three matches: one scene, two rows -------------------------------- */

/* Three cards in 120 cells means 40 each, and 40 will not hold a board plus a
 * strip. So the first match keeps a real scene at two thirds height and the
 * other two become rows: badge, figure, badge, clock, and a single band of
 * turf that moves. The eye gets one hero and two headlines. */
static void face_row_card(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *m,
                          int bx, int by, int bw)
{
    const int cx = bx + bw / 2;

    crest8(c, m->home_id, m->home_abbr, bx + 3, by + 2, 14);
    crest8(c, m->away_id, m->away_abbr, bx + bw - 17, by + 2, 14);

    {
        char sbuf[24];
        snprintf(sbuf, sizeof(sbuf), "%d:%d", (int)m->home_score, (int)m->away_score);
        const int w = g5_width(sbuf, 2);
        g5_text(c, cx - w / 2, by + 3, sbuf, 2, C8_ORANGE);
    }

    {
        char buf[24];
        const char *line = state_line(m, v, buf, sizeof(buf));
        mixed_center(c, cx, by + 17, line, 1, state_color(m));
    }

    /* One band of turf under the row, scrolling: the cheapest possible way to
     * keep a small card alive. */
    {
        const int phase = (int)(v->now_ms / 120u) % 8;
        for (int x = bx + 2; x < bx + bw - 2; ++x) {
            cell_at(c, x, by + 26, C8_FIELD);
            if (((x + phase) & 3) == 0) cell_at(c, x, by + 26, C8_FIELD2);
        }
        cell_at(c, bx + bw / 2, by + 26, C8_LINE);
    }
}

static void face_triple(mosaico_canvas_t *c, const sc_view_t *v,
                        const int *idx, int n, int ox, int oy)
{
    /* Hero: the first match keeps the cabinet and a shallow pitch. */
    const sc_match_t *hero = &v->board->m[idx[0]];
    const int y0 = 2 + oy;
    const int yb = y0 + 30;

    cells_at(c, 34, yb - 2, 3, 10, C8_DARK);
    cells_at(c, 83, yb - 2, 3, 10, C8_DARK);
    round_fill(c, y0, yb, C8_PANEL);
    {
        const int hw = circle_half(y0);
        if (hw > 1) cells_at(c, 60 - hw, y0, hw * 2, 1, C8_ORANGE);
    }
    crest8(c, hero->home_id, hero->home_abbr, 20, y0 + 8, 18);
    crest8(c, hero->away_id, hero->away_abbr, 82, y0 + 8, 18);
    {
        char sbuf[24];
        snprintf(sbuf, sizeof(sbuf), "%d:%d", (int)hero->home_score, (int)hero->away_score);
        const int w = g5_width(sbuf, 2);
        g5_text(c, 60 - w / 2, y0 + 9, sbuf, 2, C8_ORANGE);
        char buf[24];
        mixed_center(c, 60, y0 + 24, state_line(hero, v, buf, sizeof(buf)), 1,
                     state_color(hero));
    }
    mini_pitch(c, v, 35 + oy, 56 + oy);

    face_row_card(c, v, &v->board->m[idx[1]], 6 + ox, 60 + oy, 108);
    if (n > 2) {
        cells_at(c, 20 + ox, 88 + oy, 80, 1, C8_DARK);
        face_row_card(c, v, &v->board->m[idx[2]], 6 + ox, 91 + oy, 108);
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

    cells_at(c, bx, by, bw, 24, C8_PANEL);
    cells_at(c, bx, by, bw, 1, C8_DARK);
    cells_at(c, bx, by + 23, bw, 1, C8_BG);

    crest8(c, m->home_id, m->home_abbr, bx + 2, by + 3, 13);
    crest8(c, m->away_id, m->away_abbr, bx + bw - 15, by + 3, 13);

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

    /* Turf in the lower half of the cell, with a halfway line and the ball. */
    const int py0 = by + 25, py1 = by + bh;
    for (int y = py0; y <= py1; ++y) {
        const uint16_t col = (((y - py0) / 4) & 1) ? C8_FIELD2 : C8_FIELD;
        cells_at(c, bx + 1, y, bw - 2, 1, col);
    }
    for (int x = bx + 1; x < bx + bw - 1; ++x) cell_at(c, x, py0 + (py1 - py0) / 2, C8_LINE);
    cell_at(c, cx, py0 + (py1 - py0) / 2, C8_TEXT);
    {
        const int bxx = bx + 4 + pong_pos(v->now_ms / 110u, bw - 10, 7);
        const int byy = py0 + 2 + pong_pos(v->now_ms / 150u, py1 - py0 - 4, 5);
        prop_ball(c, bxx, byy, 2);
    }
}

static void face_quad(mosaico_canvas_t *c, const sc_view_t *v,
                      const int *idx, int n, int ox, int oy)
{
    const int pages = (n + 3) / 4;
    int page = 0;
    if (pages > 1) page = (int)((v->now_ms / 4500u) % (uint32_t)pages);

    for (int k = 0; k < 4; ++k) {
        const int i = page * 4 + k;
        if (i >= n) break;
        const int bx = (k & 1) ? 62 : 4;
        const int by = (k & 2) ? 62 : 2;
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

static void face_empty(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy);

/* The guard dims by compositing a black veil, but a veil alone cannot halve a
 * composition whose area is mostly green pitch. So the dim face drops the art
 * entirely and keeps only the information -- badge, score, state -- on black. */
static void face_dim(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    int idx[2];
    int n = 0;
    for (int i = 0; i < v->board->count && n < 2; ++i) {
        if (v->skip_mask & (1u << i)) continue;
        idx[n++] = i;
    }
    if (n == 0) {
        face_empty(c, v, ox, oy);
        return;
    }

    const int rows = (n == 1) ? 1 : 2;
    const int sz = 20;
    const int top = (rows == 1) ? 38 : 20;
    const int step = 44;
    for (int k = 0; k < n; ++k) {
        const sc_match_t *m = &v->board->m[idx[k]];
        const int ry = top + oy + k * step;
        crest8(c, m->home_id, m->home_abbr, 12 + ox, ry, sz);
        crest8(c, m->away_id, m->away_abbr, C8W - 12 - sz + ox, ry, sz);

        char sbuf[24];
        snprintf(sbuf, sizeof(sbuf), "%d:%d", (int)m->home_score, (int)m->away_score);
        const int w = g5_width(sbuf, 2);
        g5_text(c, C8W / 2 + ox - w / 2, ry + sz / 2 - 6, sbuf, 2, C8_DIM);
    }

    {
        char buf[24];
        const char *line = state_line(&v->board->m[idx[0]], v, buf, sizeof(buf));
        mixed_center(c, C8W / 2 + ox, (rows == 1 ? 76 : 100) + oy, line, 1, C8_DIM);
    }
}


static void face_idle(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    const sc_match_t *next = NULL;
    for (int i = 0; i < v->board->count; ++i) {
        const sc_match_t *m = &v->board->m[i];
        if (m->state != SC_STATE_PRE) continue;
        if (!next || m->start_epoch < next->start_epoch) next = m;
    }

    if (!next) {
        /* Nothing inside the window: say nothing rather than invent a fixture.
         * The old fallback drew the first two clubs of the table at 0:0, which
         * is a match that does not exist. */
        face_empty(c, v, ox, oy);
        return;
    }

    /* Two crests and the kickoff time between them: the whole message. */
    crest8(c, next->home_id, next->home_abbr, 8 + ox, 40 + oy, 28);
    crest8(c, next->away_id, next->away_abbr, 84 + ox, 40 + oy, 28);

    if (v->now_epoch > 0 && next->start_epoch > 0) {
        int64_t local = next->start_epoch + v->tz_offset_sec;
        int hh = (int)((local / 3600) % 24);
        int mm = (int)((local / 60) % 60);
        if (hh < 0) hh += 24;
        if (mm < 0) mm += 60;
        char hhmm[8];
        snprintf(hhmm, sizeof(hhmm), "%02d:%02d", hh, mm);
        const int w = g5_width(hhmm, 2);
        g5_text(c, C8W / 2 + ox - w / 2, 48 + oy, hhmm, 2, C8_ORANGE);
    } else {
        mixed_center(c, C8W / 2 + ox, 50 + oy, "--", 1, C8_DIM);
    }
}

/* ---- saver: Pong -------------------------------------------------------- */

static void prop_goal_scene(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    /* A goal standing on grass, front on: wide and low the way a real mouth
     * is, white frame, two strands of net, the ball on the spot. */
    round_rows(c, 46 + oy, 106 + oy, 10, C8_FIELD, C8_FIELD2);
    cells_at(c, 2 + ox, 106 + oy, 116, 12, C8_PANEL);

    const int gx = 27 + ox, gy = 22 + oy, gw = 66, gh = 24;
    /* Same construction as the goals on the pitch, scaled up: a darker back
     * panel, strands running into it, and a frame that is open along the
     * goal line so the mouth reads as a mouth. */
    cells_at(c, gx, gy, gw, gh, C8_BG);
    for (int x = 4; x < gw - 3; x += 4) cells_at(c, gx + x, gy + 3, 1, gh - 5, C8_DARK);
    for (int y = 4; y < gh - 3; y += 4) cells_at(c, gx + 3, gy + y, gw - 5, 1, C8_DARK);
    cells_at(c, gx, gy, gw, 2, C8_TEXT);
    cells_at(c, gx, gy, 2, gh, C8_TEXT);
    cells_at(c, gx + gw - 2, gy, 2, gh, C8_TEXT);

    for (int x = 20; x <= 100; x += 3) cell_at(c, x + ox, 62 + oy, C8_TEXT);
    cells_at(c, 59 + ox, 84 + oy, 2, 2, C8_TEXT);

    const int bob = (int)((v->now_ms / 1800u) & 1u);
    prop_ball(c, 56 + ox, 92 + oy + bob, 10);
}

/* ---- empty: the ground, and nothing claimed on it ----------------------- */

static void face_saver(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    (void)ox;
    (void)oy;
    /* The saver is the same cabinet as the match face, panel switched off --
     * see sc8_board_saver. It owns its own burn-in drift, so the guard offset
     * is not applied here: shifting a frame that deliberately stays put would
     * drag the cabinet off the glass edge. */
    sc8_board_saver(c, v);
}


/* ---- deep: one cell adrift ---------------------------------------------- */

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
    const uint16_t ink = red ? C8_RED : (alt ? C8_YELLOW : C8_ORANGE);
    const uint16_t bg = alt ? C8_PANEL : C8_BG;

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

void sc8_render(mosaico_canvas_t *c, const sc_view_t *v)
{
    if (!c || !v || !v->board) return;

    /* Whole cells only: a half-cell shift would leave a grey seam, which is
     * both ugly and the exact thing the guard exists to prevent. */
    const int ox = (v->dx > 0 ? v->dx : 0) / C8U;
    const int oy = (v->dy > 0 ? v->dy : 0) / C8U;

    mosaico_canvas_clear(c, C8_BG);

    if (v->goal_active) { face_goal(c, v, ox, oy); return; }
    if (v->guard_mode == SC_GUARD_DEEP) { face_deep(c, v, ox, oy); return; }
    if (v->guard_mode == SC_GUARD_DIM) {
        face_dim(c, v, ox, oy);
        mosaico_gfx_dim_rect(c, 0, 0, SC_LCD_W, SC_LCD_H,
                             sc_guard_dim_alpha(v->guard_mode));
        return;
    }
    if (v->guard_mode == SC_GUARD_SAVER) {
        face_saver(c, v, ox, oy);
        mosaico_gfx_dim_rect(c, 0, 0, SC_LCD_W, SC_LCD_H,
                             sc_guard_dim_alpha(v->guard_mode));
        return;
    }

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
}static void goal_net2(mosaico_canvas_t *c, int x, int y, int w, int h)
{
    /* One sheet of netting: two-tile mesh, one-tile frame, and a one-tile wall
     * down the left edge so the sheet has visible thickness. */
    for (int rr = 0; rr < h; rr++) {
        for (int q = 0; q < w; q++) {
            const int edge = (q == 0 || q == w - 1 || rr == 0 || rr == h - 1);
            const int mesh = ((q % 2) == 0) && ((rr % 2) == 0);
            if (edge || mesh) cell_at(c, x + q, y + rr, C8_TEXT);
        }
    }
    for (int rr = 0; rr < h; rr++) cell_at(c, x - 1, y + rr, C8_SHADE);
    for (int q = -1; q <= w; q++) {
        cell_at(c, x + q, y - 1, C8_BLACK);
        cell_at(c, x + q, y + h, C8_BLACK);
    }
    for (int rr = 0; rr < h; rr++) {
        cell_at(c, x - 2, y + rr, C8_BLACK);
        cell_at(c, x + w, y + rr, C8_BLACK);
    }
}

static void net_trap(mosaico_canvas_t *c, int x, int y, int wtop, int wbot, int h)
{
    for (int r = 0; r < h; r++) {
        const int wr = (h > 1) ? wtop + (wbot - wtop) * r / (h - 1) : wtop;
        for (int q = 0; q <= wr; q++) {
            const int edge = (q == 0 || q == wr || r == 0 || r == h - 1);
            const int mesh = ((q % 3) == 0) && ((r % 3) == 0);
            if (edge || mesh) cell_at(c, x + q, y + r, C8_TEXT);
        }
        cell_at(c, x - 1, y + r, C8_BLACK);
        cell_at(c, x + wr + 1, y + r, C8_BLACK);
    }
    for (int q = -1; q <= wtop + 1; q++) cell_at(c, x + q, y - 1, C8_BLACK);
    for (int q = -1; q <= wbot + 1; q++) cell_at(c, x + q, y + h, C8_BLACK);
}

/* ---- restored after the duplicate-function cleanup ---- */

static int pong_pos(uint32_t t, int span, int phase)
{
    if (span <= 0) return 0;
    const int period = span * 2;
    int v = (int)((t + (uint32_t)phase) % (uint32_t)period);
    return (v <= span) ? v : period - v;
}

static void face_empty(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    prop_match_pitch(c, v, 29 + oy, 97 + oy);
    cells_at(c, 18 + ox, 100 + oy, 84, 13, C8_PANEL);
    sc8_text(c, (26 + ox) * C8U, (101 + oy) * C8U, "NO MATCH", 7, 0, C8_TEXT);
    sc8_text(c, (26 + ox) * C8U, (108 + oy) * C8U, "WAITING FOR KICK-OFF", 6, 0, C8_DIM);
}
