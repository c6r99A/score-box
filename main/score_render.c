/* Score Box — composition for the 480x480 panel.
 *
 * This is a match hanger for eight clubs, not a league browser. The screen
 * picks its own state from what is on today:
 *
 *   IDLE   a dim ambience screen: clock, the next kickoff, eight crests.
 *   MATCH  one match full-bleed, or two matches stacked when two clubs of the
 *          eight play at the same time (never more: the owner asked for two).
 *   GOAL   the panel is taken over for eight seconds after a goal.
 *
 * Everything drifts by whole pixels, large areas stay near-black and the guard
 * can dim or collapse the layout, so an overnight session cannot burn the
 * AMOLED in.
 */
#include "score_render.h"
#include "score_font.h"
#include "score_net.h"

#include <stdio.h>
#include <string.h>

#define SC_C_BG      MOSAICO_COLOR565(0x05070Au)
#define SC_C_CARD    MOSAICO_COLOR565(0x0C1119u)
#define SC_C_LINE    MOSAICO_COLOR565(0x1B2330u)
#define SC_C_TEXT    MOSAICO_COLOR565(0xE4EAF2u)
#define SC_C_MUTED   MOSAICO_COLOR565(0x76828Fu)
#define SC_C_LIVE    MOSAICO_COLOR565(0x2FD07Au)
#define SC_C_GOAL    MOSAICO_COLOR565(0xF2B33Du)
#define SC_C_ACCENT  MOSAICO_COLOR565(0x5B93E8u)

#define SC_CX (SC_LCD_W / 2)

/* A match starts to matter twenty minutes before kickoff. */
#define SC_PRE_WINDOW_SEC 1200

/* ---- text helpers ------------------------------------------------------ */

static void clock_text(int64_t epoch, int32_t tz_offset_sec, char *out, size_t cap)
{
    if (epoch <= 0) {
        snprintf(out, cap, "--:--");
        return;
    }
    int64_t local = epoch + tz_offset_sec;
    int64_t day = local % 86400;
    if (day < 0) day += 86400;
    snprintf(out, cap, "%02d:%02d", (int)(day / 3600), (int)((day % 3600) / 60));
}

/* "还有 2 小时 5 分" / "还有 18 分" / "马上开球" */
static void countdown_text(int64_t secs, char *out, size_t cap)
{
    if (secs <= 0) {
        snprintf(out, cap, "马上开球");
    } else if (secs < 120) {
        snprintf(out, cap, "还有 %d 秒", (int)secs);
    } else if (secs < 3600) {
        snprintf(out, cap, "还有 %d 分", (int)(secs / 60));
    } else {
        snprintf(out, cap, "还有 %d 小时 %d 分",
                 (int)(secs / 3600), (int)((secs % 3600) / 60));
    }
}

static const char *status_text(const sc_match_t *m, int32_t tz_offset_sec,
                               char *buf, size_t cap)
{
    if (m->state == SC_STATE_LIVE) {
        if (m->detail[0]) return m->detail;
        return "直播中";
    }
    if (m->state == SC_STATE_FINAL) {
        return m->detail[0] ? m->detail : "完场";
    }
    clock_text(m->start_epoch, tz_offset_sec, buf, cap);
    return buf;
}

static uint16_t status_color(const sc_match_t *m)
{
    return m->state == SC_STATE_LIVE ? SC_C_LIVE
         : m->state == SC_STATE_FINAL ? SC_C_MUTED
                                      : SC_C_ACCENT;
}

/* ---- what deserves the panel ------------------------------------------- */

static bool pre_is_near(const sc_match_t *m, const sc_view_t *v)
{
    if (m->state != SC_STATE_PRE) return false;
    /* Without a synced clock every scheduled match is shown: better an extra
     * 0-0 than a silently missed kickoff. */
    if (v->now_epoch <= 0 || m->start_epoch <= 0) return true;
    const int64_t delta = m->start_epoch - v->now_epoch;
    return delta <= SC_PRE_WINDOW_SEC && delta > -5400;
}

