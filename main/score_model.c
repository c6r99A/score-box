/* Score Box — pure match model, goal detection, polling cadence and the
 * AMOLED burn-in guard. No allocation, no I/O, no drawing. */
#include "score_model.h"

#include <string.h>

/* The eight clubs the owner asked for, with their stable ESPN ids. */
static const sc_team_t k_teams[SC_TEAM_COUNT] = {
    { "86",   "皇马", "皇家马德里",  "西甲" },
    { "83",   "巴萨", "巴塞罗那",    "西甲" },
    { "160",  "巴黎", "巴黎圣日耳曼", "法甲" },
    { "132",  "拜仁", "拜仁慕尼黑",  "德甲" },
    { "382",  "曼城", "曼城",        "英超" },
    { "363",  "切尔西", "切尔西",     "英超" },
    { "359",  "阿森纳", "阿森纳",     "英超" },
    { "364",  "利物浦", "利物浦",     "英超" },
};

static const char *const k_league_tags[SC_LEAGUE_COUNT] = {
    "英超", "西甲", "德甲", "法甲", "欧冠",
};

const sc_team_t *sc_teams(void) { return k_teams; }
int sc_team_count(void) { return SC_TEAM_COUNT; }

/* Rivals of the eight clubs above, in the four leagues the owner follows plus
 * the Champions-League sides from other countries. Chinese is the whole point:
 * an ESPN three-letter code ("DEP", "BMG") reads as noise on a 480 px circle,
 * and "拉科鲁尼亚" fits in 15 bytes. Every id here is the one ESPN actually
 * returns, verified against the current scoreboard feed, so a match never falls
 * back to English. Kept in .rodata (flash), not RAM. */
typedef struct {
    const char *espn_id;
    const char *zh;
} sc_zh_t;

static const sc_zh_t k_zh[] = {
    /* Premier League */
    { "362", "维拉" },     { "349", "伯恩茅斯" }, { "337", "布伦特" },
    { "331", "布莱顿" },   { "388", "考文垂" },   { "384", "水晶宫" },
    { "368", "埃弗顿" },   { "370", "富勒姆" },   { "306", "赫尔城" },
    { "373", "伊普斯" },   { "357", "利兹联" },   { "360", "曼联" },
    { "361", "纽卡" },     { "393", "森林" },     { "366", "桑德兰" },
    { "367", "热刺" },
    /* La Liga */
    { "96", "阿拉维斯" },  { "93", "毕尔巴鄂" }, { "1068", "马竞" },
    { "244", "贝蒂斯" },   { "85", "塞尔塔" },   { "90", "拉科" },
    { "3751", "埃尔切" },  { "88", "西班牙人" }, { "243", "塞维利亚" },
    { "2922", "赫塔费" },  { "1538", "莱万特" }, { "99", "马拉加" },
    { "97", "奥萨苏纳" },  { "87", "桑坦德" },   { "101", "巴列卡" },
    { "89", "皇社" },      { "94", "瓦伦" },     { "102", "比利亚" },
    /* Ligue 1 */
    { "7868", "昂热" },    { "172", "欧塞尔" },  { "6997", "布雷斯特" },
    { "3236", "勒阿弗尔" }, { "2697", "勒芒" },  { "175", "朗斯" },
    { "166", "里尔" },     { "273", "洛里昂" },  { "167", "里昂" },
    { "176", "马赛" },     { "174", "摩纳哥" },  { "2502", "尼斯" },
    { "169", "雷恩" },     { "180", "斯堡" },    { "179", "图卢兹" },
    { "170", "特鲁瓦" },
    /* Bundesliga */
    { "122", "科隆" },     { "268", "门兴" },    { "124", "多特" },
    { "3841", "奥格斯堡" }, { "598", "柏林联" }, { "125", "法兰克福" },
    { "126", "弗赖堡" },   { "127", "汉堡" },    { "131", "勒沃" },
    { "2950", "美因茨" },  { "11420", "莱比锡" }, { "3307", "帕德博恩" },
    { "133", "沙尔克" },   { "134", "斯图加特" }, { "10388", "埃尔弗" },
    { "7911", "霍芬海姆" }, { "137", "不莱梅" },
    /* Champions League, clubs outside the four leagues above */
    { "887", "AEK" },      { "104", "罗马" },    { "2980", "博多" },
    { "570", "布鲁日" },   { "2572", "科莫" },   { "437", "波尔图" },
    { "436", "费内巴切" }, { "142", "费耶诺德" }, { "432", "加拉" },
    { "110", "国米" },     { "4411", "林茨" },   { "114", "那不勒斯" },
    { "148", "埃因霍温" }, { "21922", "沙巴巴库" }, { "493", "矿工" },
    { "494", "斯拉维亚" }, { "521", "布拉迪" },  { "2250", "葡体" },
    { "510", "维京" },
};

