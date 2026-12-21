/* Score Box — composition and app-integration tests.
 *
 * Renders real frames into memory, checks that the burn-in guard actually
 * moves the picture and dims it, then drives the app end to end: ingest a live
 * scoreboard, ingest a goal, and confirm the alert and banner fire exactly once.
 * Frames are also written as PPM so the previews can be reviewed. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mosaico_gfx.h"
#include "score_alert.h"
#include "score_app.h"
#include "score_font.h"
#include "score_model.h"
#include "score_render.h"
#include "score8_render.h"

#ifndef SCORE_TEST_OUT
#define SCORE_TEST_OUT "."
#endif

static char *load(const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", SCORE_TEST_FIXTURES, name);
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    fseek(f, 0, SEEK_END);
    const long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)len + 1u);
    assert(buf);
    const size_t got = fread(buf, 1, (size_t)len, f);
    fclose(f);
    buf[got] = '\0';
    return buf;
}

static void put565(FILE *f, uint16_t px)
{
    const uint8_t r = (uint8_t)(((px >> 11) & 0x1Fu) * 255u / 31u);
    const uint8_t g = (uint8_t)(((px >> 5) & 0x3Fu) * 255u / 63u);
    const uint8_t b = (uint8_t)((px & 0x1Fu) * 255u / 31u);
    fputc(r, f);
    fputc(g, f);
    fputc(b, f);
}

static void dump_app(const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", SCORE_TEST_OUT, name);
    FILE *f = fopen(path, "wb");
    assert(f);
    fprintf(f, "P6\n%d %d\n255\n", SC_LCD_W, SC_LCD_H);
    for (int y = 0; y < SC_LCD_H; ++y) {
        for (int x = 0; x < SC_LCD_W; ++x) put565(f, sc_app_fb_pixel(x, y));
    }
    fclose(f);
}

static void dump_fb(const char *name, const uint16_t *fb)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", SCORE_TEST_OUT, name);
    FILE *f = fopen(path, "wb");
    assert(f);
    fprintf(f, "P6\n%d %d\n255\n", SC_LCD_W, SC_LCD_H);
    for (int i = 0; i < SC_LCD_W * SC_LCD_H; ++i) put565(f, fb[i]);
    fclose(f);
}

static uint16_t rgb565(int r, int g, int b)
{
    return (uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3));
}

/* Writes the 480x480 frame plus a 60 px strip underneath carrying the six
 * lamps, so the chase never covers anything on screen. */
static void dump_fb_led(const char *name, const uint16_t *fb, const uint16_t led[6])
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", SCORE_TEST_OUT, name);
    FILE *f = fopen(path, "wb");
    assert(f);
    fprintf(f, "P6\n%d %d\n255\n", SC_LCD_W, SC_LCD_H + 60);
    for (int i = 0; i < SC_LCD_W * SC_LCD_H; ++i) put565(f, fb[i]);
    for (int y = 0; y < 60; ++y) {
        for (int x = 0; x < SC_LCD_W; ++x) {
            uint16_t px = rgb565(6, 8, 12);
            for (int k = 0; k < 6; ++k) {
                const int x0 = 12 + k * 80;
                if (x >= x0 && x < x0 + 56 && y >= 14 && y < 46) px = led[k];
            }
            put565(f, px);
        }
    }
    fclose(f);
}

/* A frame-by-frame run of the goal takeover, with a running copy of the LED
 * rule from score_led.c painted along the bottom edge. The host build has no
 * RMT, so the chase can only be reviewed this way -- but it is the same rule:
 * 1.5 s of chase in the scoring side's colour, then "the strip is the score". */
