/* Score Box — goal feedback: one haptic pattern plus a short cue chime. */
#ifndef SCORE_ALERT_H
#define SCORE_ALERT_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool sc_alert_init(void);
void sc_alert_deinit(void);
/* Safe to call from any task; never blocks the caller. */
void sc_alert_goal(void);
int sc_alert_count(void);

#ifdef __cplusplus
}
#endif
#endif /* SCORE_ALERT_H */