const char *sc_team_zh_name(const char *espn_id)
{
    if (!espn_id || !espn_id[0]) return NULL;
    for (size_t i = 0; i < sizeof(k_zh) / sizeof(k_zh[0]); ++i) {
        if (strcmp(k_zh[i].espn_id, espn_id) == 0) return k_zh[i].zh;
    }
    return NULL;
}

int sc_team_index_by_id(const char *espn_id)
{
    if (!espn_id) return -1;
    for (int i = 0; i < SC_TEAM_COUNT; ++i) {
        if (strcmp(k_teams[i].espn_id, espn_id) == 0) return i;
    }
    return -1;
}

bool sc_team_tracked_id(const char *espn_id) { return sc_team_index_by_id(espn_id) >= 0; }

const char *sc_league_tag(uint8_t league_idx)
{
    return league_idx < SC_LEAGUE_COUNT ? k_league_tags[league_idx] : "OTHER";
}

void sc_board_init(sc_board_t *b)
{
    if (!b) return;
    memset(b, 0, sizeof(*b));
}

static int match_rank(const sc_match_t *m)
{
    switch (m->state) {
        case SC_STATE_LIVE: return 0;
        case SC_STATE_PRE: return 1;
        default: return 2;
    }
}

static bool match_before(const sc_match_t *a, const sc_match_t *b)
{
    const int ra = match_rank(a), rb = match_rank(b);
    if (ra != rb) return ra < rb;
    if (a->state == SC_STATE_LIVE) return a->minute > b->minute;
    return a->start_epoch < b->start_epoch;
}

static void recompute_live(sc_board_t *b)
{
    uint8_t mask = 0;
    /* Defensive clamp: a corrupted count used to send this loop straight past
     * the end of b->m and fault. The real fix is the stack fix upstream, but a
     * count can never legitimately exceed the array, so never trust it. */
    if (b->count > SC_MAX_MATCHES) b->count = SC_MAX_MATCHES;
    for (int i = 0; i < b->count; ++i) {
        const uint8_t li = b->m[i].league_idx;
        if (b->m[i].state == SC_STATE_LIVE && li < 32) mask |= (uint8_t)(1u << li);
    }
    b->live_mask = mask;
}

/* Three kilobytes of match records: kept out of the caller's stack, where it
 * shared an 8 KB task with the network buffer and overflowed it. The board is
 * single-writer (the poller), so one scratch copy is enough. */
static sc_match_t s_merge_buf[SC_MAX_MATCHES];

void sc_board_merge_league(sc_board_t *b, uint8_t league_idx,
                           const sc_match_t *list, int count, uint32_t now_ms)
{
    if (!b || league_idx >= SC_LEAGUE_COUNT) return;

    sc_match_t *merged = s_merge_buf;
    int n = 0;
    for (int i = 0; i < b->count && n < SC_MAX_MATCHES; ++i) {
        if (b->m[i].league_idx != league_idx) merged[n++] = b->m[i];
    }
    for (int i = 0; i < count && n < SC_MAX_MATCHES; ++i) merged[n++] = list[i];

    /* Insertion sort keeps the board stable and readable in the UI. */
    for (int i = 1; i < n; ++i) {
        sc_match_t key = merged[i];
        int j = i - 1;
        while (j >= 0 && match_before(&key, &merged[j])) {
            merged[j + 1] = merged[j];
            --j;
        }
        merged[j + 1] = key;
    }

    memcpy(b->m, merged, sizeof(sc_match_t) * (size_t)n);
    b->count = (uint8_t)n;
    b->updated_ms = now_ms;
    b->ok_mask |= (uint8_t)(1u << league_idx);
    b->fetch_ms[league_idx] = now_ms;
    recompute_live(b);
}