static void dump_goal_seq(mosaico_canvas_t *c, uint16_t *fb, sc_view_t *v)
{
    static const int HOME[3] = { 190, 92, 18 };
    static const int AWAY[3] = { 24, 128, 190 };
    static const int HOT[3] = { 60, 200, 255 };   /* Real Madrid scored: away side */

    v->goal_active = true;
    v->goal_kind = 0;
    v->goal_home = 1;
    v->goal_away = 2;
    snprintf(v->goal_team, sizeof(v->goal_team), "%s", "皇家马德里");
    snprintf(v->goal_team_id, sizeof(v->goal_team_id), "%s", "86");
    v->goal_minute = 63;
    v->dx = 0;
    v->dy = 0;
    v->guard_mode = SC_GUARD_NORMAL;

    for (int f = 0; f < 48; ++f) {
        const int t = f * 60;          /* ms since the goal */
        v->now_ms = 1000u + (uint32_t)t;
        sc8_render(c, v);

        const int h = (v->goal_home > 3) ? 3 : v->goal_home;
        const int a = (v->goal_away > 3) ? 3 : v->goal_away;
        const int head = (t < 1500) ? (t / 110) % 6 : -1;

        uint16_t led[6];
        for (int i = 0; i < 6; ++i) {
            int r, g, b;
            if (head >= 0) {
                const int d = (i - head + 6) % 6;
                if (d == 0) { r = HOT[0]; g = HOT[1]; b = HOT[2]; }
                else if (d == 1) { r = 28; g = 94; b = 120; }
                else { r = 12; g = 34; b = 44; }
            } else if (i < 3) {
                const bool lit = (i < h);
                r = lit ? HOME[0] : 10; g = lit ? HOME[1] : 10; b = lit ? HOME[2] : 12;
            } else {
                const bool lit = ((i - 3) < a);
                r = lit ? AWAY[0] : 10; g = lit ? AWAY[1] : 10; b = lit ? AWAY[2] : 12;
            }
            led[i] = rgb565(r, g, b);
        }

        char name[24];
        snprintf(name, sizeof(name), "seq_%02d", f);
        dump_fb_led(name, fb, led);
    }

    v->goal_active = false;

    /* Falling back to the match card, which is where the takeover hands off. */
    for (int f = 0; f < 12; ++f) {
        v->now_ms = 1000u + 2880u + (uint32_t)f * 80u;
        sc8_render(c, v);
        uint16_t led[6];
        for (int i = 0; i < 6; ++i) {
            const bool home_side = (i < 3);
            const bool lit = home_side ? (i < 1) : ((i - 3) < 3);
            const int *col = home_side ? HOME : AWAY;
            led[i] = lit ? rgb565(col[0], col[1], col[2]) : rgb565(10, 10, 12);
        }
        char name[24];
        snprintf(name, sizeof(name), "seq_%02d", 48 + f);
        dump_fb_led(name, fb, led);
    }
}

static void fill_board(sc_board_t *b)
{
    sc_board_init(b);
    sc_match_t *a = &b->m[0];
    memset(a, 0, sizeof(*a));
    strcpy(a->id, "401882763");
    a->league_idx = 1;
    strcpy(a->league_tag, "西甲");
    strcpy(a->home_abbr, "拉科");
    strcpy(a->away_abbr, "皇马");
    strcpy(a->home_name, "拉科鲁尼亚");
    strcpy(a->away_name, "皇家马德里");
    strcpy(a->home_id, "90");
    strcpy(a->away_id, "86");
    a->home_score = 1;
    a->away_score = 2;
    a->state = SC_STATE_LIVE;
    strcpy(a->detail, "63'");
    a->minute = 63;

    sc_match_t *c = &b->m[1];
    memset(c, 0, sizeof(*c));
    strcpy(c->id, "401882800");
    c->league_idx = 0;
    strcpy(c->league_tag, "英超");
    strcpy(c->home_abbr, "曼城");
    strcpy(c->away_abbr, "阿森纳");
    strcpy(c->home_name, "曼城");
    strcpy(c->away_name, "阿森纳");
    strcpy(c->home_id, "382");
    strcpy(c->away_id, "359");
    c->home_score = 0;
    c->away_score = 0;
    c->state = SC_STATE_LIVE;
    strcpy(c->detail, "12'");
    c->minute = 12;

    b->count = 2;
    b->updated_ms = 1000u;
    b->live_mask = (1u << 0) | (1u << 1);
}

