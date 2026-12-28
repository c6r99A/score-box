#include "score_led.h"
#include "score_model.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static int max_ch(const uint8_t rgb[3])
{
    int m = rgb[0];
    if (rgb[1] > m) m = rgb[1];
    if (rgb[2] > m) m = rgb[2];
    return m;
}

static void test_goal_strike_and_sustained_chase_all_six_lit(void)
{
    assert(sc_led_init());
    uint8_t rgb[3];
    for (int i = 0; i < 6; ++i) {
        sc_led_get_rgb(i, rgb);
        assert(max_ch(rgb) == 0);
    }

    /* Away side scores second goal at t=1000ms: immediate full strike on all six. */
    sc_led_event(1, SC_EV_GOAL, 1000u);
    sc_led_tick(1000u);
    for (int i = 0; i < 6; ++i) {
        sc_led_get_rgb(i, rgb);
        assert(max_ch(rgb) >= 60); /* visible cyan strike */
        assert(rgb[2] > rgb[0]);   /* away cyan hue */
    }

    /* Throughout the 6s chase (even between app frames) NO lamp drops to dark. */
    for (uint32_t t = 1400u; t <= 6800u; t += 200u) {
        sc_led_tick(t);
        int hot_count = 0;
        for (int i = 0; i < 6; ++i) {
            sc_led_get_rgb(i, rgb);
            assert(max_ch(rgb) >= 25); /* every lamp visibly glowing */
            if (max_ch(rgb) >= 55) ++hot_count;
        }
        assert(hot_count >= 2);
    }

    /* After the 6s window ends, returns to score bar (1 home goal lit amber). */
    sc_led_set_scores(1, 1);
    sc_led_tick(7100u);
    sc_led_get_rgb(0, rgb);
    assert(rgb[0] > rgb[2]); /* home amber on lamp 0 */
    sc_led_get_rgb(3, rgb);
    assert(rgb[2] > rgb[0]); /* away cyan on lamp 3 */
    for (int i = 1; i < 3; ++i) {
        sc_led_get_rgb(i, rgb);
        assert(max_ch(rgb) == 0);
    }

    /* Home goal chase is amber-hued and equally bright across all 6 lamps. */
    sc_led_goal(0, 10000u);
    sc_led_tick(10000u);
    for (int i = 0; i < 6; ++i) {
        sc_led_get_rgb(i, rgb);
        assert(rgb[0] > rgb[2]);
        assert(max_ch(rgb) >= 60);
    }
    sc_led_deinit();
}

int main(void)
{
    test_goal_strike_and_sustained_chase_all_six_lit();
    printf("score_led_clock_led: ok\n");
    return 0;
}
