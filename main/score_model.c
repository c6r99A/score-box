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
    for (int i = 0; i < b->count; ++i) {
        if (b->m[i].state == SC_STATE_LIVE) mask |= (uint8_t)(1u << b->m[i].league_idx);
    }
    b->live_mask = mask;
}

void sc_board_merge_league(sc_board_t *b, uint8_t league_idx,
                           const sc_match_t *list, int count, uint32_t now_ms)
{
    if (!b || league_idx >= SC_LEAGUE_COUNT) return;

    sc_match_t merged[SC_MAX_MATCHES];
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

/* A closed loop of whole-pixel offsets. The first entry is dead centre, so the
 * composition always starts from the designed position and then walks. */
static const int8_t k_shift[16][2] = {
    { 0,  0}, { 1,  0}, { 2, -1}, { 3,  0},
    { 2,  1}, { 1,  2}, { 0,  3}, {-1,  2},
    {-2,  1}, {-3,  0}, {-2, -1}, {-1, -2},
    { 0, -3}, { 1, -2}, { 2, -1}, { 3,  0},
};

static int16_t shift_amp(uint8_t mode)
{
    switch (mode) {
        case SC_GUARD_DIM: return 6;
        case SC_GUARD_SAVER: return 10;
        case SC_GUARD_DEEP: return 14;
        default: return 3;
    }
}

uint32_t sc_guard_shift_period_ms(uint8_t mode)
{
    switch (mode) {
        case SC_GUARD_DIM: return 1500u;
        case SC_GUARD_SAVER: return 2000u;
        case SC_GUARD_DEEP: return 3000u;
        default: return 1000u;
    }
}

uint8_t sc_guard_dim_alpha(uint8_t mode)
{
    switch (mode) {
        case SC_GUARD_DIM: return 96u;
        case SC_GUARD_SAVER: return 120u;
        case SC_GUARD_DEEP: return 216u;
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
    g->last_wash_ms = now_ms;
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

void sc_guard_set_busy(sc_guard_t *g, bool busy)
{
    if (g) g->busy = busy;
}

uint8_t sc_guard_update(sc_guard_t *g, uint32_t now_ms)
{
    if (!g) return SC_GUARD_NORMAL;
    const uint32_t idle = now_ms - g->last_active_ms;
    uint8_t mode;
    if (idle >= SC_GUARD_DEEP_AFTER_MS) mode = SC_GUARD_DEEP;
    else if (idle >= SC_GUARD_SAVER_AFTER_MS) mode = SC_GUARD_SAVER;
    else if (idle >= SC_GUARD_DIM_AFTER_MS) mode = SC_GUARD_DIM;
    else mode = SC_GUARD_NORMAL;

    /* A live match keeps the full score card: only the dim step is allowed. */
    if (g->busy && mode > SC_GUARD_DIM) mode = SC_GUARD_DIM;

    if (mode != g->mode) {
        g->mode = mode;
        g->enter_ms = now_ms;
        g->last_shift_ms = now_ms;
        return g->mode;
    }

    const uint32_t period = sc_guard_shift_period_ms(mode);
    if (now_ms - g->last_shift_ms >= period) {
        g->last_shift_ms = now_ms;
        const uint32_t step = (now_ms - g->enter_ms) / period;
        const int16_t amp = shift_amp(mode);
        const int8_t *pt = k_shift[step % 16u];
        g->dx = (int16_t)((int)pt[0] * amp / 3);
        g->dy = (int16_t)((int)pt[1] * amp / 3);
    }
    return g->mode;
}

bool sc_guard_take_wash(sc_guard_t *g, uint32_t now_ms)
{
    if (!g) return false;
    if (now_ms - g->last_wash_ms < SC_GUARD_WASH_PERIOD_MS) return false;
    g->last_wash_ms = now_ms;
    return true;
}
