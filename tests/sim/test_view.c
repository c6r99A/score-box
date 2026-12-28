/* Score Box — composition and app-integration tests.
 *
 * Renders real frames into memory, checks that the burn-in guard actually
 * moves the picture and dims it, then drives the app end to end: ingest a live
 * scoreboard, ingest a goal, and confirm the alert and banner fire exactly once.
 * Frames are also written as PPM so the previews can be reviewed. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mosaico_gfx.h"
#include "png_decode.h"
#include "score_alert.h"
#include "score_app.h"
#include "score_font.h"
#include "score_model.h"
#include "score_net.h"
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

static void test_league_marks(void)
{
    /* One frame per competition: the owner follows five, and a LaLiga fixture
     * showing the Premier League lion was a real defect. Each frame keeps the
     * same layout so only the mark and the competition line change. */
    static const char *const tag[5] = {"英超", "西甲", "德甲", "法甲", "欧冠"};
    static const char *const host[5] = {"曼城", "皇马", "拜仁", "巴黎", "拜仁"};
    static const char *const guest[5] = {"阿森纳", "巴萨", "多特", "马赛", "皇马"};
    static const char *const hid[5] = {"382", "86", "132", "160", "132"};
    static const char *const aid[5] = {"359", "83", "124", "176", "86"};

    uint16_t *fb = new_fb();
    mosaico_canvas_t c;
    mosaico_canvas_init(&c, fb, SC_LCD_W, SC_LCD_H);

    for (int i = 0; i < 5; ++i) {
        sc_board_t b;
        memset(&b, 0, sizeof(b));
        b.count = 1;
        b.updated_ms = 1000u;
        b.live_mask = 1u;
        b.ok_mask = 0x1Fu;

        sc_match_t *m = &b.m[0];
        memset(m, 0, sizeof(*m));
        strcpy(m->id, "401883000");
        m->league_idx = (uint8_t)i;
        strcpy(m->league_tag, tag[i]);
        strcpy(m->home_abbr, host[i]);
        strcpy(m->away_abbr, guest[i]);
        strcpy(m->home_id, hid[i]);
        strcpy(m->away_id, aid[i]);
        m->home_score = 1;
        m->away_score = 0;
        m->state = SC_STATE_LIVE;
        strcpy(m->detail, "27'");
        m->minute = 27;

        sc_view_t v;
        memset(&v, 0, sizeof(v));
        v.board = &b;
        v.tz_offset_sec = 8 * 3600;
        v.now_epoch = 19 * 3600;
        v.network_online = true;
        v.update_age_ms = 1000u;
        v.guard_mode = SC_GUARD_NORMAL;
        sc8_render(&c, &v);

        char name[16];
        snprintf(name, sizeof(name), "mark_%d", i);
        dump_fb(name, fb);
    }
    free(fb);
}