static int collect(const sc_view_t *v, int *idx, int cap)
{
    const sc_board_t *b = v->board;
    int n = 0;
    for (int pass = 0; pass < 3 && n < cap; ++pass) {
        for (int i = 0; i < b->count && n < cap; ++i) {
            if (v->skip_mask & (1u << i)) continue;
            const sc_match_t *m = &b->m[i];
            bool take = false;
            if (pass == 0) take = m->state == SC_STATE_LIVE;
            else if (pass == 1) take = pre_is_near(m, v);
            else take = m->state == SC_STATE_FINAL;
            if (take) idx[n++] = i;
        }
    }
    return n;
}

/* ---- IDLE: the ambience / screen-saver face ---------------------------- */

/* 一张徽画在 (cx, cy)：有缓存就按 52→size 最近邻落点，没缓存就画暗环加缩写。
 * 两条分支占同样大小的位置，屏幕上永远不会出现「这一格空着」。 */
static void draw_crest(mosaico_canvas_t *c, const char *id, const char *abbr,
                       int cx, int cy, int size)
{
    const uint16_t *px = sc_crest_get(id);
    if (px) {
        /* The .raw is flattened onto the page background (0x05070A), so on a
         * lighter card that square would show as a box. Chroma-key it out:
         * pixels that are still the page background simply do not get drawn. */
        const int half = size / 2;
        for (int y = 0; y < size; ++y) {
            const uint16_t *row = px + ((y * SC_CREST_PX) / size) * SC_CREST_PX;
            const int out_y = cy - half + y;
            for (int x = 0; x < size; ++x) {
                const uint16_t p = row[(x * SC_CREST_PX) / size];
                const int r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
                if (r <= 0 && g <= 1 && b <= 1) continue; /* page background */
                mosaico_gfx_pixel(c, cx - half + x, out_y, p, 255);
            }
        }
        return;
    }
    mosaico_gfx_fill_circle(c, (float)cx, (float)cy, (float)(size / 2), SC_C_LINE, 140);
    sc_font_draw_aligned(c, SC_FONT_SM, cx - size / 2, cy - 9, size,
                         MOSAICO_ALIGN_CENTER, abbr, SC_C_MUTED, 180);
}

static void draw_crests(mosaico_canvas_t *c, int x0, int y0)
{
    const sc_team_t *teams = sc_teams();
    for (int i = 0; i < SC_TEAM_COUNT; ++i) {
        const int col = i % 4;
        const int row = i / 4;
        draw_crest(c, teams[i].espn_id, teams[i].abbr,
                   x0 + 120 + col * 78, y0 + 340 + row * 62, 54);
    }
}

/* One team drawn from a shared left baseline: crest, then name right beside it.
 * Both sides of a fixture use the same baseline so the badges line up in a
 * column instead of drifting with the length of each name. */
static void draw_team_at(mosaico_canvas_t *c, const char *id, const char *abbr,
                         const char *name, int start, int cy, int crest, int gap)
{
    int name_w = sc_font_measure(SC_FONT_LG, name);
    if (name_w < 1) name_w = 1;
    draw_crest(c, id, abbr, start + crest / 2, cy, crest);
    const int top = cy - 15;
    sc_font_draw_aligned(c, SC_FONT_LG, start + crest + gap, top, name_w + 24,
                         MOSAICO_ALIGN_LEFT, name, SC_C_TEXT, 250);
}

static int team_block_width(const char *name, int crest, int gap)
{
    int name_w = sc_font_measure(SC_FONT_LG, name);
    if (name_w < 1) name_w = 1;
    return crest + gap + name_w;
}

