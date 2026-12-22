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

typedef enum {
    SC_STATE_PRE = 0,
    SC_STATE_LIVE,
    SC_STATE_FINAL,
} sc_state_t;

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
int sc_board_live_count(const sc_board_t *b);
int sc_board_count_state(const sc_board_t *b, int state);

/* Compare two snapshots and emit one goal per increased score. */
int sc_detect_goals(const sc_board_t *prev, const sc_board_t *cur,
                    sc_goal_t *out, int cap);

#define SC_POLL_LIVE_MS 30000u
#define SC_POLL_IDLE_MS 600000u
uint32_t sc_league_poll_interval_ms(const sc_board_t *b, uint8_t league_idx);

/* ---- Burn-in guard (AMOLED safety) --------------------------------------
 * A static 480x480 RGB565 image left on the panel is exactly what damages it,
 * so the composition never sits still: every mode drifts by whole pixels, the
 * idle modes dim the panel, the saver drops to a minimal low-emission glyph,
 * and a periodic full-screen wash clears retained charge. */
typedef enum {
    SC_GUARD_NORMAL = 0, /* user just interacted or a goal just landed */
    SC_GUARD_DIM,        /* 60 s idle: dim overlay, larger drift */
    SC_GUARD_SAVER,      /* 3 min idle: minimal score card, low brightness */
    SC_GUARD_DEEP,       /* 10 min idle: one drifting dot, near black */
} sc_guard_mode_t;

#define SC_GUARD_DIM_AFTER_MS   60000u
#define SC_GUARD_SAVER_AFTER_MS 180000u
#define SC_GUARD_DEEP_AFTER_MS  600000u
#define SC_GUARD_WASH_PERIOD_MS 60000u

typedef struct {
    uint32_t last_active_ms;
    uint32_t enter_ms;
    uint32_t last_shift_ms;
    uint32_t last_wash_ms;
    /* While now < hold_until_ms the panel is forced back to NORMAL: a goal has
     * to light the screen even if the board has been idle for ten minutes. */
    uint32_t hold_until_ms;
    int16_t dx;
    int16_t dy;
    uint8_t mode;
    bool wash_pending;
    /* Set while a match is worth watching: the panel may dim, but the score
     * card must stay complete and legible, so SAVER/DEEP are not allowed. */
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
uint8_t sc_guard_dim_alpha(uint8_t mode);
/* True once per wash period; the caller renders one all-black frame. */
bool sc_guard_take_wash(sc_guard_t *g, uint32_t now_ms);
/* Shift period per mode, used by the app to schedule redraws. */
uint32_t sc_guard_shift_period_ms(uint8_t mode);

#ifdef __cplusplus
}
#endif
#endif /* SCORE_MODEL_H */