static void test_shift_and_dim(void)
{
    /* sc_font_init() belonged to the cfont chain, which 1.1.0 dropped in favour
     * of the 8-bit lattice text in score8_board.c. Nothing to initialise now. */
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
    /* DIM keeps the full match board and applies dim_adaptive(48). */
    assert(bright_dim < bright_normal);

    /* SAVER is the night face: the board's roof, cabinet, dial, pitch and
     * badges are all gone and the panel is mostly unlit, so the sum has to fall
     * far below the live board -- a saver that merely looks "a bit dimmer" is
     * still a full-screen static picture and still burns in. */
    v.guard_mode = SC_GUARD_SAVER;
    sc8_render(&ca, &v);
    const long bright_saver = brightness(fb_a);
    assert(bright_saver < bright_normal / 3);

    /* The night face travels, but it may never be cut. An offset that pushes the
     * two badges and their names off the glass has to be clamped so the same
     * amount of ink lands somewhere else on the panel, not less ink: a saver
     * with "利物浦" sliced in half reads as a broken panel, which is the one
     * thing the owner rejected outright. */
    {
        v.guard_mode = SC_GUARD_SAVER;
        v.dx = 0;
        v.dy = 0;
        sc8_render(&ca, &v);

        /* Exact lit-pixel count: clamping translates the night face and never
         * loses a single pixel (content_bounds now scans every pixel). */
        int lit_ref = 0;
        for (int p = 0; p < SC_LCD_W * SC_LCD_H; ++p) {
            if (fb_a[p] != 0) ++lit_ref;
        }
        for (int ox = -120; ox <= 120; ox += 20) {
            for (int oy = -120; oy <= 120; oy += 20) {
                int lit_move = 0;
                v.dx = ox;
                v.dy = oy;
                sc8_render(&ca, &v);
                for (int p = 0; p < SC_LCD_W * SC_LCD_H; ++p) {
                    if (fb_a[p] != 0) ++lit_move;
                }
                assert(lit_move == lit_ref);
            }
        }
        v.dx = 70;
        v.dy = -70;
        sc8_render(&ca, &v);
        dump_fb("10b_saver_clamped", fb_a);
        v.dx = 0;
        v.dy = 0;
    }

    /* Names arrive from the network, so their length is not ours: the night face
     * has to carry two three-hanzi names ("赫尔城" / "利物浦") without either of
     * them hanging over the glass. Sixteen-cell hanzi could not do it, which is
     * why the night face draws names at twelve. */
    {
        sc_board_t three;
        memset(&three, 0, sizeof(three));
        three.count = 1;
        three.m[0] = b.m[0];
        snprintf(three.m[0].home_abbr, SC_ABBR_CAP, "%s", "赫尔城");
        snprintf(three.m[0].away_abbr, SC_ABBR_CAP, "%s", "利物浦");
        three.m[0].home_score = 0;
        three.m[0].away_score = 0;
        three.m[0].state = SC_STATE_PRE;

        const sc_board_t *keep = v.board;
        v.board = &three;
        v.guard_mode = SC_GUARD_SAVER;
        v.dx = 0;
        v.dy = 0;
        sc8_render(&ca, &v);

        int x0 = SC_LCD_W, x1 = -1;
        for (int y = 0; y < SC_LCD_H; ++y) {
            for (int x = 0; x < SC_LCD_W; ++x) {
                if (fb_a[y * SC_LCD_W + x] == 0) continue;
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
            }
        }
        assert(x0 >= 2 && x1 <= SC_LCD_W - 3);
        dump_fb("10c_night_long_names", fb_a);

        v.board = keep;
        v.guard_mode = SC_GUARD_NORMAL;
        v.dx = 0;
        v.dy = 0;
    }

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

    /* A penalty that did not go in: no scoreline change, so the picture has to
     * carry the news on its own. */
    v.goal_kind = SC_EV_MISS;
    v.goal_minute = 34;
    sc8_render(&ca, &v);
    dump_fb("09b_miss", fb_a);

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
    char *pre = load("espn_esp1_pre.json");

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

    /* A live match keeps the card legible: the panel may dim, and once the
     * room goes quiet it drops to the low-brightness saver, which still
     * carries the score, the minute and the half. */
    sc_app_test_set_now(70000u);
    sc_app_frame(70000u);
    assert(sc_app_guard_mode() == SC_GUARD_DIM);
    dump_app("03_dim");

    /* Same live match, still fresh: idle has passed the saver threshold, so
     * the room gets the low-brightness face -- and it has to carry the score,
     * the minute and the half, not a frozen 0:0. */
    sc_app_test_set_now(185000u);
    sc_app_ingest_at(1, goal, strlen(goal), 185000u);
    sc_app_frame(185000u);
    assert(sc_app_guard_mode() == SC_GUARD_SAVER);
    dump_app("04_saver");

    /* Three frames of the same saver, four seconds apart, to show the drift:
     * the whole picture has to be in a different place each time. */
    sc_app_test_set_now(216000u);
    sc_app_frame(216000u);
    dump_app("04b_saver");
    sc_app_test_set_now(247000u);
    sc_app_frame(247000u);
    dump_app("04c_saver");

    sc_app_test_set_now(700000u);
    sc_app_frame(700000u);
    assert(sc_app_guard_mode() == SC_GUARD_SAVER);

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
    dump_app("11_saver_idle");

    sc_app_test_set_now(1302000u);
    sc_app_frame(1302000u);
    /* Past the legacy 10 min DEEP threshold the panel stays on the SAVER night
     * face instead of dropping to one dark 4x4 dot on a black screen. */
    assert(sc_app_guard_mode() == SC_GUARD_SAVER);
    dump_app("05_saver_late");

    /* Half an hour before kickoff the cabinet announces the fixture instead of
     * printing a 0:0 for a match that has not started. */
    sc_app_test_set_now(1303000u);
    assert(sc_app_tap(240, 240));
    sc_app_ingest_at(1, pre, strlen(pre), 1303000u);
    sc_app_frame(1303000u);
    dump_app("12_pre");

    sc_app_stop();
    sc_app_deinit();

    free(live);
    free(goal);
    free(empty);
    free(pre);
}