/* S赛临时工单层：整体替换临时条目，其余联赛原序不动。
 * 临时层放最前——偶发赛事就该抢眼；不写 ok_mask/fetch_ms，因为它不是联赛。
 * 单列一个函数而不是复用 sc_board_merge_league，是为了绝不动联赛数组与宏，
 * 常驻五联赛的行为与成本保持逐字节不变。 */
void sc_board_merge_extra(sc_board_t *b, const sc_match_t *list, int count,
                          uint32_t now_ms)
{
    if (!b) return;

    sc_match_t *buf = s_merge_buf;
    int n = 0;
    for (int i = 0; i < count && n < SC_MAX_MATCHES; ++i) {
        buf[n] = list[i];
        buf[n].league_idx = SC_EXTRA_LEAGUE_IDX;
        ++n;
    }
    for (int i = 0; i < b->count && n < SC_MAX_MATCHES; ++i) {
        if (b->m[i].league_idx == SC_EXTRA_LEAGUE_IDX) continue;
        buf[n++] = b->m[i];
    }

    memcpy(b->m, buf, sizeof(sc_match_t) * (size_t)n);
    b->count = (uint8_t)n;
    b->updated_ms = now_ms;
    recompute_live(b);
}

int sc_board_live_count(const sc_board_t *b)
{
    if (!b) return 0;
    int n = 0;
    for (int i = 0; i < b->count; ++i) {
        if (b->m[i].state == SC_STATE_LIVE) ++n;
    }
    return n;
}

int sc_board_count_state(const sc_board_t *b, int state)
{
    if (!b) return 0;
    int n = 0;
    for (int i = 0; i < b->count; ++i) {
        if (b->m[i].state == state) ++n;
    }
    return n;
}

int sc_detect_goals(const sc_board_t *prev, const sc_board_t *cur,
                    sc_goal_t *out, int cap)
{
    if (!prev || !cur || !out || cap <= 0) return 0;
    int written = 0;
    for (int i = 0; i < cur->count && written < cap; ++i) {
        const sc_match_t *c = &cur->m[i];
        if (c->state != SC_STATE_LIVE) continue;
        const sc_match_t *p = NULL;
        for (int j = 0; j < prev->count; ++j) {
            if (strcmp(prev->m[j].id, c->id) == 0) { p = &prev->m[j]; break; }
        }
        if (!p || p->state != SC_STATE_LIVE) continue;

        const int dh = (int)c->home_score - (int)p->home_score;
        const int da = (int)c->away_score - (int)p->away_score;
        /* A sending-off does not touch the scoreline, so it needs its own
         * trigger: the per-side red count from the details feed. */
        const int red_h = (int)c->red_home - (int)p->red_home;
        const int red_a = (int)c->red_away - (int)p->red_away;
        if (dh <= 0 && da <= 0 && red_h <= 0 && red_a <= 0) continue;

        sc_goal_t g;
        memset(&g, 0, sizeof(g));
        strncpy(g.event_id, c->id, sizeof(g.event_id) - 1u);
        if (dh <= 0 && da <= 0) {
            /* Red card only. */
            const bool home_red = (red_h > 0);
            const char *abbr = home_red ? c->home_abbr : c->away_abbr;
            const char *name = home_red ? c->home_name : c->away_name;
            const char *tid = home_red ? c->home_id : c->away_id;
            strncpy(g.team_abbr, abbr, sizeof(g.team_abbr) - 1u);
            strncpy(g.team_name, name, sizeof(g.team_name) - 1u);
            strncpy(g.team_id, tid, sizeof(g.team_id) - 1u);
            g.kind = SC_EV_RED;
            g.home_score = c->home_score;
            g.away_score = c->away_score;
            g.minute = (c->ev_kind == SC_EV_RED) ? c->ev_minute : c->minute;
            out[written++] = g;
            continue;
        }
        if (dh >= da) {
            strncpy(g.team_abbr, c->home_abbr, sizeof(g.team_abbr) - 1u);
            strncpy(g.team_name, c->home_name, sizeof(g.team_name) - 1u);
            strncpy(g.team_id, c->home_id, sizeof(g.team_id) - 1u);
        } else {
            strncpy(g.team_abbr, c->away_abbr, sizeof(g.team_abbr) - 1u);
            strncpy(g.team_name, c->away_name, sizeof(g.team_name) - 1u);
            strncpy(g.team_id, c->away_id, sizeof(g.team_id) - 1u);
        }
        /* Penalty vs tap-in comes from the details feed; an own goal belongs
         * to the side that conceded, so the id check must not apply to it. */
        g.kind = SC_EV_GOAL;
        if (c->ev_kind == SC_EV_OWN) {
            g.kind = SC_EV_OWN;
        } else if (c->ev_kind == SC_EV_PENALTY && c->ev_team_id[0] &&
                   strcmp(c->ev_team_id, g.team_id) == 0) {
            g.kind = SC_EV_PENALTY;
        }
        g.home_score = c->home_score;
        g.away_score = c->away_score;
        g.minute = c->minute;
        out[written++] = g;
    }
    return written;
}

