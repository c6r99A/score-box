/* Score Box — goal feedback.
 *
 * Haptics go through the runtime gate (settings can mute them); the chime goes
 * through the board's UI-cue PCM path so it also plays while the microphone
 * turn is armed, and is subtracted from the capture by the AEC reference. */
#include "score_alert.h"

#include "mosaico_runtime.h"

#define SC_ALERT_SAMPLE_RATE 16000u
#define SC_ALERT_SAMPLES 9600u /* 600 ms: four notes plus the wobble */

static int s_count;

#ifndef ESP_PLATFORM

bool sc_alert_init(void) { return true; }
void sc_alert_deinit(void) {}
void sc_alert_goal(void) { ++s_count; }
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
/* The chime lives in PSRAM: 12.8 KiB of static internal RAM would push the
 * product past its 272 KiB static budget for a sound that plays twice a match. */
static int16_t *s_pcm;

/* A rising four-note square arpeggio with a wobble on the last note -- the
 * entire 8-bit vocabulary. A square wave (plus a quiet octave) read through a
 * 256-step amplitude ladder gives the grit a real console had; no filter, no
 * reverb, no two-tone doorbell. */
static void build_chime(void)
{
    static const float note[4] = { 392.00f, 523.25f, 659.25f, 783.99f };
    static const float len[4]  = { 0.10f, 0.10f, 0.10f, 0.30f };
    const float amp = 0.30f * 32767.0f;

    uint32_t i = 0;
    float t0 = 0.0f;
    for (int n = 0; n < 4 && i < SC_ALERT_SAMPLES; ++n) {
        const uint32_t count = (uint32_t)(len[n] * (float)SC_ALERT_SAMPLE_RATE);
        for (uint32_t k = 0; k < count && i < SC_ALERT_SAMPLES; ++k, ++i) {
            const float tl = (float)k / (float)SC_ALERT_SAMPLE_RATE;
            float tt = t0 + tl;
            if (n == 3) tt += 0.0035f * sinf(6.2831853f * 17.0f * tl);
            const float ph = tt * note[n];
            const float ph2 = ph * 2.0f;
            const float sq = (ph - floorf(ph)) < 0.5f ? 1.0f : -1.0f;
            const float oct = (ph2 - floorf(ph2)) < 0.5f ? 1.0f : -1.0f;
            const float env = (tl < 0.004f) ? tl / 0.004f : expf(-tl * 2.0f);
            float v = amp * env * (sq + 0.22f * oct) * 0.62f;
            if (v > 32767.0f) v = 32767.0f;
            if (v < -32768.0f) v = -32768.0f;
            s_pcm[i] = (int16_t)((int32_t)v & ~0xFF);   /* 8-bit amplitude grit */
        }
        t0 += len[n];
    }
    for (; i < SC_ALERT_SAMPLES; ++i) s_pcm[i] = 0;
}

static void alert_task(void *arg)
{
    (void)arg;
    while (true) {
        if (xSemaphoreTake(s_sem, portMAX_DELAY) != pdTRUE) continue;
        /* Three channels, all pulled on the same beat: the panel takes over,
         * the strip chases, the motor fires, the board's lamp blinks, and the
         * chime plays. Any one of them alone is easy to miss. */
        (void)mosaico_board_product_indicator_set(
                MOSAICO_BOARD_PRODUCT_INDICATOR_BLINK_FAST);
        const esp_err_t err = mosaico_board_play_ui_cue_pcm(s_pcm, SC_ALERT_SAMPLES);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "goal chime failed (%s); using the system cue",
                     esp_err_to_name(err));
            mosaico_rt_ui_cue(MOSAICO_UI_CUE_CONFIRM);
        }
        vTaskDelay(pdMS_TO_TICKS(1800));
        (void)mosaico_board_product_indicator_set(
                MOSAICO_BOARD_PRODUCT_INDICATOR_OFF);
    }
}

bool sc_alert_init(void)
{
    if (s_task) return true;
    if (!s_pcm) {
        s_pcm = (int16_t *)heap_caps_malloc(SC_ALERT_SAMPLES * sizeof(int16_t),
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!s_pcm) {
        s_pcm = (int16_t *)heap_caps_malloc(SC_ALERT_SAMPLES * sizeof(int16_t),
                                           MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (!s_pcm) return false;
    build_chime();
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
    if (s_pcm) {
        heap_caps_free(s_pcm);
        s_pcm = NULL;
    }
}

void sc_alert_goal(void)
{
    ++s_count;
    mosaico_rt_haptic(MOSAICO_HAPTIC_ALERT);
    if (s_sem) (void)xSemaphoreGive(s_sem);
}

int sc_alert_count(void) { return s_count; }

#endif /* ESP_PLATFORM */
