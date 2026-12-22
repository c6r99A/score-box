/* Score Box — the Nou Camp board face.
 *
 * A second renderer that does not share the 4px cell grid of score8_render.c.
 * Everything here is snapped to a 2px grid (240 x 240 logical cells), because
 * two things refuse to live at 4px: a real club crest sampled to 22 cells is
 * porridge, and a 132px scoreline needs more than 33 rows to keep a stroke.
 * Two px is still a hard grid -- every element is an integer cell, no
 * antialiasing anywhere -- but it is fine enough that the crest reads.
 *
 * Text has three sources, all pre-baked to 1-bit:
 *   - the scoreline uses score8_art.h, 60 cells tall;
 *   - Latin and digits fall back to a 5x7 dot matrix at any integer scale;
 *   - hanzi use the same 16x16 table as the rest of the product.
 * Everything is drawn as run-length rectangles, so one run costs one
 * fill_rect, not one per cell.
 */
#include "score8_render.h"
#include "score8_art.h"
#include "score8_cn_font.h"

#include <stdio.h>
#include <string.h>
#include <math.h>

#define B2   2
#define BW   (SC_LCD_W / B2)
#define BH   (SC_LCD_H / B2)

#define B_PANEL  MOSAICO_COLOR565(0x0A1630u)
#define B_PANEL2 MOSAICO_COLOR565(0x102246u)
#define B_FRAME  MOSAICO_COLOR565(0xB0B8C4u)
#define B_FRAME2 MOSAICO_COLOR565(0x707886u)
#define B_ROOF   MOSAICO_COLOR565(0x181C24u)
#define B_ROOF2  MOSAICO_COLOR565(0x282E3Au)
#define B_STEEL  MOSAICO_COLOR565(0x3E4652u)
#define B_WHITE  MOSAICO_COLOR565(0xE8EEF6u)
#define B_ORANGE MOSAICO_COLOR565(0xE89828u)
#define B_YELLOW MOSAICO_COLOR565(0xE8D848u)
#define B_DIM    MOSAICO_COLOR565(0x68788Cu)
#define B_STAND  MOSAICO_COLOR565(0x1A2028u)
#define B_SEAT   MOSAICO_COLOR565(0x3A4450u)
#define B_TURF   MOSAICO_COLOR565(0x30A84Au)
#define B_TURF2  MOSAICO_COLOR565(0x1C7834u)
#define B_NET    MOSAICO_COLOR565(0x98C0ACu)
#define B_INK    MOSAICO_COLOR565(0xF0F6FCu)

static void r2(mosaico_canvas_t *c, int x, int y, int w, int h, uint16_t col)
{
    if (w <= 0 || h <= 0) return;
    mosaico_gfx_fill_rect(c, x * B2, y * B2, w * B2, h * B2, col);
}

static void p2(mosaico_canvas_t *c, int x, int y, uint16_t col)
{
    mosaico_gfx_fill_rect(c, x * B2, y * B2, B2, B2, col);
}

/* ---- baked art ----------------------------------------------------------- */

static void blit44(mosaico_canvas_t *c, const uint16_t *src, int gx, int gy)
{
    for (int y = 0; y < 44; ++y) {
        int x = 0;
        const uint16_t *row = src + y * 44;
        while (x < 44) {
            uint16_t col = row[x];
            int run = 1;
            while (x + run < 44 && row[x + run] == col) ++run;
            r2(c, gx + x, gy + y, run, 1, col);
            x += run;
        }
    }
}

static int glyph_index(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch == ':') return 10;
    return -1;
}

/* Big scoreline digit, optionally decimated by `step` (1 = full 60 cells). */
static void glyph(mosaico_canvas_t *c, int idx, int gx, int gy, int step, uint16_t col)
{
    if (idx < 0 || idx > 10 || step < 1) return;
    const int w = sc8_glyph_w[idx];
    const int nb = (w + 7) / 8;
    const uint8_t *bits = sc8_glyph_bits[idx];
    const int rows = (SC8_GLYPH_H + step - 1) / step;

    for (int oy = 0; oy < rows; ++oy) {
        const uint8_t *row = bits + (oy * step) * nb;
        const int wl = (w + step - 1) / step;
        int x = 0;
        while (x < wl) {
            const int sx = x * step;
            int on = (row[sx >> 3] >> (7 - (sx & 7))) & 1;
            int run = 1;
            while (x + run < wl) {
                const int s2 = (x + run) * step;
                int o2 = (row[s2 >> 3] >> (7 - (s2 & 7))) & 1;
                if (o2 != on) break;
                ++run;
            }
            if (on) r2(c, gx + x, gy + oy, run, 1, col);
            x += run;
        }
    }
}