uint32_t sc_league_poll_interval_ms(const sc_board_t *b, uint8_t league_idx)
{
    if (b && league_idx < SC_LEAGUE_COUNT && (b->live_mask & (1u << league_idx))) {
        return SC_POLL_LIVE_MS;
    }
    return SC_POLL_IDLE_MS;
}

/* ---- burn-in guard ---------------------------------------------------- */

static int16_t shift_amp(uint8_t mode)
{
    switch (mode) {
        /* Pixels. The picture has to travel far enough to actually vacate a
         * region, so the walk is a large fraction of the panel, not a wobble
         * around the origin. */
        /* Pixels. The night face is stamped without a wrap, so its amplitude is
         * capped by the widest composition it has to carry: two 14-cell badges
         * 70 cells apart span 336 px, leaving (480-336)/2 = 72 px of travel on
         * each axis. Still 12x the wobble the owner rejected, and the whole
         * block now crosses 144 px of panel instead of smearing its edge. */
        /* DIM holds the match board, and the board is full bleed: roof at the
         * top edge, pitch at the bottom. Any travel at all pushes it off the
         * panel, and a wrapped copy slices "利物浦" in half. A two-minute
         * static dim is harmless; a dim page with half a word in it reads as a
         * broken panel. So DIM does not move and the night face does the
         * travelling. */
        case SC_GUARD_DIM: return 0;
        case SC_GUARD_SAVER: return 72;
        case SC_GUARD_DEEP: return 180;
        default: return 4;
    }
}

/* One sine period sampled 32 ways, scaled to +/-127. A table beats pulling in
 * libm on the panel side. */
static const int8_t k_orbit[32] = {
      0,  24,  49,  71,  90, 105, 117, 125,
    127, 125, 117, 105,  90,  71,  49,  24,
      0, -24, -49, -71, -90,-105,-117,-125,
   -127,-125,-117,-105, -90, -71, -49, -24,
};

uint32_t sc_guard_shift_period_ms(uint8_t mode)
{
    switch (mode) {
        case SC_GUARD_DEEP: return 307000u;
        case SC_GUARD_SAVER:
        default: return 233000u;
    }
}

/* Sine table position in fixed-point slots (1 slot = 256 units), linearly
 * interpolated so position advances continuously instead of stepping from
 * one table entry to the next every several seconds. */
static int32_t orbit_axis(uint32_t elapsed_ms, uint32_t period_ms, uint32_t shift_idx)
{
    const uint32_t pos = (uint32_t)(((uint64_t)(elapsed_ms % period_ms) * 32u * 256u) / period_ms);
    const uint32_t idx = (uint32_t)((pos >> 8) + shift_idx) & 31u;
    const int32_t frac = (int32_t)(pos & 255u);
    const int32_t a = k_orbit[idx];
    const int32_t b = k_orbit[(idx + 1u) & 31u];
    return a * (256 - frac) + b * frac; /* scaled by 256, within +-32512 */
}

