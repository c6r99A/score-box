/* Score Box — product glue. */
#include "score_app.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "mosaico_runtime.h"
#include "score_alert.h"

#include "score_led.h"
#include "score_model.h"
#include "score_net.h"
#include "score_render.h"
#include "score8_render.h"

#ifdef MOSAICO_PRODUCT_SCENE
#include "mosaico_product_scene.h"
#include "mosaico_system_product.h"
#endif
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "mosaico_board.h"
#endif

#define SC_GOAL_RING 8
/* A goal owns the whole panel for this long, then the score comes back. */
#define SC_GOAL_TAKEOVER_MS 8000u
/* A finished match stays up for two minutes, then the saver takes over. */
#define SC_FINAL_HOLD_MS 120000u
#define SC_FRAME_MS 200u
/* While a kickoff is near, poll a full league board once a minute. */
#define SC_POLL_NEAR_MS 60000u

/* ---- forced freshness (ported from the match-tracker SLA rules) ----------
 * The league worker learned the hard way that a "force" flag written later
 * silently overrides an earlier one, so its stages now resolve through one
 * explicit priority table instead. The same discipline applies here, where the
 * triggers are: a goal that needs a second look > a kickoff window > a match
 * whose clock stopped advancing > the plain live cadence > the idle cadence.
 *
 * The thresholds follow its SLA rule too: a stale test must sit well above the
 * normal period, otherwise it fires every cycle and starves everything else. */
#define SC_STALE_CLOCK_MS 120000u     /* 2x the expected 60 s minute tick */
#define SC_STALE_FORCE_GAP_MS 45000u  /* one forced refetch per gap, at most */
#define SC_RECHECK_MS 5000u           /* second look after a goal */


static bool s_running;
static mosaico_canvas_t s_canvas;
static uint16_t *s_fb;

/* Published snapshot: one writer (poller task) and one reader (runtime). */
static _Atomic uint32_t s_seq;
static sc_board_t s_pub;
static sc_board_t s_writer;
static sc_board_t s_read;

static sc_goal_t s_goals[SC_GOAL_RING];
static _Atomic uint32_t s_goal_w;
static _Atomic uint32_t s_goal_r;

static sc_guard_t s_guard;
static bool s_need;
static uint32_t s_last_sig;

/* Goal takeover state. */
static uint32_t s_goal_until;
static uint32_t s_goal_start;
static char s_goal_team[SC_NAME_CAP];
static char s_goal_team_id[SC_ID_CAP];
static int16_t s_goal_home;
static int16_t s_goal_away;
static uint8_t s_goal_kind;
static uint16_t s_goal_minute;

/* Per-match "it is over" clock, keyed by ESPN event id. */
static char s_final_id[SC_MAX_MATCHES][SC_ID_CAP];
static uint32_t s_final_at[SC_MAX_MATCHES];
static uint32_t s_skip_mask;

/* Per-match liveness, keyed by ESPN event id: when the ESPN clock last moved.
 * A live match whose minute stops advancing while our own clock keeps running
 * is what a stuck feed looks like, and that is exactly what gets a forced
 * refetch. A score that simply does not change is normal and is not a fault. */
static char s_track_id[SC_MAX_MATCHES][SC_ID_CAP];
static int16_t s_track_minute[SC_MAX_MATCHES];
static char s_track_detail[SC_MAX_MATCHES][SC_DETAIL_CAP];
static uint32_t s_track_adv_ms[SC_MAX_MATCHES];
static bool s_data_stale;
static uint32_t s_recheck_at;
static uint32_t s_last_force_ms;


#ifndef ESP_PLATFORM
static uint32_t s_test_now;
#endif

/* ---- clock & link ------------------------------------------------------ */

static uint32_t app_now_ms(void)
{
#ifdef ESP_PLATFORM
    return mosaico_rt_now_ms();
#else
    return s_test_now;
#endif
}

static int64_t now_epoch(void);

#ifdef ESP_PLATFORM
static void ensure_tz_once(void)
{
    static bool done = false;
    if (!done) {
        /* board_clock defaults to CST-8; keep an explicit safe China fallback
         * for localtime_r without clobbering an existing TZ setting. */
        setenv("TZ", "CST-8", 0);
        tzset();
        done = true;
    }
}
#endif