/* 提交方交的是普通 PNG，不是我们烘好的 .raw：这条用例把一张 256x256 透明底
 * 的图喂给板上同一个解码器，确认中间有颜色、边角是黑的（透明压黑）。 */
static void test_badge_png(void)
{
    const char *dir = getenv("SCORE_CREST_DIR");
    if (!dir) dir = "dist/crest";
    char path[512];
    snprintf(path, sizeof(path), "%s/nmar-farewell-home.png", dir);

    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    fseek(f, 0, SEEK_END);
    const long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    assert(len > 64);
    uint8_t *buf = (uint8_t *)malloc((size_t)len);
    assert(buf);
    assert(fread(buf, 1, (size_t)len, f) == (size_t)len);
    fclose(f);

    uint16_t px[SC_PNG_BADGE_PX * SC_PNG_BADGE_PX];
    assert(sc_png_decode_badge(buf, (size_t)len, px));
    free(buf);

    assert(px[(SC_PNG_BADGE_PX / 2) * SC_PNG_BADGE_PX + SC_PNG_BADGE_PX / 2] != 0); /* 有队徽 */
    assert(px[0] == 0);                                                            /* 角上仍透明压黑 */

    /* 坏输入必须干净地拒绝，不能半解码出一片花 */
    assert(!sc_png_decode_badge((const uint8_t *)"\x89PNG\r\n\x1a\nxxxx", 12, px));
}

/* S赛临时工单必须真的上得了屏：和五大联赛同屏时排最前、独占一屏时站得住、
 * 文件清空后画面干净退回联赛。这里是渲染层，不是解析层。 */
static void test_extra_board(void)
{
    char *json = load("extra_events.json");
    sc_match_t list[SC_MAX_MATCHES];
    const int n = sc_parse_extra(json, strlen(json), list, SC_MAX_MATCHES);
    assert(n == 1);
    free(json);

    sc_board_t b;
    fill_board(&b); /* 两场联赛先占着 */
    sc_board_merge_extra(&b, list, n, 2000u);
    assert(b.count == 3);
    assert(b.m[0].league_idx == SC_EXTRA_LEAGUE_IDX);

    uint16_t *fb = new_fb();
    mosaico_canvas_t c;
    mosaico_canvas_init(&c, fb, SC_LCD_W, SC_LCD_H);

    sc_view_t v;
    memset(&v, 0, sizeof(v));
    v.board = &b;
    v.tz_offset_sec = 8 * 3600;
    v.now_epoch = 19 * 3600;
    v.network_online = true;
    v.update_age_ms = 1000u;
    v.guard_mode = SC_GUARD_NORMAL;
    sc8_render(&c, &v);
    dump_fb("20_extra_board", fb);

    /* 别的联赛当天没球，只剩这一场告别赛也要自己站住 */
    sc_board_t only;
    sc_board_init(&only);
    sc_board_merge_extra(&only, list, n, 2000u);
    assert(only.count == 1);
    v.board = &only;
    sc8_render(&c, &v);
    dump_fb("21_extra_only", fb);

    /* 线上把文件改成 [] -> 临时层整体退出，联赛画面不受影响 */
    sc_board_merge_extra(&b, NULL, 0, 3000u);
    assert(b.count == 2);
    v.board = &b;
    sc8_render(&c, &v);
    dump_fb("22_extra_cleared", fb);

    free(fb);
}

/* End-to-end app-frame tests for time-driven redraws: these failed on 1.1.6
 * because frame_signature() ignored the clock and frame tick. */
static uint32_t app_fb_hash(void)
{
    uint32_t h = 2166136261u;
    for (int y = 0; y < SC_LCD_H; y += 2) {
        for (int x = 0; x < SC_LCD_W; x += 2) {
            h ^= sc_app_fb_pixel(x, y);
            h *= 16777619u;
        }
    }
    return h;
}

