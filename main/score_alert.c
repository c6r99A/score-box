/* Score Box — event feedback.
 *
 * Every event that changes something on the board gets its own cue, because a
 * red card that sounds like a goal is worse than no sound at all:
 *
 *   goal / penalty scored / own goal : rising four-note arpeggio, hard haptic
 *   red card                         : two low thuds, double haptic
 *   penalty missed or saved          : falling three-note sigh, light tick
 *
 * Haptics go through the runtime gate (settings can mute them); the chime goes
 * through the board's UI-cue PCM path so it also plays while the microphone
 * turn is armed, and is subtracted from the capture by the AEC reference. */
#include "score_alert.h"

#include "score_model.h"
#include "mosaico_runtime.h"

#define SC_ALERT_RATE 16000u
#define SC_ALERT_GOAL_SAMPLES 9600u /* 600 ms: four notes plus the wobble */
#define SC_ALERT_RED_SAMPLES  5600u /* 350 ms: two thuds with a gap */
#define SC_ALERT_MISS_SAMPLES 8000u /* 500 ms: three falling notes */

static int s_count;

#ifndef ESP_PLATFORM

bool sc_alert_init(void) { return true; }
void sc_alert_deinit(void) {}
void sc_alert_event(int kind) { (void)kind; ++s_count; }
void sc_alert_goal(void) { sc_alert_event(SC_EV_GOAL); }
int sc_alert_count(void) { return s_count; }

#else

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "mosaico_board.h"
#include "mosaico_board_product.h"
#include "mosaico_ui_cue.h"

#include <math.h>
#include <string.h>

static const char *TAG = "score_alert";

static SemaphoreHandle_t s_sem;
static TaskHandle_t s_task;

/* All three cue buffers live in PSRAM: 40 KiB of static internal RAM would push
 * the product past its 272 KiB static budget for sounds that play a handful of
 * times a match. */
static int16_t *s_pcm_goal;
static int16_t *s_pcm_red;
static int16_t *s_pcm_miss;

#define SC_ALERT_CUES 3
enum { CUE_GOAL = 0, CUE_RED = 1, CUE_MISS = 2 };

static int16_t *s_pcm[SC_ALERT_CUES];
static uint32_t s_len[SC_ALERT_CUES];
static volatile int s_pending; /* CUE_*, written before the semaphore give */

/* One square-wave sample with a 256-step amplitude ladder: the grit a real
 * console had. No filter, no reverb, no two-tone doorbell. */
static int16_t square8(float phase, float amp)
{
    const float sq = (phase - floorf(phase)) < 0.5f ? 1.0f : -1.0f;
    const float ph2 = phase * 2.0f;
    const float oct = (ph2 - floorf(ph2)) < 0.5f ? 1.0f : -1.0f;
    float v = amp * (sq + 0.22f * oct) * 0.62f;
    if (v > 32767.0f) v = 32767.0f;
    if (v < -32768.0f) v = -32768.0f;
    return (int16_t)((int32_t)v & ~0xFF);
}

/* Rising arpeggio with a wobble on the last note: "GOAL". */
static void build_goal(void)
{
    static const float note[4] = { 392.00f, 523.25f, 659.25f, 783.99f };
    static const float len[4]  = { 0.10f, 0.10f, 0.10f, 0.30f };
    const float amp = 0.30f * 32767.0f;

    uint32_t i = 0;
    float t0 = 0.0f;
    for (int n = 0; n < 4 && i < SC_ALERT_GOAL_SAMPLES; ++n) {
        const uint32_t count = (uint32_t)(len[n] * (float)SC_ALERT_RATE);
        for (uint32_t k = 0; k < count && i < SC_ALERT_GOAL_SAMPLES; ++k, ++i) {
            const float tl = (float)k / (float)SC_ALERT_RATE;
            float tt = t0 + tl;
            if (n == 3) tt += 0.0035f * sinf(6.2831853f * 17.0f * tl);
            const float env = (tl < 0.004f) ? tl / 0.004f : expf(-tl * 2.0f);
            s_pcm_goal[i] = square8(tt * note[n], amp * env);
        }
        t0 += len[n];
    }
    for (; i < SC_ALERT_GOAL_SAMPLES; ++i) s_pcm_goal[i] = 0;
}

/* Two low thuds, 220 Hz, with air between them: a sending-off, not a score. */
static void build_red(void)
{
    const float amp = 0.34f * 32767.0f;
    const uint32_t thud = (uint32_t)(0.08f * (float)SC_ALERT_RATE);
    const uint32_t gap  = (uint32_t)(0.09f * (float)SC_ALERT_RATE);
    uint32_t i = 0;
    for (int n = 0; n < 2; ++n) {
        for (uint32_t k = 0; k < thud && i < SC_ALERT_RED_SAMPLES; ++k, ++i) {
            const float tl = (float)k / (float)SC_ALERT_RATE;
            /* A fast decay plus a 55 Hz flutter reads as a heavy hit rather
             * than a note. */
            const float env = (tl < 0.003f) ? tl / 0.003f : expf(-tl * 26.0f);
            const float ph = tl * 220.0f + 0.002f * sinf(6.2831853f * 55.0f * tl);
            s_pcm_red[i] = square8(ph, amp * env);
        }
        for (uint32_t k = 0; k < gap && i < SC_ALERT_RED_SAMPLES; ++k, ++i) {
            s_pcm_red[i] = 0;
        }
    }
    for (; i < SC_ALERT_RED_SAMPLES; ++i) s_pcm_red[i] = 0;
}

/* Falling thirds G4-E4-C4 with a long tail: the sound of a penalty that did
 * not go in. */
