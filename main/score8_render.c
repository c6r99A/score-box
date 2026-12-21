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
#include "score8_cn_font.h"

#include "score_font.h"
#include "score_net.h"

#include <stdio.h>
#include <string.h>

#define C8U  SC8_CELL
#define C8W  (SC_LCD_W / C8U)   /* 120 cells */
#define C8H  (SC_LCD_H / C8U)   /* 120 cells */

/* ---- palette: eight steps, none of them white ---------------------------- */
#define C8_BG      MOSAICO_COLOR565(0x05070Au)
#define C8_PANEL   MOSAICO_COLOR565(0x101B2Eu)
#define C8_FIELD   MOSAICO_COLOR565(0x1B5E32u)
#define C8_FIELD2  MOSAICO_COLOR565(0x14491Fu)
#define C8_LINE    MOSAICO_COLOR565(0x9AAABCu)
#define C8_TEXT    MOSAICO_COLOR565(0xE8EEF6u)
#define C8_DIM     MOSAICO_COLOR565(0x55606Fu)
#define C8_DARK    MOSAICO_COLOR565(0x232C3Au)
#define C8_ORANGE  MOSAICO_COLOR565(0xE8952Au)
#define C8_YELLOW  MOSAICO_COLOR565(0xE8D24Au)
#define C8_GREEN   MOSAICO_COLOR565(0x3FCB78u)
#define C8_RED     MOSAICO_COLOR565(0xD83030u)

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

static uint16_t s_cn_px[96 * 96];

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

    /* Rasterise at the biggest weight that fits the scratch canvas and then
     * crop to the ink box. Scaling a 30px glyph down to 8 cells is what turned
     * hanzi into porridge: a 30px stroke is thinner than one output cell, so
     * every cell became a coin toss. Big glyph, tight crop, honest sampling. */
    sc_font_id_t fid = SC_FONT_HERO;
    if (sc_font_line_height(fid) > 96) fid = SC_FONT_DIGIT;
    const int lh = sc_font_line_height(fid);
    int gw = sc_font_measure(fid, one);
    if (gw < 1) gw = lh;
    if (lh <= 0 || gw <= 0) return cells_h + 1;

    mosaico_canvas_t t;
    mosaico_canvas_init(&t, s_cn_px, 96, 96);
    mosaico_canvas_clear(&t, 0x0000);
    sc_font_draw(&t, fid, 0, 0, one, 0xFFFF, 255);

    int minx = 96, maxx = -1, miny = 96, maxy = -1;
    for (int y = 0; y < 96; ++y) {
        for (int x = 0; x < 96; ++x) {
            if (((s_cn_px[y * 96 + x] >> 11) & 0x1F) > 10) {
                if (x < minx) minx = x;
                if (x > maxx) maxx = x;
                if (y < miny) miny = y;
                if (y > maxy) maxy = y;
            }
        }
    }
    if (maxx < minx || maxy < miny) return cells_h + 1;   /* tofu: leave a gap */

    /* Keep the crop square so a hanzi stays square on the grid. */
    const int bw = maxx - minx + 1;
    const int bh = maxy - miny + 1;
    const int side = (bw > bh) ? bw : bh;
    const int ox = minx - (side - bw) / 2;
    const int oy = miny - (side - bh) / 2;

    for (int cy = 0; cy < cells_h; ++cy) {
        int y0 = oy + cy * side / cells_h;
        int y1 = oy + (cy + 1) * side / cells_h;
        if (y1 <= y0) y1 = y0 + 1;
        for (int cx = 0; cx < cells_h; ++cx) {
            int x0 = ox + cx * side / cells_h;
            int x1 = ox + (cx + 1) * side / cells_h;
            if (x1 <= x0) x1 = x0 + 1;
            int ink = 0, tot = 0;
            for (int y = y0; y < y1 && y < 96; ++y) {
                if (y < 0) continue;
                for (int x = x0; x < x1 && x < 96; ++x) {
                    if (x < 0) continue;
                    const uint16_t p = s_cn_px[y * 96 + x];
                    ++tot;
                    if (((p >> 11) & 0x1F) > 10) ++ink;
                }
            }
            /* Ink wins at a third of the cell, not half: the minority vote is
             * what keeps a thin horizontal stroke alive after the crop. */
            if (tot > 0 && ink * 5 >= tot * 2) cell_at(c, gx + cx, gy + cy, color);
        }
    }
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
        if (m->detail[0]) return m->detail;
        return "直播中";
    }
    if (m->state == SC_STATE_FINAL) return "完场";
    if (v->now_epoch > 0 && m->start_epoch > 0) {
        const int64_t left = m->start_epoch - v->now_epoch;
        if (left <= 0) return "马上开球";
        if (left < 120) { snprintf(buf, cap, "还有%d秒", (int)left); return buf; }
        if (left < 3600) { snprintf(buf, cap, "还有%d分", (int)(left / 60)); return buf; }
        snprintf(buf, cap, "还有%d小时%d分", (int)(left / 3600), (int)((left % 3600) / 60));
        return buf;
    }
    return "未开赛";
}