static uint16_t *new_fb(void)
{
    uint16_t *p = calloc((size_t)SC_LCD_W * SC_LCD_H, sizeof(uint16_t));
    assert(p);
    return p;
}

static long brightness(const uint16_t *fb)
{
    long sum = 0;
    for (int i = 0; i < SC_LCD_W * SC_LCD_H; ++i) sum += (fb[i] >> 5) & 0x3F;
    return sum;
}

static void test_shift_and_dim(void)
{
    sc_font_init();
    sc_board_t b;
    fill_board(&b);

    uint16_t *fb_a = new_fb();
    uint16_t *fb_b = new_fb();
    mosaico_canvas_t ca, cb;
    mosaico_canvas_init(&ca, fb_a, SC_LCD_W, SC_LCD_H);
    mosaico_canvas_init(&cb, fb_b, SC_LCD_W, SC_LCD_H);

    sc_view_t v;
    memset(&v, 0, sizeof(v));
    v.board = &b;
    v.tz_offset_sec = 8 * 3600;
    v.network_online = true;
    v.update_age_ms = 1000u;
    v.guard_mode = SC_GUARD_NORMAL;

    v.dx = 0;
    v.dy = 0;
    sc8_render(&ca, &v);
    v.dx = 8;
    v.dy = 8;
    sc8_render(&cb, &v);

    int moved = 0;
    for (int i = 0; i < SC_LCD_W * SC_LCD_H; ++i) {
        if (fb_a[i] != fb_b[i]) ++moved;
    }
    assert(moved > 5000); /* the whole composition really shifted */

    const long bright_normal = brightness(fb_a);
    v.dx = 0;
    v.dy = 0;
    v.guard_mode = SC_GUARD_DIM;
    sc8_render(&ca, &v);
    const long bright_dim = brightness(fb_a);
    assert(bright_dim < bright_normal / 2);

    /* Nothing in the normal composition may be pure white: a 100 % white
     * field is the fastest way to burn this panel. */
    int white = 0;
    v.guard_mode = SC_GUARD_NORMAL;
    sc8_render(&ca, &v);
    for (int i = 0; i < SC_LCD_W * SC_LCD_H; ++i) {
        if (fb_a[i] == 0xFFFF) ++white;
    }
    assert(white == 0);

    /* Two matches at once: the side-by-side card layout, the everyday case
     * when two of the eight are playing in the same window. */
    v.guard_mode = SC_GUARD_NORMAL;
    v.dx = 0;
    v.dy = 0;
    sc8_render(&ca, &v);
    dump_fb("07_dual", fb_a);

    /* Event takeovers. Penalty and red card are the two things the scoreline
     * cannot say, so they get their own picture. */
    v.goal_active = true;
    v.goal_home = 1;
    v.goal_away = 2;
    snprintf(v.goal_team, sizeof(v.goal_team), "%s", "阿森纳");
    snprintf(v.goal_team_id, sizeof(v.goal_team_id), "%s", "359");
    v.goal_kind = SC_EV_PENALTY;
    v.goal_minute = 23;
    sc8_render(&ca, &v);
    dump_fb("08_penalty", fb_a);

    v.goal_kind = SC_EV_RED;
    v.goal_minute = 67;
    sc8_render(&ca, &v);
    dump_fb("09_red", fb_a);

    /* Three at once: eight clubs can only ever make four fixtures, and three
     * does happen when the European slots stack. */
    {
        sc_board_t three;
        memset(&three, 0, sizeof(three));
        three.count = 3;
        const int src = (v.board->count > 1) ? 1 : 0;
        for (int i = 0; i < 3; ++i) three.m[i] = v.board->m[(i < v.board->count) ? i : src];
        snprintf(three.m[2].home_abbr, SC_ABBR_CAP, "%s", "拜仁");
        snprintf(three.m[2].away_abbr, SC_ABBR_CAP, "%s", "巴黎");
        snprintf(three.m[2].home_id, SC_ID_CAP, "%s", "132");
        snprintf(three.m[2].away_id, SC_ID_CAP, "%s", "160");
        three.m[2].home_score = 2;
        three.m[2].away_score = 0;
        three.m[2].minute = 41;
        three.m[2].state = SC_STATE_LIVE;

        const sc_board_t *keep = v.board;
        v.goal_active = false;
        v.goal_kind = 0;
        v.guard_mode = SC_GUARD_NORMAL;
        v.dx = 0;
        v.dy = 0;
        v.board = &three;
        sc8_render(&ca, &v);
        dump_fb("10_triple", fb_a);
        v.board = keep;
    }

    /* The takeover, thirty frames a second, so the chase can be watched. */
    dump_goal_seq(&ca, fb_a, &v);

    free(fb_a);
    free(fb_b);
}

