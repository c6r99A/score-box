/* Score Box — goal feedback: one haptic pattern plus a short cue chime. */
#ifndef SCORE_ALERT_H
#define SCORE_ALERT_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool sc_alert_init(void);
void sc_alert_deinit(void);
/* Safe to call from any task; never blocks the caller.
 * kind is an sc_ev_t from score_model.h: a goal, a red card and a missed
 * penalty must not sound alike. */
void sc_alert_event(int kind);
/* Shorthand for sc_alert_event(SC_EV_GOAL). */
void sc_alert_goal(void);
int sc_alert_count(void);

#ifdef __cplusplus
}
#endif
#endif /* SCORE_ALERT_H */
