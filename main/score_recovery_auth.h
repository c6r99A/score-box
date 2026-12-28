/* Score Box — Wi-Fi lifeline token check for remote entry into Vibe Mode.
 * Pure C11, host-testable (no ESP-IDF headers).
 */
#ifndef SCORE_RECOVERY_AUTH_H
#define SCORE_RECOVERY_AUTH_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fixed local recovery-switch TCP port (never port 80 or ESP-HTTPD control ports). */
#define SC_VIBE_HTTP_PORT 19789

/* Number of hex characters in the token (excludes trailing NUL). */
#define SC_VIBE_TOKEN_CHARS 24

/* Derives a deterministic 24-hex-character token from the board's 6-byte Wi-Fi STA MAC.
 * out must point to at least SC_VIBE_TOKEN_CHARS + 1 bytes. */
void sc_recovery_token_for_mac(const uint8_t mac[6],
                               char out[SC_VIBE_TOKEN_CHARS + 1]);

/* Constant-time-style comparison of a presented hex token against the MAC's token.
 * Case-insensitive hex; rejects NULL, wrong length, and non-hex characters. */
bool sc_recovery_token_valid(const char *given, const uint8_t mac[6]);

#ifdef __cplusplus
}
#endif

#endif /* SCORE_RECOVERY_AUTH_H */