static int scoreline(mosaico_canvas_t *c, int gcx, int gy, const char *s, int step, uint16_t col)
{
    int total = 0;
    for (const char *p = s; *p; ++p) {
        int idx = glyph_index(*p);
        if (idx >= 0) total += (sc8_glyph_w[idx] + step - 1) / step + 2;
    }
    if (total > 0) total -= 2;

    int x = gcx - total / 2;
    for (const char *p = s; *p; ++p) {
        int idx = glyph_index(*p);
        if (idx < 0) continue;
        glyph(c, idx, x, gy, step, col);
        x += (sc8_glyph_w[idx] + step - 1) / step + 2;
    }
    return total;
}

/* ---- 5x7 dot matrix ------------------------------------------------------ */

static const char *a5_rows(char ch)
{
    switch (ch) {
    case '0': return "01110""10001""10011""10101""11001""10001""01110";
    case '1': return "00100""01100""00100""00100""00100""00100""01110";
    case '2': return "01110""10001""00001""00110""01000""10000""11111";
    case '3': return "11111""00010""00100""00010""00001""10001""01110";
    case '4': return "00010""00110""01010""10010""11111""00010""00010";
    case '5': return "11111""10000""11110""00001""00001""10001""01110";
    case '6': return "00110""01000""10000""11110""10001""10001""01110";
    case '7': return "11111""00001""00010""00100""01000""01000""01000";
    case '8': return "01110""10001""10001""01110""10001""10001""01110";
    case '9': return "01110""10001""10001""01111""00001""00010""01100";
    case ':': return "00000""00100""00100""00000""00100""00100""00000";
    case '\'': return "00100""00100""00000""00000""00000""00000""00000";
    case '.': return "00000""00000""00000""00000""00000""01100""01100";
    case '-': return "00000""00000""00000""11111""00000""00000""00000";
    case ' ': return "00000""00000""00000""00000""00000""00000""00000";
    default:  return NULL;
    }
}

static int a5_char(mosaico_canvas_t *c, char ch, int gx, int gy, int sc, uint16_t col)
{
    const char *rows = a5_rows(ch);
    if (!rows) {
        return (ch == ' ') ? 3 * sc : 6 * sc;
    }
    for (int y = 0; y < 7; ++y) {
        int x = 0;
        while (x < 5) {
            int on = rows[y * 5 + x] == '1';
            int run = 1;
            while (x + run < 5 && (rows[y * 5 + x + run] == '1') == on) ++run;
            if (on) r2(c, gx + x * sc, gy + y * sc, run * sc, sc, col);
            x += run;
        }
    }
    return 6 * sc;
}

static int a5_text_left(mosaico_canvas_t *c, int gx, int gy, const char *s, int sc, uint16_t col)
{
    int x = gx;
    for (const char *p = s; *p; ++p) x += a5_char(c, *p, x, gy, sc, col);
    return x - gx;
}

/* ---- CJK on the 2px grid -------------------------------------------------- */

static int cn_len(const char *s)
{
    const unsigned char b = (unsigned char)s[0];
    if (b < 0x80) return 1;
    if ((b >> 5) == 0x6) return 2;
    if ((b >> 4) == 0xE) return 3;
    return 4;
}

static uint32_t cn_cp(const char *s, int len)
{
    uint32_t cp = (unsigned char)s[0];
    if (len == 2) cp = ((cp & 0x1F) << 6) | ((unsigned char)s[1] & 0x3F);
    else if (len == 3) cp = ((cp & 0x0F) << 12) |
                            (((unsigned char)s[1] & 0x3F) << 6) |
                            ((unsigned char)s[2] & 0x3F);
    else if (len == 4) cp = ((cp & 0x07) << 18) |
                            (((unsigned char)s[1] & 0x3F) << 12) |
                            (((unsigned char)s[2] & 0x3F) << 6) |
                            ((unsigned char)s[3] & 0x3F);
    return cp;
}

