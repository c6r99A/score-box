/* Score Box — pure, UI-free match model.
 *
 * Everything in this module is deterministic and allocation-free so the same
 * code runs on the board and in the host simulator tests. Networking, drawing
 * and feedback live in their own modules. */
#ifndef SCORE_MODEL_H
#define SCORE_MODEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SC_LCD_W 480
#define SC_LCD_H 480

#define SC_MAX_MATCHES 12
#define SC_LEAGUE_COUNT 5
#define SC_TEAM_COUNT 8

#define SC_ID_CAP     24
/* Chinese is three bytes per hanzi, so these caps are byte counts, not glyph
 * counts: 24 bytes holds seven hanzi ("比利亚雷亚尔" is six, 18 bytes) and 32
 * holds ten for the long display name. The old 8-byte field ran off its end and
 * ate the neighbouring name. */
#define SC_ABBR_CAP   24
#define SC_NAME_CAP   32
#define SC_TAG_CAP    10
#define SC_DETAIL_CAP 20
/* Asset key for the temporary feed: a short slug, not a URL. The host part of
 * both the badge and the live feed is fixed by the build (SC_EXTRA_IMG_BASE /
 * SC_EXTRA_FEED_BASE), so a contributor only ever types "nmar-farewell-home"
 * and cannot bend the client somewhere else. */
#define SC_ASSET_KEY_CAP 24

typedef enum {
    SC_STATE_PRE = 0,
    SC_STATE_LIVE,
    SC_STATE_FINAL,
} sc_state_t;

/* What the fixture is. Football keeps the stadium face; everything else has no
 * pitch, no goal net and no goal cue, because a basketball game drawn on turf
 * is a bug the owner can see from the sofa. */
typedef enum {
    SC_SPORT_FOOTBALL = 0,
    SC_SPORT_BASKETBALL,
    SC_SPORT_SNOOKER,
    SC_SPORT_OTHER,
} sc_sport_t;

/* What the takeover screen is showing. Numbers are the wire values used by
 * sc_goal_t.kind and sc_view_t.goal_kind; 7 is deliberately not 4 so a red
 * card can never be mistaken for a four-goal run. */
typedef enum {
    SC_EV_NONE = 0,
    SC_EV_GOAL = 1,
    SC_EV_PENALTY = 2,
    SC_EV_OWN = 3,
    SC_EV_RED = 7,
    /* A penalty that was missed or saved: no scoreline change, so it can only
     * come from the details feed -- and it needs its own cue, because a miss
     * sounding like a goal is worse than silence. */
    SC_EV_MISS = 8,
} sc_ev_t;

typedef struct {
    const char *espn_id;   /* ESPN team id, e.g. "86". */
    const char *abbr;      /* ESPN abbreviation, e.g. "RMA". */
    const char *name;      /* ESPN short display name. */
    const char *league;    /* League tag the club belongs to. */
} sc_team_t;

typedef struct {
    char id[SC_ID_CAP];          /* ESPN event id, stable across polls. */
    uint8_t league_idx;
    char league_tag[SC_TAG_CAP];
    char home_abbr[SC_ABBR_CAP];
    char away_abbr[SC_ABBR_CAP];
    char home_name[SC_NAME_CAP];
    char away_name[SC_NAME_CAP];
    /* ESPN team ids: the only key the crest cache needs, and the same key for
     * every club on the board -- that is what keeps crests uniform. */
    char home_id[SC_ID_CAP];
    char away_id[SC_ID_CAP];
    int16_t home_score;
    int16_t away_score;
    uint8_t state;               /* sc_state_t */
    char detail[SC_DETAIL_CAP];  /* "67'", "HT", "FT" (empty for PRE) */
    int16_t minute;              /* -1 when unknown */
    int64_t start_epoch;         /* UTC kickoff, seconds since epoch */
    /* Most recent key event ESPN lists in competitions[].details. It is what
     * lets the screen tell a penalty from a tap-in, and raise a red card at
     * all -- neither is visible in the scoreline. */
    uint8_t ev_kind;             /* sc_ev_t */
    char ev_team_id[SC_ID_CAP];
    int16_t ev_minute;           /* -1 when the feed gives no clock */
    uint8_t red_home;
    uint8_t red_away;

    /* ---- 临时工单接口 (2026-12-23) ------------------------------------
     * A match the contributor invents has no ESPN id, so the client cannot look
     * anything up for it: the badge, the live number and the sport all have to
     * arrive with the record. Empty strings mean "not supplied" and every
     * consumer has to survive that, because a half-filled record is the normal
     * case in the first ten minutes of a surprise fixture. */
    char home_crest[SC_ASSET_KEY_CAP]; /* image key, "" -> initials shield */
    char away_crest[SC_ASSET_KEY_CAP];
    char feed[SC_ASSET_KEY_CAP];       /* live feed key, "" -> static record */
    uint16_t rev;                      /* bumped by the contributor: newer wins */
    uint8_t sport;                     /* sc_sport_t */
    uint16_t color_home;               /* RGB565 accent, 0 -> derived default */
    uint16_t color_away;
} sc_match_t;

typedef struct {
    sc_match_t m[SC_MAX_MATCHES];
    uint8_t count;
    uint32_t updated_ms;   /* device monotonic ms of the last merge */
    uint8_t live_mask;     /* bit per league that currently has a live match */
    uint8_t ok_mask;       /* bit per league fetched successfully */
    uint32_t fetch_ms[SC_LEAGUE_COUNT]; /* last successful fetch per league */
} sc_board_t;

typedef struct {
    char event_id[SC_ID_CAP];
    char team_abbr[SC_ABBR_CAP];
    char team_name[SC_NAME_CAP];
    char team_id[SC_ID_CAP];
    int16_t home_score;
    int16_t away_score;
    int16_t minute;
    uint8_t kind;                /* sc_ev_t: what the screen should show */
} sc_goal_t;

