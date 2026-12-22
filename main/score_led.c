#include "score_led.h"

#include "score_model.h"

#ifndef SC_LED_HOST

#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

#define LED_GPIO     15          /* WS2812 data line, left module slot */
#define LED_COUNT    6u
#define LED_RES_HZ   (10 * 1000 * 1000)   /* 1 tick = 0.1 us */
#define LED_GAP_US   60u

static const char *TAG = "score_led";
static rmt_channel_handle_t s_chan;
static rmt_encoder_handle_t s_copy;
static rmt_symbol_word_t s_sym[LED_COUNT * 24u + 1u];
static uint8_t s_rgb[LED_COUNT][3];

/* Home is amber, away is cyan: two hues a colour-blind eye still separates, and
 * both are cheap to drive at low duty. */
static const uint8_t HOME_RGB[3] = { 190, 92, 18 };
static const uint8_t AWAY_RGB[3] = { 24, 128, 190 };
static const uint8_t HOME_HOT[3] = { 255, 150, 40 };
static const uint8_t AWAY_HOT[3] = { 60, 200, 255 };

static int s_home, s_away;
static int s_goal_side = -1;
static int s_ev_kind = SC_EV_NONE;
static uint32_t s_goal_start;
static uint32_t s_last_paint;
static bool s_dirty = true;

/* How long each event owns the strip. A red card is a statement, a missed
 * penalty is a shrug: they must not read as the same 1.5 s celebration. */
static uint32_t event_ms(int kind)
{
    switch (kind) {
    case SC_EV_RED:  return 900u;
    case SC_EV_MISS: return 500u;
    default:         return 1500u;
    }
}

static void encode(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < LED_COUNT; ++i) {
        const unsigned g = s_rgb[i][1], r = s_rgb[i][0], b = s_rgb[i][2];
        const uint32_t v = (g << 16) | (r << 8) | b;
        for (int bit = 23; bit >= 0; --bit) {
            const bool one = ((v >> bit) & 1u) != 0;
            s_sym[n].level0 = 1;
            s_sym[n].duration0 = one ? 9 : 3;
            s_sym[n].level1 = 0;
            s_sym[n].duration1 = one ? 3 : 9;
            ++n;
        }
    }
    s_sym[n].level0 = 0;
    s_sym[n].duration0 = LED_GAP_US * (LED_RES_HZ / 1000000u);
    s_sym[n].level1 = 0;
    s_sym[n].duration1 = 0;
}

static void paint(void)
{
    if (!s_chan) return;
    encode();
    const rmt_transmit_config_t cfg = { .loop_count = 0 };
    if (rmt_transmit(s_chan, s_copy, s_sym, sizeof(s_sym), &cfg) != ESP_OK) return;
    (void)rmt_tx_wait_all_done(s_chan, 40);
}

bool sc_led_init(void)
{
    if (s_chan) return true;
    const rmt_tx_channel_config_t ch = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .gpio_num = LED_GPIO,
        .mem_block_symbols = 64,
        .resolution_hz = LED_RES_HZ,
        .trans_queue_depth = 4,
    };
    if (rmt_new_tx_channel(&ch, &s_chan) != ESP_OK) {
        ESP_LOGW(TAG, "no RMT channel for the strip; running dark");
        s_chan = NULL;
        return false;
    }
    const rmt_copy_encoder_config_t ce = {};
    if (rmt_new_copy_encoder(&ce, &s_copy) != ESP_OK) {
        rmt_del_channel(s_chan);
        s_chan = NULL;
        return false;
    }
    if (rmt_enable(s_chan) != ESP_OK) {
        rmt_del_encoder(s_copy);
        rmt_del_channel(s_chan);
        s_chan = NULL;
        return false;
    }
    memset(s_rgb, 0, sizeof(s_rgb));
    paint();
    return true;
}

void sc_led_deinit(void)
{
    if (s_chan) {
        rmt_disable(s_chan);
        rmt_del_encoder(s_copy);
        rmt_del_channel(s_chan);
        s_chan = NULL;
    }
}

void sc_led_set_scores(int home, int away)
{
    if (home < 0) home = 0;
    if (away < 0) away = 0;
    if (home > 3) home = 3;
    if (away > 3) away = 3;
    if (home == s_home && away == s_away) return;
    s_home = home;
    s_away = away;
    s_dirty = true;
}

void sc_led_event(int side, int kind, uint32_t now_ms)
{
    s_goal_side = (side == 0) ? 0 : 1;
    s_ev_kind = (kind == SC_EV_NONE) ? SC_EV_GOAL : kind;
    s_goal_start = now_ms;
    s_dirty = true;
}