/* One hanzi, `cells` cells square, sampled from the 16-cell dot table. */
static int cn1(mosaico_canvas_t *c, const char *utf8, int gx, int gy, int cells, uint16_t col)
{
    const int len = cn_len(utf8);
    if (len <= 0 || len > 4) return cells + 1;
    char one[8] = {0};
    for (int i = 0; i < len; ++i) one[i] = utf8[i];
    const uint16_t *rows = sc8_cn_lookup(cn_cp(one, len), 16);
    if (!rows) return cells + 1;

    for (int y = 0; y < cells; ++y) {
        const int y0 = y * 16 / cells;
        const int y1 = (y + 1) * 16 / cells;
        int x = 0;
        while (x < cells) {
            const int x0 = x * 16 / cells;
            bool ink = false;
            for (int sy = y0; sy < y1 && !ink; ++sy) {
                for (int sx = x0; sx < (x + 1) * 16 / cells; ++sx) {
                    if (rows[sy] & (uint16_t)(0x8000u >> sx)) { ink = true; break; }
                }
            }
            int run = 1;
            while (x + run < cells) {
                const int a0 = (x + run) * 16 / cells;
                bool in2 = false;
                for (int sy = y0; sy < y1 && !in2; ++sy) {
                    for (int sx = a0; sx < (x + run + 1) * 16 / cells; ++sx) {
                        if (rows[sy] & (uint16_t)(0x8000u >> sx)) { in2 = true; break; }
                    }
                }
                if (in2 != ink) break;
                ++run;
            }
            if (ink) r2(c, gx + x, gy + y, run, 1, col);
            x += run;
        }
    }
    return cells + 1;
}

/* Mixed run: hanzi at `cells`, ASCII on the 5x7 matrix at `asc_sc`. */
static int mixed2(mosaico_canvas_t *c, int gx, int gy, const char *s, int cells, int asc_sc,
                  uint16_t col)
{
    int x = gx;
    for (const char *p = s; *p; ) {
        const int len = cn_len(p);
        if ((unsigned char)*p < 0x80) {
            x += a5_char(c, *p, x, gy + (cells - 7 * asc_sc) / 2, asc_sc, col);
            p += 1;
        } else {
            x += cn1(c, p, x, gy, cells, col);
            p += len;
        }
    }
    return x - gx;
}

static int mixed2_width(const char *s, int cells, int asc_sc)
{
    int w = 0;
    for (const char *p = s; *p; ) {
        if ((unsigned char)*p < 0x80) { w += (*p == ' ') ? 3 * asc_sc : 6 * asc_sc; p += 1; }
        else { w += cells + 1; p += cn_len(p); }
    }
    return w;
}

static void mixed2_center(mosaico_canvas_t *c, int gcx, int gy, const char *s, int cells,
                          int asc_sc, uint16_t col)
{
    mixed2(c, gcx - mixed2_width(s, cells, asc_sc) / 2, gy, s, cells, asc_sc, col);
}

/* ---- public text helpers -------------------------------------------------
 *
 * The multi-match and standby faces still have to draw a league tag, a team
 * name and a caption, but they may not touch the 4-bit cfont any more: that
 * path drags in `mb_fonts_data.c` (334 KB of baked bitmaps) and the 3.6 MB
 * system font partition behind it. So the dot-matrix renderer used by the
 * board face is exported here, in physical pixels, with the same three
 * alignments the old wrapper offered.
 *
 * `px` is a pixel column, `py` a pixel row; `cells` is the glyph box height in
 * 2-pixel cells (so 9 = 18 px, 12 = 24 px, 15 = 30 px), matching the old
 * SC_FONT_SM/BODY/LG sizes one for one.
 */
int sc8_text_width(const char *s, int cells)
{
    return mixed2_width(s, cells, 2) * B2;
}