static void test_app_time_driven_redraw(void)
{
    char *live = load("espn_esp1_live.json");
    char *goal = load("espn_esp1_goal.json");
    char *empty = load("espn_empty.json");

    /* 1. Wall-clock minute hand advances in NORMAL without any ingest. */
    sc_app_test_set_now(118000u); /* epoch 118 s -> minute mm=1, flips at 120 s */
    assert(sc_app_start());
    sc_app_ingest_at(1, empty, strlen(empty), 118000u);
    sc_app_frame(118000u);
    const uint32_t h_clock0 = app_fb_hash();
    const uint32_t updated0 = sc_app_board()->updated_ms;
    int clock_redraws = 0;
    uint32_t prev_h = h_clock0;
    for (uint32_t t = 118200u; t <= 122000u; t += 200u) {
        sc_app_test_set_now(t);
        sc_app_frame(t);
        const uint32_t h = app_fb_hash();
        if (h != prev_h) ++clock_redraws;
        prev_h = h;
    }
    assert(sc_app_guard_mode() == SC_GUARD_NORMAL);
    assert(sc_app_board()->updated_ms == updated0); /* no network update happened */
    assert(clock_redraws >= 1);
    assert(prev_h != h_clock0);

    /* 2. Single-match event banner (KICK OFF) and perimeter lamp ring are STEADY
     * in NORMAL without ingest (no 380 ms strobe that strains eyes). pre fixture
     * kickoff is at epoch 1800 s, so at epoch 2000 s delta=-200 s it is outside
     * the "soon" window and event_banner draws. Window 2000..2006 s stays inside
     * one clock minute (1980..2040) so minute hand also stays still. */
    char *pre = load("espn_esp1_pre.json");
    sc_app_test_set_now(2000000u);
    sc_app_ingest_at(1, pre, strlen(pre), 2000000u);
    sc_app_frame(2000000u); /* let guard advance to SAVER so tap wakes it */
    sc_app_tap(240, 240);
    sc_app_frame(2000000u);
    assert(sc_app_board()->count == 1);
    assert(sc_app_board()->m[0].state == SC_STATE_PRE);
    assert(!sc_app_goal_flash_active());
    assert(sc_app_guard_mode() == SC_GUARD_NORMAL);
    int live_changes = 0;
    prev_h = app_fb_hash();
    for (uint32_t t = 2000200u; t <= 2006000u; t += 200u) {
        sc_app_test_set_now(t);
        sc_app_frame(t);
        const uint32_t h = app_fb_hash();
        if (h != prev_h) ++live_changes;
        prev_h = h;
    }
    assert(sc_app_guard_mode() == SC_GUARD_NORMAL);
    assert(live_changes == 0); /* steady banner + ring: zero pixel changes without data/time crossing */

    /* 3. Goal takeover animates instead of freezing on frame 0 for 8 seconds. */
    sc_app_test_set_now(2010000u);
    sc_app_ingest_at(1, live, strlen(live), 2010000u);
    sc_app_frame(2010000u);
    sc_app_test_set_now(2011000u);
    sc_app_ingest_at(1, goal, strlen(goal), 2011000u);
    sc_app_frame(2011000u);
    assert(sc_app_goal_flash_active());
    int goal_changes = 0;
    prev_h = app_fb_hash();
    for (uint32_t t = 2011200u; t <= 2015800u; t += 200u) {
        sc_app_test_set_now(t);
        sc_app_frame(t);
        const uint32_t h = app_fb_hash();
        if (h != prev_h) ++goal_changes;
        prev_h = h;
    }
    assert(sc_app_goal_flash_active()); /* still inside the 8 s takeover */
    assert(goal_changes >= 15); /* 200 ms ticks with 100 ms phase -> ~23; was 0 */

    /* 4. Long idle with no match never enters DEEP, stays on lit SAVER text. */
    sc_app_test_set_now(2017000u);
    sc_app_tap(240, 240);
    sc_app_ingest_at(1, empty, strlen(empty), 2017000u);
    sc_app_frame(2017000u);
    sc_app_test_set_now(2017000u + SC_GUARD_DEEP_AFTER_MS + 60000u);
    sc_app_frame(2017000u + SC_GUARD_DEEP_AFTER_MS + 60000u);
    assert(sc_app_guard_mode() == SC_GUARD_SAVER);
    int lit = 0;
    for (int y = 0; y < SC_LCD_H; y += 2) {
        for (int x = 0; x < SC_LCD_W; x += 2) {
            if (sc_app_fb_pixel(x, y) != 0) ++lit;
        }
    }
    assert(lit > 1500); /* dim idle text visible, not a 4x4 dot (~16 px) */

    sc_app_stop();
    sc_app_deinit();
    free(live);
    free(goal);
    free(empty);
    free(pre);
}