static void build_miss(void)
{
    static const float note[3] = { 392.00f, 329.63f, 261.63f };
    static const float len[3]  = { 0.10f, 0.10f, 0.28f };
    const float amp = 0.26f * 32767.0f;

    uint32_t i = 0;
    float t0 = 0.0f;
    for (int n = 0; n < 3 && i < SC_ALERT_MISS_SAMPLES; ++n) {
        const uint32_t count = (uint32_t)(len[n] * (float)SC_ALERT_RATE);
        for (uint32_t k = 0; k < count && i < SC_ALERT_MISS_SAMPLES; ++k, ++i) {
            const float tl = (float)k / (float)SC_ALERT_RATE;
            /* The last note keeps decaying instead of stopping: a sigh. */
            const float env = (tl < 0.004f) ? tl / 0.004f
                                            : expf(-tl * (n == 2 ? 0.9f : 3.0f));
            s_pcm_miss[i] = square8((t0 + tl) * note[n], amp * env);
        }
        t0 += len[n];
    }
    for (; i < SC_ALERT_MISS_SAMPLES; ++i) s_pcm_miss[i] = 0;
}

static void alert_task(void *arg)
{
    (void)arg;
    while (true) {
        if (xSemaphoreTake(s_sem, portMAX_DELAY) != pdTRUE) continue;
        const int cue = s_pending;
        if (cue < 0 || cue >= SC_ALERT_CUES) continue;
        /* Three channels pulled on the same beat: the panel takes over, the
         * strip runs its pattern, the motor has already fired, the board's lamp
         * blinks, and the chime plays. Any one alone is easy to miss. */
        (void)mosaico_board_product_indicator_set(
                (cue == CUE_MISS) ? MOSAICO_BOARD_PRODUCT_INDICATOR_ON
                                  : MOSAICO_BOARD_PRODUCT_INDICATOR_BLINK_FAST);
        const esp_err_t err = mosaico_board_play_ui_cue_pcm(s_pcm[cue], s_len[cue]);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "event chime failed (%s); using the system cue",
                     esp_err_to_name(err));
            mosaico_rt_ui_cue(MOSAICO_UI_CUE_CONFIRM);
        }
        vTaskDelay(pdMS_TO_TICKS(cue == CUE_RED ? 1200 : 1800));
        (void)mosaico_board_product_indicator_set(
                MOSAICO_BOARD_PRODUCT_INDICATOR_OFF);
    }
}

static int16_t *alloc_pcm(uint32_t samples)
{
    int16_t *p = (int16_t *)heap_caps_malloc(samples * sizeof(int16_t),
                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        p = (int16_t *)heap_caps_malloc(samples * sizeof(int16_t),
                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return p;
}

bool sc_alert_init(void)
{
    if (s_task) return true;
    if (!s_pcm_goal) s_pcm_goal = alloc_pcm(SC_ALERT_GOAL_SAMPLES);
    if (!s_pcm_red)  s_pcm_red  = alloc_pcm(SC_ALERT_RED_SAMPLES);
    if (!s_pcm_miss) s_pcm_miss = alloc_pcm(SC_ALERT_MISS_SAMPLES);
    if (!s_pcm_goal || !s_pcm_red || !s_pcm_miss) return false;

    s_pcm[CUE_GOAL] = s_pcm_goal;
    s_pcm[CUE_RED]  = s_pcm_red;
    s_pcm[CUE_MISS] = s_pcm_miss;
    s_len[CUE_GOAL] = SC_ALERT_GOAL_SAMPLES;
    s_len[CUE_RED]  = SC_ALERT_RED_SAMPLES;
    s_len[CUE_MISS] = SC_ALERT_MISS_SAMPLES;

    build_goal();
    build_red();
    build_miss();
    if (!s_sem) s_sem = xSemaphoreCreateBinary();
    if (!s_sem) return false;
    if (xTaskCreate(alert_task, "score_alert", 4096, NULL, 3, &s_task) != pdPASS) {
        s_task = NULL;
        return false;
    }
    return true;
}

void sc_alert_deinit(void)
{
    if (s_task) {
        vTaskDelete(s_task);
        s_task = NULL;
    }
    if (s_pcm_goal) { heap_caps_free(s_pcm_goal); s_pcm_goal = NULL; }
    if (s_pcm_red)  { heap_caps_free(s_pcm_red);  s_pcm_red  = NULL; }
    if (s_pcm_miss) { heap_caps_free(s_pcm_miss); s_pcm_miss = NULL; }
}

void sc_alert_event(int kind)
{
    ++s_count;
    int cue;
    switch (kind) {
    case SC_EV_RED:
        /* Sending-off: double thud, and the motor hits twice. */
        mosaico_rt_haptic(MOSAICO_HAPTIC_DOUBLE);
        cue = CUE_RED;
        break;
    case SC_EV_MISS:
        /* Nothing happened to the score: the lightest cue on the board. */
        mosaico_rt_haptic(MOSAICO_HAPTIC_CLICK);
        cue = CUE_MISS;
        break;
    case SC_EV_PENALTY:
    case SC_EV_OWN:
    case SC_EV_GOAL:
    default:
        mosaico_rt_haptic(MOSAICO_HAPTIC_ALERT);
        cue = CUE_GOAL;
        break;
    }
    s_pending = cue;
    if (s_sem) (void)xSemaphoreGive(s_sem);
}

void sc_alert_goal(void) { sc_alert_event(SC_EV_GOAL); }

int sc_alert_count(void) { return s_count; }

#endif /* ESP_PLATFORM */