static void test_app_flow(void)
{
    char *live = load("espn_esp1_live.json");
    char *goal = load("espn_esp1_goal.json");
    char *empty = load("espn_empty.json");

    sc_app_test_set_now(0u);
    assert(sc_app_start());
    assert(sc_app_frame_interval_ms() == 200u);

    sc_app_ingest_at(1, live, strlen(live), 0u);
    sc_app_frame(0u);
    dump_app("01_normal");
    assert(sc_alert_count() == 0);
    assert(!sc_app_goal_flash_active());
    assert(sc_app_board()->count == 1);
    assert(sc_app_guard_mode() == SC_GUARD_NORMAL);

    /* Away side scores: Real Madrid 1 -> 2. */
    sc_app_test_set_now(5000u);
    sc_app_ingest_at(1, goal, strlen(goal), 5000u);
    sc_app_frame(5000u);
    dump_app("02_goal");
    assert(sc_alert_count() == 1);
    assert(sc_app_goal_flash_active());

    /* A second identical poll must not ring again. */
    sc_app_test_set_now(6000u);
    sc_app_ingest_at(1, goal, strlen(goal), 6000u);
    sc_app_frame(6000u);
    assert(sc_alert_count() == 1);

    /* A live match keeps the card legible: the guard walks to DIM and stops
     * there, because collapsing the score would defeat the whole product. */
    sc_app_test_set_now(70000u);
    sc_app_frame(70000u);
    assert(sc_app_guard_mode() == SC_GUARD_DIM);
    dump_app("03_dim");

    sc_app_test_set_now(200000u);
    sc_app_frame(200000u);
    assert(sc_app_guard_mode() == SC_GUARD_DIM);

    sc_app_test_set_now(700000u);
    sc_app_frame(700000u);
    assert(sc_app_guard_mode() == SC_GUARD_DIM);

    /* The match ends and the board empties; only then may the saver run. */
    sc_app_test_set_now(701000u);
    assert(sc_app_tap(240, 240));   /* wakes the panel and touches the guard */
    sc_app_ingest_at(1, empty, strlen(empty), 701000u);
    sc_app_frame(701000u);
    assert(sc_app_board()->count == 0);
    dump_app("06_empty");

    sc_app_test_set_now(882000u);
    sc_app_frame(882000u);
    assert(sc_app_guard_mode() == SC_GUARD_SAVER);
    dump_app("04_saver");

    sc_app_test_set_now(1302000u);
    sc_app_frame(1302000u);
    assert(sc_app_guard_mode() == SC_GUARD_DEEP);
    dump_app("05_deep");

    sc_app_stop();
    sc_app_deinit();

    free(live);
    free(goal);
    free(empty);
}

int main(void)
{
    test_shift_and_dim();
    test_app_flow();
    printf("score_view: ok\n");
    return 0;
}
