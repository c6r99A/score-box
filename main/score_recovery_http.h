/* Score Box — Wi-Fi HTTP lifeline so PC can switch Score Box -> Vibe Mode
 * over the LAN without touching physical buttons even if USB OTG fails. */
#ifndef SCORE_RECOVERY_HTTP_H
#define SCORE_RECOVERY_HTTP_H

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the tiny local HTTP server on SC_VIBE_HTTP_PORT (19789). Idempotent. */
void sc_recovery_http_start(void);

#ifdef __cplusplus
}
#endif

#endif /* SCORE_RECOVERY_HTTP_H */