static void draw_idle(mosaico_canvas_t *c, const sc_view_t *v, int x0, int y0)
{
    const sc_board_t *b = v->board;
    char buf[40];
    char buf2[96];

    clock_text(v->now_epoch, v->tz_offset_sec, buf, sizeof(buf));
    sc_font_draw_aligned(c, SC_FONT_HERO, x0 + 60, y0 + 132, SC_LCD_W - 120,
                         MOSAICO_ALIGN_CENTER, buf, SC_C_TEXT, 205);

    /* The nearest upcoming match becomes the subtitle of the saver. */
    const sc_match_t *next = NULL;
    if (v->now_epoch > 0) {
        for (int i = 0; i < b->count; ++i) {
            const sc_match_t *m = &b->m[i];
            if (m->state != SC_STATE_PRE || m->start_epoch <= 0) continue;
            if (m->start_epoch + 3600 < v->now_epoch) continue;
            if (!next || m->start_epoch < next->start_epoch) next = m;
        }
    }

    if (next) {
        snprintf(buf2, sizeof(buf2), "%s  vs  %s", next->home_abbr, next->away_abbr);
        sc_font_draw_aligned(c, SC_FONT_LG, x0 + 40, y0 + 236, SC_LCD_W - 80,
                             MOSAICO_ALIGN_CENTER, buf2, SC_C_TEXT, 220);
        clock_text(next->start_epoch, v->tz_offset_sec, buf, sizeof(buf));
        int64_t left = next->start_epoch - v->now_epoch;
        char cd[32];
        countdown_text(left, cd, sizeof(cd));
        snprintf(buf2, sizeof(buf2), "%s 开球 · %s", buf, cd);
        sc_font_draw_aligned(c, SC_FONT_SM, x0 + 40, y0 + 278, SC_LCD_W - 80,
                             MOSAICO_ALIGN_CENTER, buf2, SC_C_ACCENT, 210);
    } else {
        sc_font_draw_aligned(c, SC_FONT_LG, x0 + 40, y0 + 240, SC_LCD_W - 80,
                             MOSAICO_ALIGN_CENTER, "待命中", SC_C_MUTED, 200);
        sc_font_draw_aligned(c, SC_FONT_SM, x0 + 40, y0 + 280, SC_LCD_W - 80,
                             MOSAICO_ALIGN_CENTER,
                             v->network_online ? "盯着 8 支球队，开赛自动亮起"
                                               : "网络断开，正在重连",
                             v->network_online ? SC_C_MUTED : SC_C_GOAL, 190);
    }

    draw_crests(c, x0, y0);
}

/* ---- MATCH: one match, full bleed -------------------------------------- */

static void draw_single(mosaico_canvas_t *c, const sc_view_t *v,
                        const sc_match_t *m, int x0, int y0)
{
    char buf[32];
    char score[16];
    const int w = SC_LCD_W - 120;

    sc_font_draw_aligned(c, SC_FONT_SM, x0 + 60, y0 + 84, w, MOSAICO_ALIGN_CENTER,
                         m->league_tag, SC_C_ACCENT, 210);

    const char *st = status_text(m, v->tz_offset_sec, buf, sizeof(buf));
    sc_font_draw_aligned(c, SC_FONT_SM, x0 + 60, y0 + 112, w, MOSAICO_ALIGN_CENTER,
                         st, status_color(m), 255);

    const int bw_h = team_block_width(m->home_name, 64, 12);
    const int bw_a = team_block_width(m->away_name, 64, 12);
    const int bw = bw_h > bw_a ? bw_h : bw_a;
    int start = x0 + (SC_LCD_W - bw) / 2;
    if (start < 26) start = 26;

    draw_team_at(c, m->home_id, m->home_abbr, m->home_name, start, y0 + 158, 64, 12);

    snprintf(score, sizeof(score), "%d - %d", (int)m->home_score, (int)m->away_score);
    sc_font_draw_aligned(c, SC_FONT_HERO, x0 + 40, y0 + 200, SC_LCD_W - 80,
                         MOSAICO_ALIGN_CENTER, score,
                         m->state == SC_STATE_LIVE ? SC_C_TEXT : SC_C_MUTED, 255);

    draw_team_at(c, m->away_id, m->away_abbr, m->away_name, start, y0 + 318, 64, 12);

    /* A live match says so twice: the colour and a warm dot under the score. */
    if (m->state == SC_STATE_LIVE) {
        mosaico_gfx_fill_circle(c, (float)(x0 + SC_CX), (float)(y0 + 291), 4.0f,
                                SC_C_LIVE, 210);
    }
}