uint8_t sc_guard_dim_alpha(uint8_t mode)
{
    /* Only DIM applies dim_adaptive() to the match board in normal rendering.
     * SAVER draws face_night() in its own dark palette (this value is only
     * used if the off-screen scratch canvas allocation ever failed). */
    switch (mode) {
        case SC_GUARD_DIM: return 48u;
        case SC_GUARD_SAVER: return 72u;
        case SC_GUARD_DEEP: return 200u;
        default: return 0u;
    }
}

void sc_guard_init(sc_guard_t *g, uint32_t now_ms)
{
    if (!g) return;
    memset(g, 0, sizeof(*g));
    g->last_active_ms = now_ms;
    g->enter_ms = now_ms;
    g->last_shift_ms = now_ms;
    g->mode = SC_GUARD_NORMAL;
}

void sc_guard_touch(sc_guard_t *g, uint32_t now_ms)
{
    if (!g) return;
    g->last_active_ms = now_ms;
    if (g->mode != SC_GUARD_NORMAL) {
        g->mode = SC_GUARD_NORMAL;
        g->enter_ms = now_ms;
        g->last_shift_ms = now_ms;
        g->dx = 0;
        g->dy = 0;
    }
}

void sc_guard_hold(sc_guard_t *g, uint32_t now_ms, uint32_t hold_ms)
{
    if (!g) return;
    g->hold_until_ms = now_ms + hold_ms;
    sc_guard_touch(g, now_ms);
}

void sc_guard_set_busy(sc_guard_t *g, bool busy)
{
    if (g) g->busy = busy;
}

uint8_t sc_guard_update(sc_guard_t *g, uint32_t now_ms)
{
    if (!g) return SC_GUARD_NORMAL;
    const uint32_t idle = now_ms - g->last_active_ms;
    uint8_t mode;
    /* Auto ceiling is SAVER for every state (idle or busy): SAVER is pure black
     * over ~94-96% of the glass and still carries readable dim text/score, so
     * it protects AMOLED without looking like a dead black screen. */
    if (idle >= SC_GUARD_SAVER_AFTER_MS) mode = SC_GUARD_SAVER;
    else if (idle >= SC_GUARD_DIM_AFTER_MS) mode = SC_GUARD_DIM;
    else mode = SC_GUARD_NORMAL;

    /* A goal outranks the idle ladder: the panel comes all the way back on. */
    if (g->hold_until_ms && (int32_t)(now_ms - g->hold_until_ms) < 0) {
        mode = SC_GUARD_NORMAL;
    } else if (g->hold_until_ms) {
        g->hold_until_ms = 0;
    }

    if (mode != g->mode) {
        g->mode = mode;
        g->enter_ms = now_ms;
        g->last_shift_ms = now_ms;
    }

    /* While someone is watching, the board holds still: a drifting score card
     * under a glance reads as a faulty panel, not as a screen saver. The orbit
     * only starts once the panel has gone idle. DIM keeps the board as well and
     * keeps it in place: the board is full bleed, so drifting it can only cut
     * it. Only the small night face travels. */
    if (mode == SC_GUARD_NORMAL || mode == SC_GUARD_DIM) {
        g->dx = 0;
        g->dy = 0;
        return g->mode;
    }

    /* Orbit, not rock and not stepping. Both axes start at phase 0 so entering
     * SAVER starts cleanly from (0,0) with no initial jump. Two incommensurate
     * periods (233 s and 307 s for SAVER) trace a Lissajous band wide enough
     * to visit every part of the travel region over a few minutes. Sine
     * samples are interpolated at sub-slot resolution, so at the 200 ms app
     * frame tick the offset advances by 0-1 px per frame (~2 px/s peak)
     * rather than jumping up to 14 px every few seconds. */
    const int16_t amp = shift_amp(mode);
    const uint32_t elapsed = now_ms - g->enter_ms;
    const uint32_t px_ms = sc_guard_shift_period_ms(mode);
    const uint32_t py_ms = px_ms + 74000u;
    g->dx = (int16_t)(orbit_axis(elapsed, px_ms, 0u) * (int32_t)amp / 32512);
    g->dy = (int16_t)(orbit_axis(elapsed, py_ms, 0u) * (int32_t)amp / 32512);
    return g->mode;
}