static int32_t tz_offset_sec(void)
{
#ifdef ESP_PLATFORM
    ensure_tz_once();
    const time_t t = time(NULL);
    if (t < 1700000000) return 8 * 3600;
    struct tm local_tm, utc_tm;
    if (!localtime_r(&t, &local_tm) || !gmtime_r(&t, &utc_tm)) return 8 * 3600;
    const int local_min = local_tm.tm_hour * 60 + local_tm.tm_min;
    const int utc_min = utc_tm.tm_hour * 60 + utc_tm.tm_min;
    int delta = local_min - utc_min;
    if (delta > 720) delta -= 1440;
    if (delta < -720) delta += 1440;
    return delta * 60;
#else
    return 8 * 3600;
#endif
}

static int64_t now_epoch(void)
{
#ifdef ESP_PLATFORM
    /* Read libc time(NULL) directly. mosaico_board_clock_snapshot() returns
     * false whenever board_clock_init() did not set its own s_initialized flag
     * (e.g. SNTP already initialised elsewhere), hiding a valid system clock.
     * time(NULL) is set by SNTP or by score_net's plain-HTTP Date-header sync
     * (which breaks the UDP/123 blocked -> 1970 -> HTTPS cert reject deadlock). */
    const time_t t = time(NULL);
    return (t >= 1700000000) ? (int64_t)t : 0;
#else
    return (int64_t)s_test_now / 1000;
#endif
}

static bool link_online(void)
{
#ifdef ESP_PLATFORM
    mosaico_board_network_snapshot_t snap;
    return mosaico_board_network_snapshot(&snap) &&
           snap.state == MOSAICO_BOARD_NETWORK_ONLINE;
#else
    return true;
#endif
}

static void kick_render(void)
{
#ifdef ESP_PLATFORM
    mosaico_rt_product_invalidate();
#endif
}

/* ---- snapshot ---------------------------------------------------------- */

static void board_publish(const sc_board_t *src)
{
    atomic_fetch_add_explicit(&s_seq, 1u, memory_order_relaxed);
    memcpy(&s_pub, src, sizeof(s_pub));
    atomic_thread_fence(memory_order_release);
    atomic_fetch_add_explicit(&s_seq, 1u, memory_order_relaxed);
}

static void board_read(sc_board_t *out)
{
    for (int tries = 0; tries < 1000; ++tries) {
        const uint32_t s1 = atomic_load_explicit(&s_seq, memory_order_acquire);
        if (s1 & 1u) continue;
        memcpy(out, &s_pub, sizeof(*out));
        atomic_thread_fence(memory_order_acquire);
        const uint32_t s2 = atomic_load_explicit(&s_seq, memory_order_relaxed);
        if (s1 == s2) return;
    }
    memset(out, 0, sizeof(*out));
}

/* ---- ingest (poller task) ---------------------------------------------- */

static void goal_push(const sc_goal_t *g)
{
    const uint32_t w = atomic_load_explicit(&s_goal_w, memory_order_relaxed);
    const uint32_t r = atomic_load_explicit(&s_goal_r, memory_order_acquire);
    if (w - r >= SC_GOAL_RING) return; /* reader is far behind; drop, never block */
    s_goals[w % SC_GOAL_RING] = *g;
    atomic_store_explicit(&s_goal_w, w + 1u, memory_order_release);
}

/* The poller is the only producer of these two, so they live in .bss instead of
 * on the task stack. They used to be locals: 12 sc_match_t plus a whole board
 * copy is ~6 KB, and the net task only has 8 KB -- the stack ran off its end,
 * the writer's count went garbage and the board was read past its end. */
static sc_match_t s_ingest_list[SC_MAX_MATCHES];
static sc_board_t s_prev_board;

/* ESPN's league board still lists last month's fixtures. On a 480 px panel
 * every row has to be something worth acting on tonight: a live match, a
 * kickoff inside the next 36 hours, or a final that ended in the last two
 * hours (the goal takeover needs the scoreline to survive the whistle).
 * Everything older is dropped before it can reach the board. */
#define SC_PRE_WINDOW_S   (36 * 3600)
#define SC_FINAL_WINDOW_S (2 * 3600 + 900)