/* ---- MATCH: two matches at once --------------------------------------- */

static void draw_dual_card(mosaico_canvas_t *c, const sc_view_t *v,
                           const sc_match_t *m, int x, int y, int w, int h)
{
    char buf[24];
    char num[8];

    mosaico_gfx_fill_round_rect(c, x, y, w, h, 22, SC_C_CARD);

    sc_font_draw(c, SC_FONT_SM, x + 20, y + 10, m->league_tag, SC_C_ACCENT, 200);
    const char *st = status_text(m, v->tz_offset_sec, buf, sizeof(buf));
    sc_font_draw_aligned(c, SC_FONT_SM, x + w - 128, y + 10, 108,
                         MOSAICO_ALIGN_RIGHT, st, status_color(m), 255);

    /* One team per row, score flushed right — the layout people already read
     * on every other scores app, and the only one that fits Chinese names. */
    const int head = 34;
    const int row_h = (h - head) / 2;
    for (int i = 0; i < 2; ++i) {
        const bool home = (i == 0);
        const int cy = y + head + row_h / 2 + i * row_h;
        draw_crest(c, home ? m->home_id : m->away_id,
                   home ? m->home_abbr : m->away_abbr, x + 36, cy, 36);
        sc_font_draw_aligned(c, SC_FONT_LG, x + 60, cy - 15, w - 132,
                             MOSAICO_ALIGN_LEFT,
                             home ? m->home_name : m->away_name, SC_C_TEXT, 250);
        snprintf(num, sizeof(num), "%d",
                 (int)(home ? m->home_score : m->away_score));
        sc_font_draw_aligned(c, SC_FONT_LG, x + w - 58, cy - 15, 38,
                             MOSAICO_ALIGN_RIGHT, num,
                             m->state == SC_STATE_LIVE ? SC_C_TEXT : SC_C_MUTED, 255);
    }
}

static void draw_dual(mosaico_canvas_t *c, const sc_view_t *v,
                      const sc_match_t *a, const sc_match_t *b, int x0, int y0)
{
    const int w = 340;
    const int h = 160;
    const int x = x0 + (SC_LCD_W - w) / 2;
    draw_dual_card(c, v, a, x, y0 + 76, w, h);
    draw_dual_card(c, v, b, x, y0 + 246, w, h);
}

/* ---- GOAL: the eight-second takeover ---------------------------------- */

static void draw_goal(mosaico_canvas_t *c, const sc_view_t *v, int x0, int y0)
{
    char score[16];
    mosaico_gfx_fill_circle(c, (float)(x0 + SC_CX), (float)(y0 + 240), 198.0f,
                            SC_C_CARD, 255);
    mosaico_gfx_fill_circle(c, (float)(x0 + SC_CX), (float)(y0 + 74), 9.0f,
                            SC_C_GOAL, 255);

    /* Who scored, at a glance: the badge leads, the words follow. */
    draw_crest(c, v->goal_team_id, "", x0 + SC_CX, y0 + 146, 88);

    sc_font_draw_aligned(c, SC_FONT_HERO, x0 + 40, y0 + 200, SC_LCD_W - 80,
                         MOSAICO_ALIGN_CENTER, "进球！", SC_C_GOAL, 255);

    sc_font_draw_aligned(c, SC_FONT_LG, x0 + 40, y0 + 292, SC_LCD_W - 80,
                         MOSAICO_ALIGN_CENTER, v->goal_team, SC_C_TEXT, 255);

    snprintf(score, sizeof(score), "%d - %d", (int)v->goal_home, (int)v->goal_away);
    sc_font_draw_aligned(c, SC_FONT_DIGIT, x0 + 40, y0 + 330, SC_LCD_W - 80,
                         MOSAICO_ALIGN_CENTER, score, SC_C_TEXT, 255);

    sc_font_draw_aligned(c, SC_FONT_SM, x0 + 40, y0 + 392, SC_LCD_W - 80,
                         MOSAICO_ALIGN_CENTER, "继续盯着", SC_C_MUTED, 200);
}

/* ---- guard faces ------------------------------------------------------- */

