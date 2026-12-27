#include "score_led.h"

#include "score_model.h"

#ifndef SC_LED_HOST

#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

/* Official Interaction subboard WS2812 canonical left pin is GPIO15
 * (mp_subboards_esp.c: bsp_subboard_map_gpio(bsp_slot, GPIO_NUM_15)); the BSP
 * mirror table (bsp/onboard/subboard.c) maps it to GPIO38 on the right slot.
 * 1.1.8/1.1.9 drove ONLY GPIO15, so an interaction board plugged into the
 * right slot had power and chime working while all 6 lamps stayed dark.
 * Drive BOTH slot WS2812 data lines with identical GRB frames so the 6 lamps
 * light whichever slot the interaction board occupies. */
#define LED_GPIO_LEFT   15
#define LED_GPIO_RIGHT  38
#define LED_CHAN_MAX    2
#define LED_COUNT       6u
#define LED_RES_HZ      (10 * 1000 * 1000)   /* 1 tick = 0.1 us */
/* Keep peak channel duty bounded so 6 WS2812s do not sag the slot VCC_3V3 rail
 * (official interact driver caps at 64/255; 96/255 stays well below brownout). */
#define LED_BRIGHT_CAP  96u

static const char *TAG = "score_led";
static rmt_channel_handle_t s_chans[LED_CHAN_MAX];
static int s_chan_count;
static rmt_encoder_handle_t s_enc;
static uint8_t s_rgb[LED_COUNT][3];

static uint8_t scale_led_ch(uint8_t v)
{
    if (!v) return 0;
    unsigned s = ((unsigned)v * LED_BRIGHT_CAP) / 255u;
    return (uint8_t)(s ? s : 1u);
}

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

static void paint(void)
{
    if (s_chan_count == 0 || !s_enc) return;
    uint8_t grb[LED_COUNT * 3u];
    for (unsigned i = 0; i < LED_COUNT; ++i) {
        grb[i * 3u + 0u] = scale_led_ch(s_rgb[i][1]); /* G */
        grb[i * 3u + 1u] = scale_led_ch(s_rgb[i][0]); /* R */
        grb[i * 3u + 2u] = scale_led_ch(s_rgb[i][2]); /* B */
    }
    const rmt_transmit_config_t cfg = { .loop_count = 0 };
    for (int c = 0; c < s_chan_count; ++c) {
        if (rmt_transmit(s_chans[c], s_enc, grb, sizeof(grb), &cfg) == ESP_OK) {
            (void)rmt_tx_wait_all_done(s_chans[c], 50);
        }
        esp_rom_delay_us(60);   /* WS2812 reset latch */
    }
}

static bool open_ws_chan(int gpio_num)
{
    const rmt_tx_channel_config_t ch = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .gpio_num = gpio_num,
        .mem_block_symbols = 64,
        .resolution_hz = LED_RES_HZ,
        .trans_queue_depth = 2,
    };
    rmt_channel_handle_t h = NULL;
    if (rmt_new_tx_channel(&ch, &h) != ESP_OK) {
        ESP_LOGW(TAG, "no RMT TX channel for GPIO%d", gpio_num);
        return false;
    }
    if (rmt_enable(h) != ESP_OK) {
        rmt_del_channel(h);
        return false;
    }
    s_chans[s_chan_count++] = h;
    ESP_LOGI(TAG, "WS2812 output armed on GPIO%d", gpio_num);
    return true;
}

bool sc_led_init(void)
{
    if (s_chan_count > 0) return true;
    if (!s_enc) {
        const rmt_bytes_encoder_config_t be = {
            .bit0 = { .level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9 },
            .bit1 = { .level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3 },
            .flags = { .msb_first = 1 },
        };
        if (rmt_new_bytes_encoder(&be, &s_enc) != ESP_OK) {
            s_enc = NULL;
            return false;
        }
    }
    (void)open_ws_chan(LED_GPIO_LEFT);
    (void)open_ws_chan(LED_GPIO_RIGHT);
    if (s_chan_count == 0) {
        rmt_del_encoder(s_enc);
        s_enc = NULL;
        ESP_LOGW(TAG, "no RMT channel for the strip; running dark");
        return false;
    }
    memset(s_rgb, 0, sizeof(s_rgb));
    paint();
    return true;
}

void sc_led_deinit(void)
{
    for (int c = 0; c < s_chan_count; ++c) {
        (void)rmt_disable(s_chans[c]);
        (void)rmt_del_channel(s_chans[c]);
        s_chans[c] = NULL;
    }
    s_chan_count = 0;
    if (s_enc) {
        rmt_del_encoder(s_enc);
        s_enc = NULL;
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
    if (s_chan_count == 0) return;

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