void sc_led_goal(int side, uint32_t now_ms)
{
    sc_led_event(side, SC_EV_GOAL, now_ms);
}

void sc_led_tick(uint32_t now_ms)
{
    if (!s_chan) return;

    const bool chasing = (s_goal_side >= 0) &&
                         (now_ms - s_goal_start < event_ms(s_ev_kind));
    if (!chasing && s_goal_side >= 0) {
        s_goal_side = -1;      /* event finished: fall back to the score bar */
        s_ev_kind = SC_EV_NONE;
        s_dirty = true;
    }

    /* 25 Hz is plenty for six lamps and keeps the RMT queue quiet. */
    if (!chasing && !s_dirty && (now_ms - s_last_paint < 40u)) return;
    s_last_paint = now_ms;
    s_dirty = false;

    memset(s_rgb, 0, sizeof(s_rgb));
    if (chasing && s_ev_kind == SC_EV_RED) {
        /* Two hard red flashes: a sending-off, not a celebration. */
        const uint32_t gt = now_ms - s_goal_start;
        const bool on = ((gt / 190u) % 2u) == 0u;
        for (unsigned i = 0; i < LED_COUNT; ++i) {
            s_rgb[i][0] = on ? 255 : 36;
            s_rgb[i][1] = on ? 22 : 5;
            s_rgb[i][2] = on ? 22 : 5;
        }
    } else if (chasing && s_ev_kind == SC_EV_MISS) {
        /* A single dim white flash that fades: nothing went in. */
        const uint32_t gt = now_ms - s_goal_start;
        const uint8_t v = (gt < 180u) ? 96 : (gt < 330u ? 40 : 14);
        for (unsigned i = 0; i < LED_COUNT; ++i) {
            s_rgb[i][0] = v;
            s_rgb[i][1] = v;
            s_rgb[i][2] = v;
        }
    } else if (chasing) {
        const uint8_t *dim = (s_goal_side == 0) ? HOME_RGB : AWAY_RGB;
        const uint8_t *hot = (s_goal_side == 0) ? HOME_HOT : AWAY_HOT;
        const uint32_t gt = now_ms - s_goal_start;
        if (gt < 200u) {
            /* The strike itself: every lamp at full drive for 200 ms, so the
             * goal is unmissable even from across the room. */
            for (unsigned i = 0; i < LED_COUNT; ++i) {
                s_rgb[i][0] = hot[0];
                s_rgb[i][1] = hot[1];
                s_rgb[i][2] = hot[2];
            }
            paint();
            return;
        }
        const unsigned head = ((gt - 200u) / 110u) % LED_COUNT;
        for (unsigned i = 0; i < LED_COUNT; ++i) {
            const bool on = (i == head) || ((i + LED_COUNT - 1) % LED_COUNT == head);
            const uint8_t *c = on ? hot : dim;
            s_rgb[i][0] = (uint8_t)(c[0] / (on ? 1 : 3));
            s_rgb[i][1] = (uint8_t)(c[1] / (on ? 1 : 3));
            s_rgb[i][2] = (uint8_t)(c[2] / (on ? 1 : 3));
        }
    } else {
        for (int i = 0; i < s_home && i < 3; ++i) {
            s_rgb[i][0] = HOME_RGB[0];
            s_rgb[i][1] = HOME_RGB[1];
            s_rgb[i][2] = HOME_RGB[2];
        }
        for (int i = 0; i < s_away && i < 3; ++i) {
            s_rgb[3 + i][0] = AWAY_RGB[0];
            s_rgb[3 + i][1] = AWAY_RGB[1];
            s_rgb[3 + i][2] = AWAY_RGB[2];
        }
    }
    paint();
}

#else /* SC_LED_HOST: the host test links no RMT driver, so the strip is inert. */

static int s_home, s_away;

bool sc_led_init(void) { return true; }
void sc_led_deinit(void) {}
void sc_led_set_scores(int home, int away) { s_home = home; s_away = away; }
void sc_led_event(int side, int kind, uint32_t now_ms) { (void)side; (void)kind; (void)now_ms; }
void sc_led_goal(int side, uint32_t now_ms) { (void)side; (void)now_ms; }
void sc_led_tick(uint32_t now_ms) { (void)now_ms; }
int sc_led_host_home(void) { return s_home; }
int sc_led_host_away(void) { return s_away; }

#endif /* SC_LED_HOST */
