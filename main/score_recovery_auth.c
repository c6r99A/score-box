#include "score_recovery_auth.h"

#include <stddef.h>

#define DOMAIN_STR "scorebox-vibe-switch-v1"

static uint64_t fnv1a_64(const uint8_t *data, size_t len, uint64_t seed)
{
    uint64_t h = seed ^ 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= (uint64_t)data[i];
        h *= 1099511628211ULL;
    }
    /* SplitMix64 avalanche finalizer so adjacent MACs produce unrelated tokens. */
    h ^= h >> 30;
    h *= 0xbf58476d1ce4e5b9ULL;
    h ^= h >> 27;
    h *= 0x94d049bb133111ebULL;
    h ^= h >> 31;
    return h;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void sc_recovery_token_for_mac(const uint8_t mac[6],
                               char out[SC_VIBE_TOKEN_CHARS + 1])
{
    static const char hexd[] = "0123456789abcdef";
    if (out == NULL) return;
    if (mac == NULL) {
        for (int i = 0; i < SC_VIBE_TOKEN_CHARS; ++i) out[i] = '0';
        out[SC_VIBE_TOKEN_CHARS] = '\0';
        return;
    }

    const uint8_t *domain = (const uint8_t *)DOMAIN_STR;
    const size_t domain_len = sizeof(DOMAIN_STR) - 1;
    static const uint64_t seeds[3] = {
        0x243f6a8885a308d3ULL, 0x13198a2e03707344ULL, 0xa4093822299f31d0ULL,
    };

    int pos = 0;
    for (int round = 0; round < 3; ++round) {
        uint8_t buf[40];
        size_t n = 0;
        for (size_t i = 0; i < domain_len; ++i) buf[n++] = domain[i];
        for (int i = 0; i < 6; ++i) buf[n++] = mac[i];
        buf[n++] = (uint8_t)round;
        const uint64_t h = fnv1a_64(buf, n, seeds[round]);
        /* Take 4 bytes (8 hex chars) per round -> 24 hex chars total. */
        for (int b = 0; b < 4; ++b) {
            const unsigned char v = (unsigned char)((h >> (b * 8)) & 0xffULL);
            out[pos++] = hexd[v >> 4];
            out[pos++] = hexd[v & 0x0f];
        }
    }
    out[SC_VIBE_TOKEN_CHARS] = '\0';
}

bool sc_recovery_token_valid(const char *given, const uint8_t mac[6])
{
    if (given == NULL || mac == NULL) return false;
    char expected[SC_VIBE_TOKEN_CHARS + 1];
    sc_recovery_token_for_mac(mac, expected);

    unsigned int diff = 0;
    for (int i = 0; i < SC_VIBE_TOKEN_CHARS; ++i) {
        const int gv = hex_nibble(given[i]);
        const int ev = hex_nibble(expected[i]);
        if (gv < 0 || ev < 0 || given[i] == '\0') {
            diff |= 0xffu;
            continue;
        }
        diff |= (unsigned int)(gv ^ ev);
    }
    /* Reject embedded NUL or any trailing extra characters. */
    if (given[SC_VIBE_TOKEN_CHARS] != '\0') diff |= 0x100u;
    return diff == 0;
}