static uint16_t state_color(const sc_match_t *m)
{
    if (m->state == SC_STATE_LIVE) return C8_GREEN;
    if (m->state == SC_STATE_FINAL) return C8_DIM;
    return C8_ORANGE;
}

/* A stripe of pitch: mown bands, a centre line and a diamond centre circle.
 * Bands are two cells tall and four wide, the cheapest way to say "grass"
 * without a texture. */
static void pitch(mosaico_canvas_t *c, int gx, int gy, int gw, int gh)
{
    /* Mown turf, the way a 1993 cartridge drew it: flat horizontal bands,
     * three cells cut, two left long. Two greens close enough that neither
     * glows on an AMOLED. */
    for (int y = 0; y < gh; y += 5) {
        const bool alt = ((y / 5) & 1) != 0;
        const int h = (y + 3 <= gh) ? 3 : gh - y;
        if (h <= 0) break;
        cells_at(c, gx, gy + y, gw, h, alt ? C8_FIELD2 : C8_FIELD);
    }
    cells_at(c, gx + gw / 2, gy, 1, gh, C8_LINE);
    /* The centre circle only reads as a circle when the strip is tall
     * enough to hold one; in a 26-cell banner it was a lozenge. */
    if (gh >= 34) {
        const int cx = gx + gw / 2;
        const int cy = gy + gh / 2;
        int r = (gh / 2) - 2;
        if (r > 8) r = 8;
        for (int i = -r; i <= r; ++i) {
            const int h = r - (i < 0 ? -i : i);
            if (cy - h >= gy) cell_at(c, cx + i, cy - h, C8_LINE);
            if (cy + h < gy + gh) cell_at(c, cx + i, cy + h, C8_LINE);
        }
    }
}

/* ---- 8-bit props: the pictures, not the words --------------------------- */

