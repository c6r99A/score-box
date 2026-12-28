#include "score_recovery_auth.h"

#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    const uint8_t mac_a[6] = {0x1c, 0x29, 0x04, 0xd1, 0x03, 0x80};
    const uint8_t mac_b[6] = {0x1c, 0x29, 0x04, 0xd1, 0x03, 0x81};
    char tok_a[SC_VIBE_TOKEN_CHARS + 1];
    char tok_a2[SC_VIBE_TOKEN_CHARS + 1];
    char tok_b[SC_VIBE_TOKEN_CHARS + 1];

    sc_recovery_token_for_mac(mac_a, tok_a);
    sc_recovery_token_for_mac(mac_a, tok_a2);
    sc_recovery_token_for_mac(mac_b, tok_b);

    assert(strlen(tok_a) == SC_VIBE_TOKEN_CHARS);
    assert(strcmp(tok_a, tok_a2) == 0);           /* deterministic */
    assert(strcmp(tok_a, tok_b) != 0);            /* MAC-specific */
    assert(SC_VIBE_HTTP_PORT == 19789);

    for (int i = 0; i < SC_VIBE_TOKEN_CHARS; ++i) {
        assert(isxdigit((unsigned char)tok_a[i]));
        assert((tok_a[i] >= '0' && tok_a[i] <= '9') ||
               (tok_a[i] >= 'a' && tok_a[i] <= 'f'));
    }

    /* Correct token accepted in lower and upper case. */
    assert(sc_recovery_token_valid(tok_a, mac_a));
    char upper[SC_VIBE_TOKEN_CHARS + 1];
    for (int i = 0; i <= SC_VIBE_TOKEN_CHARS; ++i) {
        upper[i] = (char)toupper((unsigned char)tok_a[i]);
    }
    assert(sc_recovery_token_valid(upper, mac_a));

    /* Wrong MAC, wrong token, truncation, extra chars, bad hex, NULL all rejected. */
    assert(!sc_recovery_token_valid(tok_b, mac_a));
    assert(!sc_recovery_token_valid(tok_a, mac_b));
    assert(!sc_recovery_token_valid("", mac_a));
    assert(!sc_recovery_token_valid(NULL, mac_a));
    char bad[SC_VIBE_TOKEN_CHARS + 2];
    memcpy(bad, tok_a, SC_VIBE_TOKEN_CHARS);
    bad[SC_VIBE_TOKEN_CHARS - 1] = '\0';         /* truncated at 23 */
    assert(!sc_recovery_token_valid(bad, mac_a));
    memcpy(bad, tok_a, SC_VIBE_TOKEN_CHARS + 1);
    bad[SC_VIBE_TOKEN_CHARS] = 'a';
    bad[SC_VIBE_TOKEN_CHARS + 1] = '\0';         /* 25 chars */
    assert(!sc_recovery_token_valid(bad, mac_a));
    memcpy(bad, tok_a, SC_VIBE_TOKEN_CHARS + 1);
    bad[3] = 'z';                                /* non-hex */
    assert(!sc_recovery_token_valid(bad, mac_a));

    printf("test_recovery_auth OK (token=%s)\n", tok_a);
    return 0;
}