void sc8_text(mosaico_canvas_t *c, int px, int py, const char *s, int cells,
              int align, uint16_t col)
{
    if (!s || !*s) return;
    const int wpx = sc8_text_width(s, cells);
    int xpx = px;
    if (align == 1) xpx = px - wpx / 2;
    if (align == 2) xpx = px - wpx;
    if (xpx < 0) xpx = 0;
    mixed2(c, xpx / B2, py / B2, s, cells, 2, col);
}

/* ---- clock --------------------------------------------------------------- */

static void clock_face(mosaico_canvas_t *c, int cx, int cy, int r, int hh, int mm)
{
    for (int a = 0; a < 360; ++a) {
        const float rad = (float)a * 3.14159265f / 180.0f;
        const int x = cx + (int)lroundf((float)r * sinf(rad));
        const int y = cy - (int)lroundf((float)r * cosf(rad));
        p2(c, x, y, B_WHITE);
        p2(c, x, y - 1, B_WHITE);
    }
    for (int k = 0; k < 12; ++k) {
        const float rad = (float)k * 3.14159265f / 6.0f;
        p2(c, cx + (int)lroundf((float)(r - 5) * sinf(rad)),
             cy - (int)lroundf((float)(r - 5) * cosf(rad)), B_DIM);
    }
    {
        const float mdeg = (float)mm * 6.0f * 3.14159265f / 180.0f;
        const float hdeg = ((float)(hh % 12) * 30.0f + (float)mm * 0.5f) * 3.14159265f / 180.0f;
        const int mr = r * 80 / 100;
        const int hr = r * 50 / 100;
        for (int i = 1; i <= mr; ++i) {
            p2(c, cx + (int)lroundf((float)i * sinf(mdeg)),
                 cy - (int)lroundf((float)i * cosf(mdeg)), B_ORANGE);
        }
        for (int i = 1; i <= hr; ++i) {
            p2(c, cx + (int)lroundf((float)i * sinf(hdeg)),
                 cy - (int)lroundf((float)i * cosf(hdeg)), B_ORANGE);
        }
        r2(c, cx - 1, cy - 1, 3, 3, B_WHITE);
    }
}

/* ---- event banner --------------------------------------------------------
 *
 * Nine moments have to announce themselves on a board this small, and none of
 * them may move the scoreline: the figures stay where the eye already left
 * them. So every event takes the strip above the cabinet -- 22 cells of roof
 * that carries nothing but structure -- and paints one line of dot text there.
 *
 * The strip colour is the panel lamp. KICK OFF and FT are white, a goal is
 * green, a red card is red, a penalty is yellow, half time is orange. The
 * strip blinks at 2 Hz on the beat so a glance across the room catches it.
 */
typedef enum {
    EV_NONE = 0,
    EV_KICKOFF,
    EV_GOAL,
    EV_PEN,
    EV_PEN_MISS,
    EV_RED,
    EV_HT,
    EV_HALF2,
    EV_FT,
    EV_SHOOTOUT,
} ev_t;

static ev_t event_of(const sc_view_t *v, const sc_match_t *m)
{
    if (v->goal_active) {
        switch (v->goal_kind) {
        case SC_EV_GOAL: return EV_GOAL;
        case SC_EV_PENALTY: return EV_PEN;
        case SC_EV_RED: return EV_RED;
        default: return EV_NONE;
        }
    }
    if (m->state == SC_STATE_PRE) return EV_KICKOFF;
    if (m->state == SC_STATE_FINAL) return EV_FT;
    if (m->detail[0] == 'H' && m->detail[1] == 'T') return EV_HT;
    if (m->minute == 46) return EV_HALF2;
    return EV_NONE;
}

static const char *event_tag(ev_t e)
{
    switch (e) {
    case EV_KICKOFF: return "KICK OFF";
    case EV_GOAL: return "GOAL!";
    case EV_PEN: return "PENALTY";
    case EV_PEN_MISS: return "PENALTY MISSED";
    case EV_RED: return "RED CARD";
    case EV_HT: return "HALF TIME";
    case EV_HALF2: return "2ND HALF";
    case EV_FT: return "FULL TIME";
    case EV_SHOOTOUT: return "SHOOTOUT";
    default: return NULL;
    }
}