static int trim_relevant(sc_match_t *list, int n)
{
    const int64_t now = now_epoch();
    int w = 0;
    for (int i = 0; i < n; ++i) {
        const sc_match_t *m = &list[i];
        bool keep;
        if (m->state == SC_STATE_LIVE) {
            keep = true;
        } else if (m->state == SC_STATE_PRE) {
            if (now <= 0 || m->start_epoch <= 0) {
                /* No clock to judge the window with: the feed's own state is
                 * the only truth, and a pre-match row will turn live by
                 * itself. */
                keep = true;
            } else {
                const int64_t delta = m->start_epoch - now;
                keep = (delta <= SC_PRE_WINDOW_S) && (delta > -1800);
            }
        } else {
            /* Finished. The scoreline is history and this panel is a live
             * reminder, so a final is dropped the moment the whistle goes --
             * no FT row, no last month's 2:4 on the screen. */
            keep = false;
        }
        if (keep) {
            if (w != i) list[w] = list[i];
            ++w;
        }
    }
    return w;
}

void sc_app_ingest_at(uint8_t league_idx, const char *json, size_t len, uint32_t now_ms)
{
    if (!json || len == 0) return;

    /* S赛临时工单：独立路径，不过 trim_relevant（那是按八大关注队筛的，
     * 会把告别赛这类全丢掉），也不写联赛位掩码。 */
    if (league_idx == SC_EXTRA_LEAGUE_IDX) {
        const int en = sc_parse_extra(json, len, s_ingest_list, SC_MAX_MATCHES);
        s_prev_board = s_writer;
        sc_board_merge_extra(&s_writer, s_ingest_list, en, now_ms);
        board_publish(&s_writer);

        sc_goal_t goals[4];
        const int found = sc_detect_goals(&s_prev_board, &s_writer, goals, 4);
        for (int i = 0; i < found; ++i) goal_push(&goals[i]);
        if (found > 0) kick_render();

        /* 记录一变，进行中的临时场可能有新的 feed 代号 */
        sc_net_sync_feeds(s_writer.m, s_writer.count);
        return;
    }

    if (league_idx >= SC_LEAGUE_COUNT) return;

    int n = sc_parse_league(json, len, league_idx, s_ingest_list, SC_MAX_MATCHES);
    n = trim_relevant(s_ingest_list, n);

    s_prev_board = s_writer;
    sc_board_merge_league(&s_writer, league_idx, s_ingest_list, n, now_ms);
    board_publish(&s_writer);

    sc_goal_t goals[4];
    const int found = sc_detect_goals(&s_prev_board, &s_writer, goals, 4);
    for (int i = 0; i < found; ++i) goal_push(&goals[i]);

    if (found > 0) kick_render();
}

/* True when some tracked club kicks off within the half hour: the poller must
 * tighten up so the 0-0 appears a few minutes before the whistle, not ten. */
static bool kickoff_is_near(void)
{
    const int64_t now = now_epoch();
    if (now <= 0) return false;
    for (int i = 0; i < s_writer.count; ++i) {
        const sc_match_t *m = &s_writer.m[i];
        if (m->state == SC_STATE_LIVE) return true;
        if (m->state != SC_STATE_PRE || m->start_epoch <= 0) continue;
        const int64_t delta = m->start_epoch - now;
        if (delta <= 1800 && delta > -5400) return true;
    }
    return false;
}

static uint32_t poller_ingest(uint8_t league_idx, const char *json, size_t len)
{
    const uint32_t now = app_now_ms();
    sc_app_ingest_at(league_idx, json, len, now);
    /* 临时工单不在联赛窗口表里，按直播档轮询即可，别去查 league 索引 */
    if (league_idx == SC_EXTRA_LEAGUE_IDX) return SC_POLL_LIVE_MS;
    const uint32_t base = sc_league_poll_interval_ms(&s_writer, league_idx);
    return (base > SC_POLL_NEAR_MS && kickoff_is_near()) ? SC_POLL_NEAR_MS : base;
}

/* ---- 临时场的实时源 ------------------------------------------------------
 *
 * 一份 events.json 是所有场次共用的，改它等于给所有人广播。所以进行中的临时
 * 场各自带一个 feed 代号，端侧只拉它自己那份几百字节的小文件，30 秒一次，改
 * 错也只影响这一条。
 *
 * feed 里的身份字段一律不采纳：队名、缩写、队徽、主色、项目类型都由 events
 * 那条记录说了算。这样一份"只报比分"的小文件永远不会把队徽冲掉。 */