const sc_team_t *sc_teams(void);
int sc_team_count(void);
int sc_team_index_by_id(const char *espn_id);
bool sc_team_tracked_id(const char *espn_id);
/* Chinese name for a rival club (the eight tracked clubs use sc_teams()
 * instead). NULL when the id is unknown, in which case the caller keeps the
 * ESPN name rather than inventing one. */
const char *sc_team_zh_name(const char *espn_id);

const char *sc_league_tag(uint8_t league_idx);

/* Parse one ESPN scoreboard payload and append the tracked matches to `out`.
 * Returns the number of matches written (0 on malformed input). */
int sc_parse_league(const char *json, size_t len, uint8_t league_idx,
                    sc_match_t *out, int cap);

void sc_board_init(sc_board_t *b);
/* Replace every match of `league_idx` with `list`, keeping other leagues. */
void sc_board_merge_league(sc_board_t *b, uint8_t league_idx,
                           const sc_match_t *list, int count, uint32_t now_ms);

/* ===== 2026-12-23 S赛临时工单层 =====
 * 几年才一次的偶发赛事（告别赛/单场决赛/临时大赛）走独立通道：不进 k_urls、
 * 不进 k_league_tags、不加 SC_LEAGUE_COUNT，因此不增加任何常驻联赛成本。
 * 标记位取 SC_LEAGUE_COUNT（=5），它只当数据值比较，不索引任何数组；
 * 1u<<5 = 32 仍在 live_mask(8bit) 范围内，不会污染联赛位。 */
#define SC_EXTRA_LEAGUE_IDX ((uint8_t)SC_LEAGUE_COUNT)

/* 解析 extra/events.json（顶层数组），过期条目直接丢弃。返回写入条数。 */
int sc_parse_extra(const char *json, size_t len, sc_match_t *out, int cap);

/* 用 extra 层整体替换 board 里的临时条目，并排在最前（偶发赛事要显眼）。 */
void sc_board_merge_extra(sc_board_t *b, const sc_match_t *list, int count,
                          uint32_t now_ms);
int sc_board_live_count(const sc_board_t *b);
int sc_board_count_state(const sc_board_t *b, int state);

/* Compare two snapshots and emit one goal per increased score. */
int sc_detect_goals(const sc_board_t *prev, const sc_board_t *cur,
                    sc_goal_t *out, int cap);

#define SC_POLL_LIVE_MS 30000u
#define SC_POLL_IDLE_MS 600000u
uint32_t sc_league_poll_interval_ms(const sc_board_t *b, uint8_t league_idx);

/* ---- Burn-in guard (AMOLED safety) --------------------------------------
 * A static 480x480 RGB565 image left on the panel damages it, so the idle
 * ladder dims the full board (DIM, held still so nothing is cut) and then
 * switches to a low-emission night face that drifts continuously (SAVER).
 * Inactivity NEVER auto-enters the single-dot DEEP face: pure black with one
 * 4x4 dot is indistinguishable from a powered-off screen to the user, while
 * SAVER already keeps ~94-96% of pixels fully off (0x0000) and moving. */
typedef enum {
    SC_GUARD_NORMAL = 0, /* user just interacted or a goal just landed */
    SC_GUARD_DIM,        /* 60 s idle: dimmed full board, dx=dy=0 (no drift) */
    SC_GUARD_SAVER,      /* 3 min idle: minimal night face, low light, drifts */
    SC_GUARD_DEEP,       /* legacy one-dot face: kept in enum, never auto-entered */
} sc_guard_mode_t;

#define SC_GUARD_DIM_AFTER_MS   60000u
#define SC_GUARD_SAVER_AFTER_MS 180000u
/* Legacy threshold, kept for source compatibility only (auto guard caps at
 * SC_GUARD_SAVER). */
#define SC_GUARD_DEEP_AFTER_MS  600000u

typedef struct {
    uint32_t last_active_ms;
    uint32_t enter_ms;
    uint32_t last_shift_ms;
    /* While now < hold_until_ms the panel is forced back to NORMAL: a goal has
     * to light the screen even if the board has been idle for ten minutes. */
    uint32_t hold_until_ms;
    int16_t dx;
    int16_t dy;
    uint8_t mode;
    /* Set while a match is live, near kickoff or a goal is on screen. Retained
     * for state reporting; automatic ceiling is SAVER for all states. */
    bool busy;
} sc_guard_t;

void sc_guard_init(sc_guard_t *g, uint32_t now_ms);
void sc_guard_touch(sc_guard_t *g, uint32_t now_ms);
/* Wake the panel and keep it at NORMAL for hold_ms: used when a goal lands on
 * an idle screen, which must not merely dim but actually take over. */
void sc_guard_hold(sc_guard_t *g, uint32_t now_ms, uint32_t hold_ms);
void sc_guard_set_busy(sc_guard_t *g, bool busy);
/* Recompute mode and the pixel offset. Returns the new mode. */
uint8_t sc_guard_update(sc_guard_t *g, uint32_t now_ms);
/* Overlay alpha for dim_adaptive(): applied only to SC_GUARD_DIM in normal
 * rendering (SAVER uses face_night's own low-light palette). */
uint8_t sc_guard_dim_alpha(uint8_t mode);
/* X-axis Lissajous orbit period (ms) of the night-face drift; the Y axis uses
 * an incommensurate longer period (X + 74 s) to trace a wide band. */
uint32_t sc_guard_shift_period_ms(uint8_t mode);

#ifdef __cplusplus
}
#endif
#endif /* SCORE_MODEL_H */