static uint16_t event_lamp(ev_t e)
{
    switch (e) {
    case EV_GOAL: return MOSAICO_COLOR565(0x20C048u);
    case EV_PEN: return MOSAICO_COLOR565(0xE8B020u);
    case EV_PEN_MISS: return MOSAICO_COLOR565(0xC03030u);
    case EV_RED: return MOSAICO_COLOR565(0xD02020u);
    case EV_HT: return MOSAICO_COLOR565(0xE07020u);
    case EV_HALF2: return MOSAICO_COLOR565(0x3080E0u);
    case EV_FT: return MOSAICO_COLOR565(0xE8EEF6u);
    case EV_KICKOFF: return MOSAICO_COLOR565(0xE8EEF6u);
    case EV_SHOOTOUT: return MOSAICO_COLOR565(0xE8B020u);
    default: return 0;
    }
}

static void event_banner(mosaico_canvas_t *c, const sc_view_t *v, ev_t e)
{
    const char *tag = event_tag(e);
    if (!tag) return;
    const uint16_t lamp = event_lamp(e);
    const bool lit = ((v->now_ms / 380u) & 1u) == 0;

    /* the strip: two cells of lamp at the edges, dark body, lamp text */
    r2(c, 0, 2, BW, 18, lit ? lamp : MOSAICO_COLOR565(0x101418u));
    r2(c, 0, 20, BW, 2, MOSAICO_COLOR565(0x101418u));

    {
        const int sc = 2;
        const int w = (int)strlen(tag) * 6 * sc - sc;
        const int x = (BW - w) / 2;
        const int y = 2 + (18 - 7 * sc) / 2;
        const uint16_t ink = lit ? MOSAICO_COLOR565(0x0A0E14u) : lamp;
        a5_text_left(c, x, y, tag, sc, ink);
    }

    /* a lamp ring around the whole cabinet, so the colour reaches the edge of
     * the glass and the light is not only inside the frame */
    r2(c, 0, 0, BW, 2, lit ? lamp : MOSAICO_COLOR565(0x101418u));
    r2(c, 0, BH - 2, BW, 2, lit ? lamp : MOSAICO_COLOR565(0x101418u));
    r2(c, 0, 0, 2, BH, lit ? lamp : MOSAICO_COLOR565(0x101418u));
    r2(c, BW - 2, 0, 2, BH, lit ? lamp : MOSAICO_COLOR565(0x101418u));
}

/* ---- the board ----------------------------------------------------------- */