static void feed_overlay(sc_match_t *dst, const sc_match_t *src)
{
    dst->state = src->state;
    dst->home_score = src->home_score;
    dst->away_score = src->away_score;
    dst->minute = src->minute;
    if (src->detail[0]) {
        /* snprintf 而非 strncpy：源串可能正好占满 19 字节，strncpy 会触发
         * -Werror=stringop-truncation 把整包编译打断。 */
        snprintf(dst->detail, sizeof(dst->detail), "%s", src->detail);
    }
    if (src->ev_kind) {
        dst->ev_kind = src->ev_kind;
        dst->ev_minute = src->ev_minute;
        memcpy(dst->ev_team_id, src->ev_team_id, sizeof(dst->ev_team_id));
    }
    if (src->rev) dst->rev = src->rev;
}

static void app_feed_ingest(const char *match_id, const char *json, size_t len)
{
    if (!match_id || !match_id[0] || !json || len == 0) return;

    const int n = sc_parse_extra(json, len, s_ingest_list, 1);
    if (n <= 0) return;
    const sc_match_t *src = &s_ingest_list[0];

    for (int i = 0; i < s_writer.count; ++i) {
        sc_match_t *m = &s_writer.m[i];
        if (strcmp(m->id, match_id) != 0) continue;
        /* rev 是唯一的新旧判据：没涨就是对方没改东西，重画一遍没意义 */
        if (m->rev && src->rev && src->rev <= m->rev) return;

        s_prev_board = s_writer;
        feed_overlay(m, src);
        board_publish(&s_writer);

        sc_goal_t goals[4];
        const int found = sc_detect_goals(&s_prev_board, &s_writer, goals, 4);
        for (int k = 0; k < found; ++k) goal_push(&goals[k]);
        if (found > 0) kick_render();
        return;
    }
}

/* ---- completion bookkeeping -------------------------------------------- */

static void track_finals(uint32_t now_ms, const sc_board_t *b)
{
    /* The board is a live reminder, not a results page. Three rules, in order:
     * a finished match is never shown; while anything is live only the live
     * matches are shown; with nothing live the screen keeps the single next
     * kickoff instead of a schedule. */
    uint32_t mask = 0;
    bool live = false;
    for (int i = 0; i < b->count; ++i) {
        if (b->m[i].state == SC_STATE_LIVE) { live = true; break; }
    }

    int next = -1;
    if (!live) {
        for (int i = 0; i < b->count; ++i) {
            const sc_match_t *m = &b->m[i];
            if (m->state != SC_STATE_PRE || m->start_epoch <= 0) continue;
            if (next < 0 || m->start_epoch < b->m[next].start_epoch) next = i;
        }
    }

    for (int i = 0; i < b->count; ++i) {
        const sc_match_t *m = &b->m[i];
        if (m->state == SC_STATE_FINAL) mask |= (uint32_t)(1u << i);
        else if (live && m->state != SC_STATE_LIVE) mask |= (uint32_t)(1u << i);
        else if (!live && next >= 0 && i != next) mask |= (uint32_t)(1u << i);
    }

    /* Completion bookkeeping is still kept: a final that has just blown is
     * exactly when the takeover state must not be re-armed by the poller. */
    for (int i = 0; i < b->count; ++i) {
        const sc_match_t *m = &b->m[i];
        if (m->state != SC_STATE_FINAL) continue;
        int slot = -1;
        for (int k = 0; k < SC_MAX_MATCHES; ++k) {
            if (s_final_id[k][0] && strcmp(s_final_id[k], m->id) == 0) { slot = k; break; }
        }
        if (slot < 0) {
            for (int k = 0; k < SC_MAX_MATCHES; ++k) {
                if (!s_final_id[k][0]) { slot = k; break; }
            }
        }
        if (slot < 0) continue;
        if (!s_final_id[slot][0]) {
            strncpy(s_final_id[slot], m->id, SC_ID_CAP - 1);
            s_final_at[slot] = now_ms;
        }
    }
    s_skip_mask = mask;
}