static void test_http_date_parser(void)
{
    int64_t ep = 0;
    assert(score_net_parse_http_date("Mon, 28 Dec 2026 00:11:37 GMT", &ep));
    assert(ep == (int64_t)1798416697);
    assert(score_net_parse_http_date("Thu, 31 Dec 2026 23:59:59 GMT", &ep));
    assert(ep == (int64_t)1798761599);
    assert(score_net_parse_http_date("Fri, 01 Jan 2027 00:00:00 GMT", &ep));
    assert(ep == (int64_t)1798761600);

    assert(!score_net_parse_http_date(NULL, &ep));
    assert(!score_net_parse_http_date("", &ep));
    assert(!score_net_parse_http_date("no-comma 28 Dec 2026 00:00:00 GMT", &ep));
    assert(!score_net_parse_http_date("Mon, 32 Dec 2026 00:00:00 GMT", &ep));
    assert(!score_net_parse_http_date("Mon, 28 Xyz 2026 00:00:00 GMT", &ep));
    assert(!score_net_parse_http_date("Mon, 28 Dec 2020 00:00:00 GMT", &ep));
}

static int is_orange_px(uint16_t p)
{
    const int r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
    return r >= 27 && g >= 35 && g <= 41 && b <= 8;
}

static int is_yellow_px(uint16_t p)
{
    const int r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
    return r >= 27 && g >= 51 && g <= 57 && b <= 12;
}

static int s_ring_r = 24;

static double minute_hand_angle(const uint16_t *fb, int cx, int cy)
{
    double sx = 0.0, sy = 0.0;
    const double r0 = 0.64 * s_ring_r, r1 = 0.86 * s_ring_r;
    for (int y = cy - 60; y <= cy + 60; ++y) {
        for (int x = cx - 60; x <= cx + 60; ++x) {
            const double d = sqrt((double)(x - cx) * (x - cx) + (double)(y - cy) * (y - cy));
            if (d > r0 && d < r1 && is_orange_px(fb[y * SC_LCD_W + x])) {
                const double a = atan2((double)(x - cx), (double)(cy - y));
                sx += cos(a);
                sy += sin(a);
            }
        }
    }
    assert(sx != 0.0 || sy != 0.0);
    double deg = atan2(sy, sx) * 180.0 / 3.14159265358979323846;
    if (deg < 0) deg += 360.0;
    return deg;
}

static void find_clock_ring(const uint16_t *fb, int *out_cx, int *out_cy)
{
    double best = -1.0;
    int bx = 0, by = 0, br = 24;
    for (int r = 22; r <= 50; ++r) {
        if (r > 26 && r < 44) continue;
        for (int cy = 180; cy <= 360; cy += 2) {
            for (int cx = 40; cx <= 150; cx += 2) {
                int hits = 0;
                for (int a = 0; a < 360; a += 10) {
                    const double rad = a * 3.14159265358979323846 / 180.0;
                    for (int dr = -1; dr <= 1; ++dr) {
                        const int x = cx + (int)lround(sin(rad) * (r + dr));
                        const int y = cy - (int)lround(cos(rad) * (r + dr));
                        if (x < 0 || x >= SC_LCD_W || y < 0 || y >= SC_LCD_H) continue;
                        const uint16_t p = fb[y * SC_LCD_W + x];
                        if (((p >> 11) & 0x1F) >= 27 && ((p >> 5) & 0x3F) >= 55) { ++hits; break; }
                    }
                }
                const double score = (double)hits / 36.0;
                if (score > best) { best = score; bx = cx; by = cy; br = r; }
            }
        }
    }
    assert(best >= 0.8);
    s_ring_r = br;
    *out_cx = bx;
    *out_cy = by;
}