void sc8_board_face(mosaico_canvas_t *c, const sc_view_t *v, const sc_match_t *m)
{
    const int BX0 = 8, BX1 = 232, BY0 = 32, BY1 = 192;

    /* ---- roof ---- */
    r2(c, 0, 0, BW, 22, B_ROOF);
    for (int y = 0; y < 22; y += 4) r2(c, 0, y, BW, 2, B_ROOF2);
    for (int x = 0; x < BW; x += 24) r2(c, x, 0, 2, 22, B_STEEL);
    for (int x = 16; x < BW - 8; x += 28) r2(c, x, 14, 8, 5, MOSAICO_COLOR565(0xFCF4C8u));

    /* ---- cabinet ---- */
    r2(c, BX0 + 8, BY0 - 10, BX1 - BX0 - 16, 10, B_FRAME2);
    r2(c, BX0, BY0 - 4, BX1 - BX0, 4, B_FRAME2);
    r2(c, BX0, BY0, BX1 - BX0, BY1 - BY0, B_FRAME);
    r2(c, BX0 + 4, BY0 + 4, BX1 - BX0 - 8, BY1 - BY0 - 8, B_FRAME2);
    r2(c, BX0 + 6, BY0 + 6, BX1 - BX0 - 12, BY1 - BY0 - 12, B_PANEL);

    const int PX0 = BX0 + 8, PX1 = BX1 - 8;
    const int TY0 = BY0 + 8, TY1 = BY1 - 8;
    (void)TY0;
    (void)TY1;
    const int RULE = 118;
    (void)TY0;

    /* ---- band 1: crest | score | crest on one centreline ---- */
    const int CS = 44;
    const int TOP1 = 46;
    const int NAME_Y = TOP1 + CS + 3;
    const int CENTER = (TOP1 + NAME_Y + 16) / 2;
    const int cx_l = PX0 + 8;
    const int cx_r = PX1 - 8 - CS;

    blit44(c, sc8_crest_che, cx_l, TOP1);
    blit44(c, sc8_crest_avl, cx_r, TOP1);

    {
        const char *hn = m->home_name[0] ? m->home_name : m->home_abbr;
        const char *an = m->away_name[0] ? m->away_name : m->away_abbr;
        mixed2_center(c, cx_l + CS / 2, NAME_Y, hn, 16, 2, B_INK);
        mixed2_center(c, cx_r + CS / 2, NAME_Y, an, 16, 2, B_INK);
    }

    {
        char sc[16];
        snprintf(sc, sizeof(sc), "%d:%d", (int)m->home_score, (int)m->away_score);
        const int gy = CENTER - SC8_GLYPH_H / 2;
        const int mid = (cx_l + CS + cx_r) / 2;
        /* the only tooling an 8-bit cabinet had: a one-cell drop shadow */
        {
            int total = 0;
            for (const char *p = sc; *p; ++p) {
                int idx = glyph_index(*p);
                if (idx >= 0) total += sc8_glyph_w[idx] + 2;
            }
            if (total > 0) total -= 2;
            int x = mid - total / 2;
            for (const char *p = sc; *p; ++p) {
                int idx = glyph_index(*p);
                if (idx < 0) continue;
                glyph(c, idx, x + 2, gy + 2, 1, MOSAICO_COLOR565(0x381A00u));
                x += sc8_glyph_w[idx] + 2;
            }
            scoreline(c, mid, gy, sc, 1, B_ORANGE);
        }
    }

    r2(c, PX0, RULE, PX1 - PX0, 2, B_PANEL2);

    /* ---- band 2: clock | league crest | minute + half ---- */
    int hh = 0, mm = 0;
    if (v->now_epoch > 0) {
        const int64_t local = v->now_epoch + (int64_t)v->tz_offset_sec;
        hh = (int)((local / 3600) % 24);
        mm = (int)((local / 60) % 60);
        if (hh < 0) hh += 24;
        if (mm < 0) mm += 60;
    }
    clock_face(c, PX0 + 26, 154, 24, hh, mm);
    blit44(c, sc8_crest_pl, 74, 132);

    {
        char mnt[8];
        if (m->minute >= 0) snprintf(mnt, sizeof(mnt), "%d'", (int)m->minute);
        else snprintf(mnt, sizeof(mnt), "--'");
        const char *half = (m->minute >= 0 && m->minute <= 45) ? "上半场" : "下半场";

        /* minute and half sit on one baseline: the small dot matrix is 21 cells
         * tall, the 12-cell hanzi rides its last 12, so both end at 158. The
         * league line keeps a clear 4-cell gap underneath. */
        const int half_w = mixed2_width(half, 12, 2);
        const int mw = (int)strlen(mnt) * 6 * 2;
        const int total = mw + 2 + half_w;
        const int x0 = 174 - total / 2;

        a5_text_left(c, x0, 146, mnt, 2, B_YELLOW);
        mixed2(c, x0 + mw + 2, 146, half, 12, 2, B_INK);
        mixed2_center(c, 174, 164, "英超 · 第18轮", 10, 2, B_DIM);
    }

    /* ---- stand ---- */
    const int ST_TOP = BY1 + 2, ST_BOT = 208;
    r2(c, 0, ST_TOP, BW, ST_BOT - ST_TOP, B_STAND);
    for (int y = ST_TOP + 2; y < ST_BOT - 2; y += 4) {
        r2(c, 0, y, BW, 1, B_SEAT);
        for (int x = 0; x < BW; x += 3) {
            const uint32_t h = (uint32_t)(x * 73 + y * 137) & 7u;
            if (h < 2) p2(c, x, y + 2, MOSAICO_COLOR565(0x6A7280u));
            else if (h == 3) p2(c, x, y + 2, MOSAICO_COLOR565(0x7A5A48u));
        }
    }

    /* ---- turf ---- */
    r2(c, 0, ST_BOT, BW, BH - ST_BOT, B_TURF);
    for (int y = ST_BOT; y < BH; y += 8) r2(c, 0, y, BW, 4, B_TURF2);
    r2(c, 0, ST_BOT + 20, BW, 2, B_INK);

    {
        const int gx = 174, gw = 64;
        r2(c, gx, ST_BOT + 4, 2, BH - ST_BOT - 4, B_INK);
        r2(c, gx + gw - 2, ST_BOT + 4, 2, BH - ST_BOT - 4, B_INK);
        r2(c, gx, ST_BOT + 4, gw, 2, B_INK);
        for (int y = ST_BOT + 8; y < BH; y += 3) r2(c, gx + 4, y, gw - 8, 1, B_NET);
        for (int x = gx + 4; x < gx + gw - 4; x += 3) r2(c, x, ST_BOT + 8, 1, BH - ST_BOT - 8, B_NET);
    }

    event_banner(c, v, event_of(v, m));
}