/* ---- forced freshness --------------------------------------------------- */

static int track_slot(const char *id)
{
    for (int k = 0; k < SC_MAX_MATCHES; ++k) {
        if (s_track_id[k][0] && strcmp(s_track_id[k], id) == 0) return k;
    }
    for (int k = 0; k < SC_MAX_MATCHES; ++k) {
        if (!s_track_id[k][0]) {
            strncpy(s_track_id[k], id, SC_ID_CAP - 1);
            s_track_minute[k] = -1;
            s_track_detail[k][0] = '\0';
            s_track_adv_ms[k] = 0;
            return k;
        }
    }
    return -1;
}

static void enforce_freshness(uint32_t now_ms, const sc_board_t *b)
{
    bool stale = false;
    for (int i = 0; i < b->count; ++i) {
        const sc_match_t *m = &b->m[i];
        if (m->state != SC_STATE_LIVE) continue;

        const int slot = track_slot(m->id);
        if (slot < 0) continue;

        /* Half time stops the clock legitimately; only a running match can go
         * stale. */
        const bool clock_running = m->detail[0] &&
                                   strcmp(m->detail, "HT") != 0 &&
                                   strcmp(m->detail, "FT") != 0;
        if (s_track_adv_ms[slot] == 0) s_track_adv_ms[slot] = now_ms;

        if (m->minute != s_track_minute[slot] ||
            strcmp(m->detail, s_track_detail[slot]) != 0) {
            s_track_minute[slot] = m->minute;
            strncpy(s_track_detail[slot], m->detail, SC_DETAIL_CAP - 1);
            s_track_detail[slot][SC_DETAIL_CAP - 1] = '\0';
            s_track_adv_ms[slot] = now_ms;
            continue;
        }
        if (clock_running && now_ms - s_track_adv_ms[slot] > SC_STALE_CLOCK_MS) {
            stale = true;
        }
    }
    s_data_stale = stale;

    /* One forced refetch per gap: a stuck feed must not become a request storm
     * that starves the ordinary poll cadence. */
    if (stale && (s_last_force_ms == 0 ||
                  now_ms - s_last_force_ms > SC_STALE_FORCE_GAP_MS)) {
        s_last_force_ms = now_ms;
        sc_net_refresh_now();
    }

    /* A goal gets a second look five seconds later, in case the feed corrected
     * itself; the newer payload always wins on screen. */
    if (s_recheck_at != 0 && (int32_t)(now_ms - s_recheck_at) >= 0) {
        s_recheck_at = 0;
        sc_net_refresh_now();
    }
}

/* ---- rendering --------------------------------------------------------- */

static void render_now(uint32_t now_ms, uint8_t mode, bool goal_active)
{
    sc_view_t v;
    memset(&v, 0, sizeof(v));
    v.board = &s_read;
    v.guard_mode = mode;
    v.dx = s_guard.dx;
    v.dy = s_guard.dy;
    v.tz_offset_sec = tz_offset_sec();
    v.now_epoch = now_epoch();
    v.now_ms = now_ms;
    v.network_online = link_online();
    v.update_age_ms = (s_read.updated_ms && now_ms > s_read.updated_ms)
                          ? now_ms - s_read.updated_ms
                          : 0u;
    v.skip_mask = s_skip_mask;
    v.data_stale = s_data_stale;
    v.goal_active = goal_active;
    if (goal_active) {
        memcpy(v.goal_team, s_goal_team, sizeof(v.goal_team));
        memcpy(v.goal_team_id, s_goal_team_id, sizeof(v.goal_team_id));
        v.goal_home = s_goal_home;
        v.goal_away = s_goal_away;
        v.goal_kind = s_goal_kind;
        v.goal_minute = s_goal_minute;
        v.goal_ms = (now_ms >= s_goal_start) ? now_ms - s_goal_start : 0u;
    }
    sc8_render(&s_canvas, &v);
}

static void canvas_present(void)
{
#ifdef MOSAICO_PRODUCT_SCENE
    esp_gsp_handle_t ui = mosaico_gsp_product_ui();
    if (ui != NULL) {
        (void)esp_gsp_canvas_invalidate(ui, MOSAICO_GSP_PRODUCT_SCORE_BIND_SURFACE);
    }
#endif
}

/* ---- lifecycle --------------------------------------------------------- */