static void prop_ball(mosaico_canvas_t *c, int gx, int gy, int cells)
{
    if (cells < 4) cells = 4;
    cells_at(c, gx, gy, cells, cells, C8_TEXT);
    cell_at(c, gx + cells / 2, gy + cells / 2, C8_DARK);
    /* a hint of the black patch pattern, one cell, so it reads as a football */
    cell_at(c, gx + 1, gy + cells - 2, C8_DARK);
    cell_at(c, gx + cells - 2, gy + 1, C8_DARK);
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

/* ---- dim: the same scores, stripped of everything that emits ------------- */
/* The guard dims by compositing a black veil, but a veil alone cannot halve a
 * composition whose area is mostly green pitch: 62 % of a lit field is still a
 * lot of photons. So the dim face drops the art entirely and keeps only the
 * information — club, score, state — on black. */
static void face_dim(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    int idx[2];
    int n = 0;
    for (int i = 0; i < v->board->count && n < 2; ++i) {
        if (v->skip_mask & (1u << i)) continue;
        idx[n++] = i;
    }

    if (n == 0) {
        mixed_center(c, C8W / 2 + ox, 56 + oy, "比分盒", 1, C8_DIM);
        return;
    }

    const int rows = (n == 1) ? 1 : 2;
    const int top = (rows == 1) ? 46 : 34;
    for (int k = 0; k < n; ++k) {
        const sc_match_t *m = &v->board->m[idx[k]];
        char buf[48];
        snprintf(buf, sizeof(buf), "%s %d:%d %s",
                 m->home_abbr, (int)m->home_score, (int)m->away_score, m->away_abbr);
        const int w = mixed_width(buf, 2);
        /* The whole point of the dim face is to cut emitted light, so this line
         * rides on the faint grey, not on the near-white text colour. */
        mixed_text(c, C8W / 2 + ox - w / 2, top + oy + k * 22, buf, 2, C8_DIM);
    }

    {
        char buf[24];
        const char *line = state_line(&v->board->m[idx[0]], v, buf, sizeof(buf));
        mixed_center(c, C8W / 2 + ox, (rows == 1 ? 70 : 80) + oy, line, 1, C8_DIM);
    }
}

/* ---- one match ----------------------------------------------------------- */

static void face_single(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *m,
                        int ox, int oy)
{
    const int bx = 6 + ox, by = 8 + oy;

    box_at(c, bx, by, 108, 104, 1, C8_DARK);

    /* Two rows, one per club: crest, name, score hard right — the way an
     * arcade cabinet laid a scoreboard out. Every text line is sixteen cells
     * tall, which is exactly what the 16x16 dot font needs. */
    for (int k = 0; k < 2; ++k) {
        const bool home = (k == 0);
        const int ry = by + 1 + k * 22;
        crest8(c, home ? m->home_id : m->away_id,
               home ? m->home_abbr : m->away_abbr, bx + 3, ry, 20);
        /* Latin at 2x so a three-letter abbreviation stands as tall as a 16-cell
         * hanzi; at 1x the foreign club would look like a footnote next to the
         * Chinese one. */
        mixed_text(c, bx + 25, ry, home ? m->home_abbr : m->away_abbr, 2, C8_TEXT);
        char sbuf[8];
        snprintf(sbuf, sizeof(sbuf), "%d",
                 (int)(home ? m->home_score : m->away_score));
        g5_text(c, bx + 103 - g5_width(sbuf, 2), ry + 1, sbuf, 2, C8_ORANGE);
    }

    pitch(c, bx + 5, by + 44, 98, 26);

    {
        char buf[24];
        const char *line = state_line(m, v, buf, sizeof(buf));
        mixed_center(c, C8W / 2 + ox, by + 72, line, 2, state_color(m));
    }
    mixed_center(c, C8W / 2 + ox, by + 90, m->league_tag, 1, C8_DIM);

    if (!v->network_online) mixed_center(c, C8W / 2 + ox, by + 50, "断网", 1, C8_YELLOW);
    else if (v->data_stale) mixed_center(c, C8W / 2 + ox, by + 50, "数据滞后", 1, C8_YELLOW);
}

/* ---- two matches --------------------------------------------------------- */

static void face_dual_card(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *m,
                           int bx, int by, int bw)
{
    box_at(c, bx, by, bw, 54, 1, C8_DARK);

    /* Same skeleton as the single scoreboard, half the height: two rows, crest,
     * name, score hard right. A card that only had one row could not hold a
     * two-hanzi name and a two-digit score without the two colliding. */
    for (int k = 0; k < 2; ++k) {
        const bool home = (k == 0);
        const int ry = by + 2 + k * 18;
        crest8(c, home ? m->home_id : m->away_id,
               home ? m->home_abbr : m->away_abbr, bx + 2, ry + 1, 14);
        mixed_text(c, bx + 18, ry, home ? m->home_abbr : m->away_abbr, 1, C8_TEXT);
        char sbuf[8];
        snprintf(sbuf, sizeof(sbuf), "%d", (int)(home ? m->home_score : m->away_score));
        g5_text(c, bx + bw - 3 - g5_width(sbuf, 2), ry + 1, sbuf, 2, C8_ORANGE);
    }

    {
        char buf[24];
        const char *line = state_line(m, v, buf, sizeof(buf));
        mixed_center(c, bx + bw / 2, by + 38, line, 1, state_color(m));
    }
}

static void face_dual(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *a,
                      const sc_match_t *b, int ox, int oy)
{
    face_dual_card(c, v, a, 6 + ox, 6 + oy, 108);
    face_dual_card(c, v, b, 6 + ox, 62 + oy, 108);

    if (!v->network_online) mixed_center(c, C8W / 2 + ox, 116 + oy, "断网", 1, C8_YELLOW);
}

/* ---- triple: three matches at once -------------------------------------- */

/* Three cards in 120 cells means 40 cells each, and 40 cells will not hold
 * two 16-cell name rows plus a status row. So the minute moves out of the
 * flow and stands in a narrow right-hand gutter, and the state is carried by
 * the colour of the score plus a single pulsing dot. Four or more matches
 * (all eight clubs can only ever make four) scroll the three-card window,
 * one match every four seconds -- which is also movement, so it helps the
 * panel as much as it helps the reader. */
static void face_triple_card(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *m,
                             int bx, int by)
{
    for (int k = 0; k < 2; ++k) {
        const bool home = (k == 0);
        const int ry = by + 1 + k * 20;
        crest8(c, home ? m->home_id : m->away_id,
               home ? m->home_abbr : m->away_abbr, bx + 2, ry + 1, 13);
        mixed_text(c, bx + 17, ry, home ? m->home_abbr : m->away_abbr, 1, C8_TEXT);

        char sbuf[8];
        snprintf(sbuf, sizeof(sbuf), "%d", (int)(home ? m->home_score : m->away_score));
        const int sw = g5_width(sbuf, 2);
        const bool dim = (m->state == SC_STATE_PRE);
        g5_text(c, bx + 86 - sw, ry + 3, sbuf, 2, dim ? C8_DIM : C8_ORANGE);
    }

    /* The gutter carries Latin only -- minutes, or FT. The Chinese state
     * words do not fit a 12-cell lane at 16 cells a glyph, and a clipped
     * hanzi is worse than no word at all. */
    {
        char mbuf[10];
        mbuf[0] = '\0';
        if (m->state == SC_STATE_LIVE && m->minute > 0) {
            snprintf(mbuf, sizeof(mbuf), "%d'", (int)m->minute);
        } else if (m->state == SC_STATE_FINAL) {
            snprintf(mbuf, sizeof(mbuf), "FT");
        }
        if (mbuf[0]) g5_text(c, bx + 88, by + 6, mbuf, 1, C8_LINE);
    }

    /* Live marker: two cells, blinking on the frame beat. No word needed. */
    if (m->state == SC_STATE_LIVE) {
        if (((v->now_ms / 500u) & 1u) == 0) {
            cells_at(c, bx + 96, by + 26, 3, 3, C8_GREEN);
        }
    }
}

static void face_triple(mosaico_canvas_t *c, const sc_view_t *v,
                        const int *idx, int n, int ox, int oy)
{
    int start = 0;
    if (n > 3) start = (int)((v->now_ms / 4000u) % (uint32_t)n);

    for (int k = 0; k < 3; ++k) {
        const int by = 1 + k * 40;
        if (k) cells_at(c, 6 + ox, by - 1 + oy, 108, 1, C8_DARK);
        face_triple_card(c, v, &v->board->m[idx[(start + k) % n]], 6 + ox, by + oy);
    }

    if (!v->network_online) mixed_center(c, C8W / 2 + ox, 118 + oy, "断网", 1, C8_YELLOW);
}

/* ---- idle: the eight crests --------------------------------------------- */

static void face_idle(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    const sc_team_t *teams = sc_teams();

    mixed_center(c, C8W / 2 + ox, 14 + oy, "比分盒", 1, C8_DIM);

    for (int i = 0; i < SC_TEAM_COUNT; ++i) {
        const int col = i % 4;
        const int row = i / 4;
        crest8(c, teams[i].espn_id, teams[i].abbr,
               25 + ox + col * 18, 36 + oy + row * 19, 16);
    }

    /* Next kickoff, if today still has one. */
    const sc_match_t *next = NULL;
    for (int i = 0; i < v->board->count; ++i) {
        const sc_match_t *m = &v->board->m[i];
        if (m->state != SC_STATE_PRE) continue;
        if (!next || m->start_epoch < next->start_epoch) next = m;
    }
    if (next) {
        char buf[24];
        const char *line = state_line(next, v, buf, sizeof(buf));
        mixed_center(c, C8W / 2 + ox, 80 + oy, line, 1, C8_ORANGE);
    }
}

/* ---- saver: Pong -------------------------------------------------------- */

static int pong_pos(uint32_t t, int span, int phase)
{
    if (span < 2) return 0;
    const int period = span * 2;
    int v = (int)((t + (uint32_t)phase) % (uint32_t)period);
    if (v >= span) v = period - v;
    return v;
}

static void face_pong(mosaico_canvas_t *c, const sc_view_t *v, int ox, int oy)
{
    const int bx = 8 + ox, by = 14 + oy, bw = 104, bh = 92;
    box_at(c, bx, by, bw, bh, 1, C8_DARK);

    for (int y = by + 2; y < by + bh - 2; y += 4) {
        cell_at(c, bx + bw / 2, y, C8_DARK);
    }

    const uint32_t t = v->now_ms / 34u;
    const int ball_y = by + 2 + pong_pos(t * 3u, bh - 6, 7);
    const int ball_x = bx + 2 + pong_pos(t, bw - 6, 23);

    /* Paddles chase, but never faster than the ball: they are meant to miss. */
    const int pad_l = by + 2 + pong_pos(t * 3u, bh - 14, 31);
    const int pad_r = by + 2 + pong_pos(t * 3u, bh - 14, 3);
    cells_at(c, bx + 2, pad_l, 1, 8, C8_LINE);
    cells_at(c, bx + bw - 3, pad_r, 1, 8, C8_LINE);

    cells_at(c, ball_x, ball_y, 2, 2, C8_TEXT);

    mixed_center(c, C8W / 2 + ox, by + bh + 3, "屏保", 1, C8_DARK);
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

    const char *title = red ? "红牌"
                       : (kind == SC_EV_PENALTY) ? "点球"
                       : (kind == SC_EV_OWN) ? "乌龙"
                       : "进球";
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

    /* Goal mouth with a net: "it went in" without a single word. */
    const int gw = 72, gh = 36;
    const int gx = cx - gw / 2, gy = 24 + oy;
    prop_net(c, gx, gy, gw, gh);

    if (kind == SC_EV_PENALTY) {
        /* Keeper on his line, ball still on the spot: the frozen second
         * before the kick. */
        prop_keeper(c, cx - 4, gy + gh - 14);
        prop_ball(c, cx + 13, gy + gh - 10, 6);
    } else {
        /* Ball in the far corner, keeper beaten on the near post. */
        prop_keeper(c, gx + 3, gy + gh - 14);
        prop_ball(c, cx + 14, gy + 5, 6);
        if (alt) {
            cell_at(c, cx + 12, gy + 3, C8_TEXT);
            cell_at(c, cx + 21, gy + 3, C8_TEXT);
        }
    }

    /* Crest and club name on one row: a crest parked in the left margin read
     * as a second logo, not as the club that just scored. */
    if (v->goal_team[0]) {
        const int nw = mixed_width(v->goal_team, 1);
        const int x0 = cx - (14 + 4 + nw) / 2;
        crest8(c, v->goal_team_id, v->goal_team, x0, 64 + oy, 14);
        mixed_text(c, x0 + 18, 64 + oy, v->goal_team, 1, C8_TEXT);
    } else {
        crest8(c, v->goal_team_id, "?", cx - 7, 64 + oy, 14);
    }

    {
        char buf[20];
        snprintf(buf, sizeof(buf), "%d:%d", (int)v->goal_home, (int)v->goal_away);
        const int w = g5_width(buf, 2);
        g5_text(c, cx - w / 2, 86 + oy, buf, 2, C8_TEXT);
    }

    if (minute[0]) g5_text(c, cx - 9, 104 + oy, minute, 1, C8_LINE);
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
        face_pong(c, v, ox, oy);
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
    else face_triple(c, v, idx, n, ox, oy);
}