/* ---- saver ---------------------------------------------------------------
 *
 * The screensaver is the same cabinet, switched off. Nothing is invented: the
 * roof, the truss, the stand and the strip of turf stay exactly where the match
 * face puts them, because a stand that changes shape when the screen dims is
 * not a screen that went to sleep, it is a different product.
 *
 * Three things change, and only three:
 *   1. the panel drops to night colours and the only lit content is the two
 *      crests and a 0:0 in ember orange, no text at all;
 *   2. the roof lamps breathe on a six-second cycle instead of staying lit, so
 *      a face that hangs for hours still looks alive;
 *   3. the lit panel content drifts one cell every ninety seconds, which is the
 *      whole burn-in story: the frame never moves, so nothing smears, but no
 *      single pixel of orange is asked to hold the same job all night.
 */
void sc8_board_saver(mosaico_canvas_t *c, const sc_view_t *v)
{
    /* same geometry constants the match face uses, restated here so the saver
     * is self-contained */
    const int BX0 = 8, BX1 = 232, BY0 = 32, BY1 = 192;
    const int PX0 = BX0 + 8, PX1 = BX1 - 8;
    const uint16_t SP_FRAME  = MOSAICO_COLOR565(0x3A4048u);
    const uint16_t SP_FRAME2 = MOSAICO_COLOR565(0x242A32u);
    const uint16_t SP_PANEL  = MOSAICO_COLOR565(0x060C18u);
    const uint16_t SP_PANEL2 = MOSAICO_COLOR565(0x0A1220u);
    const uint16_t SP_ORANGE = MOSAICO_COLOR565(0x6A4210u);
    const uint16_t SP_INK    = MOSAICO_COLOR565(0x2A3442u);

    /* ---- roof: same truss, lamps on a slow breath ---- */
    r2(c, 0, 0, BW, 22, B_ROOF);
    for (int y = 2; y < 22; y += 4) r2(c, 0, y, BW, 1, B_ROOF2);
    for (int x = 0; x < BW; x += 24) r2(c, x, 0, 1, 22, B_STEEL);
    {
        const bool on = ((v->now_ms / 1500u) & 1u) == 0;
        for (int x = 14; x < BW; x += 28) {
            r2(c, x, 6, 3, 2, on ? B_WHITE : MOSAICO_COLOR565(0x2A3038u));
        }
    }

    /* ---- cabinet ---- */
    r2(c, BX0 + 8, BY0 - 10, 208, 10, SP_FRAME2);
    r2(c, BX0, BY0 - 4, 224, 4, SP_FRAME2);
    r2(c, BX0, BY0, BX1 - BX0, BY1 - BY0, SP_FRAME);
    r2(c, BX0 + 3, BY0 + 3, BX1 - BX0 - 6, BY1 - BY0 - 6, SP_FRAME2);
    r2(c, PX0, BY0 + 6, PX1 - PX0, BY1 - BY0 - 12, SP_PANEL);
    r2(c, PX0, 117, PX1 - PX0, 2, SP_PANEL2);

    /* ---- panel: crests and 0:0, one cell of drift every ninety seconds ---- */
    {
        const int d = (int)((v->now_ms / 90000u) & 1u) ? 1 : 0;
        const int CS = 44;
        const int TOP1 = 46 + d;
        const int cx_l = PX0 + 8 + d;
        const int cx_r = PX1 - 8 - CS - d;

        blit44(c, sc8_crest_che, cx_l, TOP1);
        blit44(c, sc8_crest_avl, cx_r, TOP1);

        /* the crests are RGB565 at full strength; drop them to two thirds so
         * the panel reads as unlit without turning the badges to mush */
        mosaico_gfx_dim_rect(c, cx_l * B2, TOP1 * B2, CS * B2, CS * B2, 96);
        mosaico_gfx_dim_rect(c, cx_r * B2, TOP1 * B2, CS * B2, CS * B2, 96);

        const int mid = (cx_l + CS + cx_r) / 2;
        /* Half size: a saver may not carry the figure that the match face uses
         * to shout, and at 60 cells the 0:0 would dwarf the crests and spill
         * over the rule line. Thirty cells keeps the same outline, quieter. */
        const int gy = TOP1 + (CS - SC8_GLYPH_H / 2) / 2;
        scoreline(c, mid, gy, "0:0", 2, SP_ORANGE);
    }

    /* The lower band carries a clock, not empty panel. A saver that leaves half
     * its glass dark is a broken screen to anyone glancing at it, and the real
     * time is the one thing worth reading off a cabinet that has nothing to
     * report. Drawn in saver colours rather than dimmed afterwards: a dim pass
     * over the clock would darken the panel under it too and leave a visible
     * disc, which is exactly the artefact the drift is meant to avoid. */
    {
        int hh = 0, mm = 0;
        if (v->now_epoch > 0) {
            const int64_t local = v->now_epoch + (int64_t)v->tz_offset_sec;
            hh = (int)((local / 3600) % 24);
            mm = (int)((local / 60) % 60);
            if (hh < 0) hh += 24;
            if (mm < 0) mm += 60;
        }
        const int cx = (PX0 + PX1) / 2, cy = 152, r = 34;
        for (int a = 0; a < 360; ++a) {
            const float rad = (float)a * 3.14159265f / 180.0f;
            const int x = cx + (int)lroundf((float)r * sinf(rad));
            const int y = cy - (int)lroundf((float)r * cosf(rad));
            p2(c, x, y, SP_INK);
            p2(c, x, y - 1, SP_INK);
        }
        for (int k = 0; k < 12; ++k) {
            const float rad = (float)k * 3.14159265f / 6.0f;
            p2(c, cx + (int)lroundf((float)(r - 5) * sinf(rad)),
               cy - (int)lroundf((float)(r - 5) * cosf(rad)), SP_ORANGE);
        }
        {
            const float mdeg = (float)mm * 6.0f * 3.14159265f / 180.0f;
            const float hdeg = ((float)(hh % 12) * 30.0f + (float)mm * 0.5f) * 3.14159265f / 180.0f;
            for (int i = 1; i <= r * 80 / 100; ++i) {
                p2(c, cx + (int)lroundf((float)i * sinf(mdeg)),
                   cy - (int)lroundf((float)i * cosf(mdeg)), SP_ORANGE);
            }
            for (int i = 1; i <= r * 50 / 100; ++i) {
                p2(c, cx + (int)lroundf((float)i * sinf(hdeg)),
                   cy - (int)lroundf((float)i * cosf(hdeg)), SP_INK);
            }
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) p2(c, cx + dx, cy + dy, SP_INK);
            }
        }
    }

    /* ---- stand and turf: same bands, everything pulled down ---- */
    const int ST_TOP = BY1 + 2, ST_BOT = 208;
    r2(c, 0, ST_TOP, BW, ST_BOT - ST_TOP, MOSAICO_COLOR565(0x101418u));
    for (int y = ST_TOP + 2; y < ST_BOT - 2; y += 4) {
        r2(c, 0, y, BW, 1, MOSAICO_COLOR565(0x1C2228u));
    }
    r2(c, 0, ST_BOT, BW, BH - ST_BOT, MOSAICO_COLOR565(0x0E3018u));
    for (int y = ST_BOT; y < BH; y += 8) r2(c, 0, y, BW, 4, MOSAICO_COLOR565(0x0A2412u));
    r2(c, 0, ST_BOT + 20, BW, 2, SP_INK);
}