static void draw_saver_face(mosaico_canvas_t *c, const sc_view_t *v, int x0, int y0)
{
    const sc_board_t *b = v->board;
    const sc_match_t *live = NULL;
    for (int i = 0; i < b->count; ++i) {
        if (b->m[i].state == SC_STATE_LIVE) { live = &b->m[i]; break; }
    }
    if (live) {
        char score[24];
        snprintf(score, sizeof(score), "%d - %d", (int)live->home_score,
                 (int)live->away_score);
        char names[48];
        snprintf(names, sizeof(names), "%s  %s", live->home_abbr, live->away_abbr);
        sc_font_draw_aligned(c, SC_FONT_BODY, x0 + 40, y0 + 196, SC_LCD_W - 80,
                             MOSAICO_ALIGN_CENTER, names, SC_C_MUTED, 200);
        sc_font_draw_aligned(c, SC_FONT_HERO, x0 + 20, y0 + 224, SC_LCD_W - 40,
                             MOSAICO_ALIGN_CENTER, score, SC_C_TEXT, 220);
    } else {
        char buf[16];
        clock_text(v->now_epoch, v->tz_offset_sec, buf, sizeof(buf));
        sc_font_draw_aligned(c, SC_FONT_HERO, x0 + 60, y0 + 190, SC_LCD_W - 120,
                             MOSAICO_ALIGN_CENTER, buf, SC_C_MUTED, 190);
    }
}

static void draw_deep_face(mosaico_canvas_t *c, int x0, int y0)
{
    /* Near-black field, one small drifting dot: the lowest-emission state that
     * still proves the device is alive. */
    mosaico_gfx_fill_circle(c, (float)(x0 + SC_CX), (float)(y0 + SC_LCD_H / 2),
                            3.0f, SC_C_LINE, 255);
}

void sc_render(mosaico_canvas_t *c, const sc_view_t *v)
{
    if (!c || !v || !v->board) return;
    const int x0 = v->dx;
    const int y0 = v->dy;

    mosaico_canvas_clear(c, SC_C_BG);

    /* The takeover outranks every other state and the guard. */
    if (v->goal_active) {
        draw_goal(c, v, x0, y0);
        return;
    }

    if (v->guard_mode == SC_GUARD_DEEP) {
        draw_deep_face(c, x0, y0);
        mosaico_gfx_dim_rect(c, 0, 0, SC_LCD_W, SC_LCD_H, 180);
        return;
    }
    if (v->guard_mode == SC_GUARD_SAVER) {
        draw_saver_face(c, v, x0, y0);
        mosaico_gfx_dim_rect(c, 0, 0, SC_LCD_W, SC_LCD_H, sc_guard_dim_alpha(v->guard_mode));
        return;
    }

    int idx[2];
    const int n = collect(v, idx, 2);

    if (v->board->count == 0 || n == 0) {
        draw_idle(c, v, x0, y0);
    } else if (n == 1) {
        draw_single(c, v, &v->board->m[idx[0]], x0, y0);
    } else {
        draw_dual(c, v, &v->board->m[idx[0]], &v->board->m[idx[1]], x0, y0);
    }

    /* One status line at the top, clear of the rounded corners: a dead link
     * outranks a feed whose clock stopped, but both get said out loud. */
    const char *warn = NULL;
    if (!v->network_online) warn = "断网";
    else if (v->data_stale) warn = "数据滞后";
    if (warn) {
        sc_font_draw_aligned(c, SC_FONT_SM, x0 + 40, y0 + 44, SC_LCD_W - 80,
                             MOSAICO_ALIGN_CENTER, warn, SC_C_GOAL, 200);
    }

    if (v->guard_mode == SC_GUARD_DIM) {
        mosaico_gfx_dim_rect(c, 0, 0, SC_LCD_W, SC_LCD_H, sc_guard_dim_alpha(v->guard_mode));
    }
}

void sc_render_black(mosaico_canvas_t *c)
{
    if (c) mosaico_canvas_clear(c, SC_C_BG);
}

int sc_page_count(const sc_board_t *b)
{
    (void)b;
    return 1;
}
