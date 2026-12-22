/* Score Box — 480x480 self-drawn composition.
 *
 * The panel is an AMOLED: any pixel that keeps emitting the same value for
 * hours is what damages it. This renderer therefore never draws the same
 * composition twice in a row (the guard offsets every element by up to 14 px
 * whole pixels), keeps large areas near-black, avoids pure white, and hands
 * the guard the freedom to dim or collapse the layout.
 *
 * This is a match *hanger*, not a league browser. Three states, chosen by
 * what is actually on today:
 *
 *   IDLE   nothing worth watching -> a dim ambience screen with the next
 *          kickoff and the eight club crests, drifting.
 *   MATCH  one or two matches -> full-bleed score cards, one above the other
 *          when two clubs play at the same time.
 *   GOAL   a goal just landed -> the screen is taken over for eight seconds.
 */
#ifndef SCORE_RENDER_H
#define SCORE_RENDER_H

#include "mosaico_gfx.h"
#include "score_model.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const sc_board_t *board;
    uint8_t guard_mode;      /* sc_guard_mode_t */
    int16_t dx;              /* whole-pixel burn-in offset */
    int16_t dy;
    int32_t tz_offset_sec;   /* local time = UTC + offset */
    int64_t now_epoch;       /* 0 when the clock is not synced */
    uint32_t now_ms;
    bool network_online;
    bool synced;
    uint32_t update_age_ms;
    /* Board slots the app wants hidden (a match that finished a while ago). */
    uint32_t skip_mask;
    /* The feed's clock stopped advancing on a live match: say so instead of
     * showing a score that may already be wrong. */
    bool data_stale;
    /* Goal takeover: full screen, both scores, eight seconds. */
    bool goal_active;
    char goal_team[SC_NAME_CAP];
    char goal_team_id[SC_ID_CAP];
    int16_t goal_home;
    int16_t goal_away;
    /* What kind of event took the screen: 0 goal, 1 penalty, 2 own goal,
     * 7 red card. Sourced from ESPN's competition details. */
    uint8_t goal_kind;
    uint16_t goal_minute;
    /* Milliseconds since the takeover began: the goal face is a timed cartoon,
     * so every frame needs to know where it is on the clock. */
    uint32_t goal_ms;
} sc_view_t;

void sc_render(mosaico_canvas_t *c, const sc_view_t *v);
void sc_render_black(mosaico_canvas_t *c);

/* Kept for the host tests: the product no longer pages. */
int sc_page_count(const sc_board_t *b);

#ifdef __cplusplus
}
#endif
#endif /* SCORE_RENDER_H */
