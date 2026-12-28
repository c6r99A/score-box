/* Score Box — the interaction board's six WS2812s as a scoreboard.

 * The rule is "the lamp is the score": lamps 0-2 are the home club's goals,
 * lamps 3-5 the away club's, so a glance across the desk reads 2:1 without
 * looking at the screen. A goal runs a bright 6 s celebration in the scorer's
 * colour, then the bar settles back to the score. No match, no light.
 */
#ifndef SCORE_LED_H
#define SCORE_LED_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Arms both left-slot (GPIO15) and right-slot (GPIO38) WS2812 data lines and paints
 * them dark, so the interaction board lights up in whichever slot it occupies.
 * Returns false if no RMT channel could be claimed. */
bool sc_led_init(void);
void sc_led_deinit(void);

/* Goals per side, 0..3 each. Anything above three is clamped: the bar has three
 * lamps a side and a fourth would just fill the row. */
void sc_led_set_scores(int home, int away);

/* Start the chase. side 0 = home colour, 1 = away colour. */
void sc_led_goal(int side, uint32_t now_ms);

/* Run the pattern for a specific event (an sc_ev_t). A goal chases in the
 * scorer's colour, a red card flashes the whole bar red twice, a missed
 * penalty gives one dim white flash. */
void sc_led_event(int side, int kind, uint32_t now_ms);

/* Called once per rendered frame; drives the chase and rate-limits the strip. */
void sc_led_tick(uint32_t now_ms);

/* Read back lamp idx (0..5) after brightness cap (diagnostics and host tests). */
void sc_led_get_rgb(int idx, uint8_t rgb[3]);

#ifdef __cplusplus
}
#endif
#endif /* SCORE_LED_H */