static bool fb_alloc(void)
{
    if (s_fb) return true;
#ifdef ESP_PLATFORM
    s_fb = heap_caps_aligned_calloc(64, 1, (size_t)SC_LCD_W * SC_LCD_H * 2u,
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    s_fb = calloc((size_t)SC_LCD_W * SC_LCD_H, sizeof(uint16_t));
#endif
    return s_fb != NULL;
}

#ifdef MOSAICO_PRODUCT_SCENE
static void surface_draw_cb(const esp_gsp_canvas_surface_t *surface, void *user_ctx)
{
    (void)user_ctx;
    if (!surface || !surface->pixels || !s_fb) return;
    uint8_t *dst = (uint8_t *)surface->pixels;
    for (int row = 0; row < (int)surface->height; ++row) {
        const int sy = (int)surface->y + row;
        if (sy < 0 || sy >= SC_LCD_H) continue;
        const int sx = (int)surface->x;
        const int w = (int)surface->width;
        if (sx < 0 || sx + w > SC_LCD_W) continue;
        memcpy(dst + (size_t)row * surface->stride_bytes,
               s_fb + (size_t)sy * SC_LCD_W + sx,
               (size_t)w * 2u);
    }
}
#endif

bool sc_app_start(void)
{
    if (s_running) return true;
    if (!fb_alloc()) return false;

    sc_board_init(&s_pub);
    sc_board_init(&s_writer);
    sc_board_init(&s_read);
    atomic_store(&s_seq, 0u);
    atomic_store(&s_goal_w, 0u);
    atomic_store(&s_goal_r, 0u);

    mosaico_canvas_init(&s_canvas, s_fb, SC_LCD_W, SC_LCD_H);

    const uint32_t now = app_now_ms();
    sc_guard_init(&s_guard, now);
    s_need = true;
    s_last_sig = 0;
    s_goal_until = 0;
    s_goal_team[0] = '\0';
    s_goal_team_id[0] = '\0';
    s_goal_home = 0;
    s_goal_away = 0;
    s_goal_kind = 0;
    s_goal_minute = 0;
    memset(s_final_id, 0, sizeof(s_final_id));
    memset(s_final_at, 0, sizeof(s_final_at));
    s_skip_mask = 0;
    s_running = true;

#ifdef MOSAICO_PRODUCT_SCENE
    esp_gsp_handle_t ui = mosaico_gsp_product_ui();
    if (ui != NULL) {
        (void)esp_gsp_canvas_set_draw_cb(ui, MOSAICO_GSP_PRODUCT_SCORE_BIND_SURFACE,
                                         surface_draw_cb, NULL);
    }
#endif

    sc_alert_init();
    (void)sc_led_init();
#ifndef SC_LED_HOST
    /* The cabinet is full bleed: roof at row 0, pitch at the last row. The
     * system status bar is 48 px tall and opaque, so on the real panel it ate
     * the whole roof and sliced the KICK OFF strip in half. Hide it while the
     * board owns the glass; the board carries its own dial and its own OFFLINE
     * caption instead, and sc_app_stop() gives the bar back. */
    (void)mosaico_rt_set_status_bar_visible(false);
#endif
    sc_net_set_ingest(poller_ingest);
    sc_net_set_feed_ingest(app_feed_ingest);
    (void)sc_net_start();

    /* First frame immediately: the surface must never show the placeholder. */
    board_read(&s_read);
    render_now(now, SC_GUARD_NORMAL, false);
    canvas_present();
    s_need = false;
    return true;
}

void sc_app_stop(void)
{
    if (!s_running) return;
    s_running = false;
    sc_net_stop();
    /* Crests live in PSRAM only; leaving the app gives the memory back. */
    sc_crest_reset();
    sc_alert_deinit();
    sc_led_deinit();
#ifndef SC_LED_HOST
    /* Hand the status bar back: the rest of the system (settings, control
     * centre) expects the default chrome. */
    (void)mosaico_rt_set_status_bar_visible(true);
#endif
#ifdef MOSAICO_PRODUCT_SCENE
    esp_gsp_handle_t ui = mosaico_gsp_product_ui();
    if (ui != NULL) {
        (void)esp_gsp_canvas_set_draw_cb(ui, MOSAICO_GSP_PRODUCT_SCORE_BIND_SURFACE,
                                         NULL, NULL);
    }
#endif
}

void sc_app_deinit(void)
{
    sc_app_stop();
    if (s_fb) {
#ifdef ESP_PLATFORM
        heap_caps_free(s_fb);
#else
        free(s_fb);
#endif
        s_fb = NULL;
    }
}

uint32_t sc_app_frame_interval_ms(void) { return SC_FRAME_MS; }

/* ---- frame ------------------------------------------------------------- */

static void drain_goals(uint32_t now_ms)
{
    uint32_t r = atomic_load_explicit(&s_goal_r, memory_order_relaxed);
    const uint32_t w = atomic_load_explicit(&s_goal_w, memory_order_acquire);
    while (r != w) {
        const sc_goal_t g = s_goals[r % SC_GOAL_RING];
        ++r;
        atomic_store_explicit(&s_goal_r, r, memory_order_release);

        memcpy(s_goal_team, g.team_name[0] ? g.team_name : g.team_abbr,
               sizeof(s_goal_team));
        memcpy(s_goal_team_id, g.team_id, sizeof(s_goal_team_id));
        s_goal_home = g.home_score;
        s_goal_away = g.away_score;
        s_goal_kind = g.kind ? g.kind : SC_EV_GOAL;
        s_goal_minute = (g.minute > 0) ? (uint16_t)g.minute : 0;
        s_goal_start = now_ms;
        s_goal_until = now_ms + SC_GOAL_TAKEOVER_MS;
        s_recheck_at = now_ms + SC_RECHECK_MS;
        sc_guard_touch(&s_guard, now_ms);
        /* A goal must take the panel back from DIM/SAVER/DEEP, not merely dim
         * it further: hold NORMAL for the whole takeover plus a beat. */
        sc_guard_hold(&s_guard, now_ms, SC_GOAL_TAKEOVER_MS + 2000u);

        /* Which side scored: compare the payload against the board we painted
         * last frame. The strip's chase runs in the scorer's colour, so this
         * decision has to be made before the board is refreshed. */
        int side = 1;
        for (int i = 0; i < s_read.count; ++i) {
            if (strcmp(s_read.m[i].id, g.event_id) == 0) {
                side = (g.home_score > s_read.m[i].home_score) ? 0 : 1;
                break;
            }
        }
        sc_led_event(side, s_goal_kind, now_ms);
        sc_led_set_scores((int)g.home_score, (int)g.away_score);

        sc_alert_event(s_goal_kind);
    }
}

static uint32_t sig_mix32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

/* Dirty-frame signature. Every time-driven element drawn by sc8_render must
 * be represented here: in NORMAL and DIM the drift offsets are dx=dy=0, so a
 * signature built only from data counters freezes animations and the wall
 * clock until the next network poll. Periods mirror the renderers:
 *  - goal takeover: 100 ms phase (redraws at every 200 ms app frame tick)
 *  - wall-clock minute hand + kickoff "soon" window: 1 s epoch tick
 *  - LIVE indicator dot: 500 ms blink (row_board only, drawn for vis==2 or 3)
 *  - single-match event banner & perimeter lamp ring: STEADY, no blink phase
 *  - quad page turn: 4500 ms (more than 4 visible matches)
 * SAVER's night face has no blinking parts and redraws on integer dx/dy moves. */
static uint32_t frame_signature(uint32_t now_ms, uint8_t mode, bool goal_active)
{
    int vis = 0;
    for (int i = 0; i < s_read.count && i < SC_MAX_MATCHES; ++i) {
        if (!(s_skip_mask & (1u << i))) ++vis;
    }

    uint32_t time_sig = 0;
    if (goal_active) {
        time_sig = now_ms / 100u;
    } else if (mode == SC_GUARD_NORMAL || mode == SC_GUARD_DIM) {
        const int64_t ep = now_epoch();
        time_sig = (ep > 0) ? (uint32_t)ep : 0u;
        if ((vis == 2 || vis == 3) && sc_board_live_count(&s_read) > 0) {
            time_sig ^= ((now_ms / 500u) & 1u) * 0x9E3779B9u;
        }
        if (vis > 4) {
            time_sig ^= (now_ms / 4500u) * 0xC2B2AE35u;
        }
    }

    const uint32_t h =
        sig_mix32((uint32_t)(int32_t)s_guard.dx * 73856093u) ^
        sig_mix32((uint32_t)(int32_t)s_guard.dy * 19349663u) ^
        sig_mix32(s_read.updated_ms) ^
        sig_mix32((uint32_t)mode ^ (goal_active ? 0x80000000u : 0u) ^
                  ((uint32_t)s_skip_mask << 8)) ^
        sig_mix32(time_sig);
    return h ? h : 1u;
}

void sc_app_frame(uint32_t now_ms)
{
    if (!s_running) return;

    drain_goals(now_ms);
    board_read(&s_read);
    track_finals(now_ms, &s_read);
    enforce_freshness(now_ms, &s_read);

    const bool goal_active = s_goal_until != 0 && (int32_t)(s_goal_until - now_ms) > 0;

    /* Live match, near kickoff or active goal: tracked for status reporting;
     * auto guard tops out at SAVER for every state (never one-dot DEEP). */
    const bool busy = goal_active || sc_board_live_count(&s_read) > 0 ||
                      kickoff_is_near();
    sc_guard_set_busy(&s_guard, busy);

    const uint8_t mode = sc_guard_update(&s_guard, now_ms);

    /* The strip follows the match on screen; with nothing on the board it goes
     * dark, which is also the cheapest state for six WS2812s. */
    if (s_read.count == 0) {
        sc_led_set_scores(0, 0);
    } else {
        sc_led_set_scores((int)s_read.m[0].home_score, (int)s_read.m[0].away_score);
    }
    sc_led_tick(now_ms);

    const uint32_t sig = frame_signature(now_ms, mode, goal_active);
    if (!s_need && sig == s_last_sig) return;

    /* AMOLED protection comes from unlit pixels (SAVER is ~94-96% pure black)
     * plus continuous drift. The old 60 s wash queued an all-black invalidate
     * and overwrote it in the same tick before composition, so it never
     * reached the panel; it has been removed. */
    render_now(now_ms, mode, goal_active);
    canvas_present();
    s_last_sig = sig;
    s_need = false;
}

/* ---- input ------------------------------------------------------------- */

bool sc_app_tap(int16_t x, int16_t y)
{
    (void)x;
    (void)y;
    if (!s_running) return false;

    const uint32_t now = app_now_ms();
    /* A tap wakes the panel; a second tap in the same screen pulls fresh data. */
    if (s_guard.mode != SC_GUARD_NORMAL || (s_goal_until != 0)) {
        sc_guard_touch(&s_guard, now);
        s_goal_until = 0;
        s_need = true;
        return true;
    }
    sc_net_refresh_now();
    s_need = true;
    return true;
}

void sc_app_event(uint16_t type, const void *payload, size_t payload_size)
{
    (void)payload;
    (void)payload_size;
    if (!s_running) return;
    switch (type) {
        case MOSAICO_PRODUCT_EVENT_INVALIDATE:
        case MOSAICO_PRODUCT_EVENT_NETWORK:
        case MOSAICO_PRODUCT_EVENT_TIME_SYNC:
        case MOSAICO_PRODUCT_EVENT_POWER:
        case MOSAICO_PRODUCT_EVENT_PANEL:
        case MOSAICO_PRODUCT_EVENT_MODE:
        case MOSAICO_PRODUCT_EVENT_STYLE:
            s_need = true;
            break;
        default:
            break;
    }
}

/* ---- test hooks -------------------------------------------------------- */

const sc_board_t *sc_app_board(void)
{
    board_read(&s_read);
    return &s_read;
}

uint8_t sc_app_guard_mode(void) { return s_guard.mode; }

bool sc_app_goal_flash_active(void)
{
    return s_goal_until != 0 && (int32_t)(s_goal_until - app_now_ms()) > 0;
}

uint16_t sc_app_fb_pixel(int x, int y)
{
    if (!s_fb || x < 0 || y < 0 || x >= SC_LCD_W || y >= SC_LCD_H) return 0;
    return s_fb[(size_t)y * SC_LCD_W + x];
}

#ifndef ESP_PLATFORM
void sc_app_test_set_now(uint32_t now_ms) { s_test_now = now_ms; }
#endif