static void setup_pre_match(sc_match_t *m)
{
    memset(m, 0, sizeof(*m));
    strcpy(m->id, "401883999");
    m->league_idx = 1;
    strcpy(m->league_tag, "西甲");
    strcpy(m->home_abbr, "西班牙人");
    strcpy(m->away_abbr, "巴萨");
    strcpy(m->home_id, "100");
    strcpy(m->away_id, "132");
    m->state = SC_STATE_PRE;
    m->minute = -1;
}

static void test_pre_clock_and_kickoff_bitmap(void)
{
    sc_board_t b;
    memset(&b, 0, sizeof(b));
    b.count = 1;
    b.updated_ms = 1000u;
    b.ok_mask = 0x1Fu;
    setup_pre_match(&b.m[0]);

    /* Anchor to a local CST midnight derived purely from arithmetic. */
    const int64_t base_local = ((1798416000LL + 8LL * 3600LL) / 86400LL) * 86400LL;
    const int64_t kickoff_2200 = base_local + 22LL * 3600LL - 8LL * 3600LL;

    uint16_t *fb = new_fb();
    mosaico_canvas_t c;
    mosaico_canvas_init(&c, fb, SC_LCD_W, SC_LCD_H);

    const int mins[3] = { 0, 15, 45 };
    const double exp_ang[3] = { 0.0, 90.0, 270.0 };
    for (int i = 0; i < 3; ++i) {
        setup_pre_match(&b.m[0]);
        b.m[0].start_epoch = kickoff_2200;

        sc_view_t v;
        memset(&v, 0, sizeof(v));
        v.board = &b;
        v.tz_offset_sec = 8 * 3600;
        /* now_epoch chosen so local CST minute is exactly mm, 2 hours before kickoff */
        const int64_t local_target = base_local + 20LL * 3600LL + (int64_t)mins[i] * 60LL;
        v.now_epoch = local_target - (int64_t)v.tz_offset_sec;
        v.guard_mode = SC_GUARD_NORMAL;
        v.network_online = true;
        sc8_render(&c, &v);

        int cx = 0, cy = 0;
        find_clock_ring(fb, &cx, &cy);
        const double ang = minute_hand_angle(fb, cx, cy);
        double diff = ang - exp_ang[i];
        if (diff < 0) diff = -diff;
        if (diff > 180.0) diff = 360.0 - diff;
        assert(diff <= 8.0); /* minute hand tracks actual minute, not stuck at 12:00 */
    }

    /* Kickoff HH:MM digits render in yellow and change with start_epoch. */
    uint16_t *fb1 = new_fb(), *fb2 = new_fb();
    mosaico_canvas_t c1, c2;
    mosaico_canvas_init(&c1, fb1, SC_LCD_W, SC_LCD_H);
    mosaico_canvas_init(&c2, fb2, SC_LCD_W, SC_LCD_H);
    for (int pass = 0; pass < 2; ++pass) {
        setup_pre_match(&b.m[0]);
        b.m[0].start_epoch = kickoff_2200 + pass * 600LL;
        sc_view_t v;
        memset(&v, 0, sizeof(v));
        v.board = &b;
        v.tz_offset_sec = 8 * 3600;
        v.now_epoch = base_local + 20LL * 3600LL - (int64_t)v.tz_offset_sec;
        v.guard_mode = SC_GUARD_NORMAL;
        v.network_online = true;
        sc8_render(pass == 0 ? &c1 : &c2, &v);
    }
    int yel1 = 0, yel_diff = 0;
    for (int y = 275; y < 335; ++y) {
        for (int x = 170; x < 390; ++x) {
            if (is_yellow_px(fb1[y * SC_LCD_W + x])) ++yel1;
            if (is_yellow_px(fb1[y * SC_LCD_W + x]) != is_yellow_px(fb2[y * SC_LCD_W + x])) ++yel_diff;
        }
    }
    assert(yel1 > 30);      /* yellow HH:MM digits are actually drawn */
    assert(yel_diff > 10);  /* changing kickoff minute changes rendered HH:MM digits */

    free(fb);
    free(fb1);
    free(fb2);
}

int main(void)
{
    test_http_date_parser();
    test_pre_clock_and_kickoff_bitmap();
    test_shift_and_dim();
    test_league_marks();
    test_badge_png();
    test_extra_board();
    test_app_flow();
    test_app_time_driven_redraw();
    printf("score_view: ok\n");
    return 0;
}
