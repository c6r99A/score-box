/* Score Box — product glue: lifecycle, ingest, snapshot publication, frame
 * scheduling and input. The app owns no policy: cadence comes from the model,
 * burn-in timing from the guard, and goals from the model's diff. */
#ifndef SCORE_APP_H
#define SCORE_APP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "score_model.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SC_APP_EVENT_GOAL (0x8000 + 1)

bool sc_app_start(void);
void sc_app_stop(void);
void sc_app_deinit(void);
void sc_app_frame(uint32_t now_ms);
bool sc_app_tap(int16_t x, int16_t y);
void sc_app_event(uint16_t type, const void *payload, size_t payload_size);
uint32_t sc_app_frame_interval_ms(void);

/* Ingest one league payload at an explicit time. Used by the poller (with the
 * runtime clock) and by tests (with a virtual clock). */
void sc_app_ingest_at(uint8_t league_idx, const char *json, size_t len, uint32_t now_ms);
/* Non-owning view of the published snapshot for tests/debug. */
const sc_board_t *sc_app_board(void);
uint8_t sc_app_guard_mode(void);
bool sc_app_goal_flash_active(void);
uint16_t sc_app_fb_pixel(int x, int y);

#ifndef ESP_PLATFORM
/* Host builds only: drive the app clock from a test. */
void sc_app_test_set_now(uint32_t now_ms);
#endif

#ifdef __cplusplus
}
#endif
#endif /* SCORE_APP_H */
