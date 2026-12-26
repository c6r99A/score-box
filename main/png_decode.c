#include "png_decode.h"

#include <stdlib.h>
#include <string.h>

/* 框架自带的 zlib：固件走 S31 ROM 里的 miniz，host 走标准 zlib，同一句调用
 * 两边都能编，所以这段解码在模拟器里验过的就是板上跑的那份。 */
#include "mosaico_zlib.h"

/* A 1024x1024 RGBA image inflates to 4 MB; anything past that is either not a
 * badge or not worth the PSRAM it would eat while a match is on screen. */
#define PNG_MAX_DIM 1024u
#define PNG_MAX_RAW (2u * 1024u * 1024u)

static uint32_t rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int paeth_predict(int a, int b, int c)
{
    const int p = a + b - c;
    const int pa = p > a ? p - a : a - p;
    const int pb = p > b ? p - b : b - p;
    const int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

bool sc_png_decode_badge(const uint8_t *png, size_t len, uint16_t *out)
{
    static const uint8_t k_sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};

    if (!png || !out || len < 8u + 25u) return false;
    if (memcmp(png, k_sig, 8) != 0) return false;

    uint32_t w = 0, h = 0;
    uint8_t depth = 0, ctype = 0, interlace = 0;
    const uint8_t *plte = NULL;
    uint32_t plte_entries = 0;
    const uint8_t *trns = NULL;
    uint32_t trns_len = 0;
    bool seen_ihdr = false;

    /* IDAT can be split across any number of chunks and the zlib stream runs
     * straight through the splits, so the parts have to be joined before they
     * are inflated. */
    uint8_t *idat = NULL;
    size_t idat_len = 0, idat_cap = 0;

    size_t off = 8;
    while (off + 8u <= len) {
        const uint32_t csz = rd_be32(png + off);
        const char *type = (const char *)(png + off + 4);
        const uint8_t *data = png + off + 8;
        if (csz > len - off - 8u || len - off - 8u - csz < 4u) break; /* truncated */
        const size_t next = off + 12u + (size_t)csz;

        if (memcmp(type, "IHDR", 4) == 0 && csz >= 13u) {
            w = rd_be32(data);
            h = rd_be32(data + 4);
            depth = data[8];
            ctype = data[9];
            interlace = data[12];
            seen_ihdr = true;
        } else if (memcmp(type, "PLTE", 4) == 0) {
            plte = data;
            plte_entries = csz / 3u;
        } else if (memcmp(type, "tRNS", 4) == 0) {
            trns = data;
            trns_len = csz;
        } else if (memcmp(type, "IDAT", 4) == 0) {
            if (idat_len + csz > idat_cap) {
                size_t cap = idat_cap ? idat_cap : 32768u;
                while (cap < idat_len + csz) cap *= 2u;
                if (cap > PNG_MAX_RAW) { mosaico_psram_free(idat); return false; }
                uint8_t *nb = (uint8_t *)mosaico_psram_malloc(cap);
                if (!nb) { mosaico_psram_free(idat); return false; }
                if (idat && idat_len) memcpy(nb, idat, idat_len);
                mosaico_psram_free(idat);
                idat = nb;
                idat_cap = cap;
            }
            memcpy(idat + idat_len, data, csz);
            idat_len += csz;
        } else if (memcmp(type, "IEND", 4) == 0) {
            break;
        }
        off = next;
    }

    if (!seen_ihdr || !idat || idat_len == 0) { mosaico_psram_free(idat); return false; }
    if (w == 0 || h == 0 || w > PNG_MAX_DIM || h > PNG_MAX_DIM) { mosaico_psram_free(idat); return false; }
    if (depth != 8 || interlace != 0) { mosaico_psram_free(idat); return false; }

    int bpp;
    switch (ctype) {
    case 0: bpp = 1; break; /* grey */
    case 2: bpp = 3; break; /* rgb */
    case 3: bpp = 1; break; /* palette */
    case 4: bpp = 2; break; /* grey + alpha */
    case 6: bpp = 4; break; /* rgba */
    default: mosaico_psram_free(idat); return false;
    }
    if (ctype == 3 && (!plte || plte_entries == 0)) { mosaico_psram_free(idat); return false; }

    const size_t rowbytes = (size_t)w * (size_t)bpp;
    const size_t raws = (rowbytes + 1u) * (size_t)h;
    if (raws > PNG_MAX_RAW) { mosaico_psram_free(idat); return false; }

    uint8_t *raw = (uint8_t *)mosaico_psram_malloc(raws);
    if (!raw) { mosaico_psram_free(idat); return false; }

    const bool inflated = mosaico_zlib_inflate(idat, idat_len, raw, raws, 0);
    mosaico_psram_free(idat);
    if (!inflated) { mosaico_psram_free(raw); return false; }

    /* ---- undo the per-row filters ---- */
    uint8_t *prev = NULL;
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t *row = raw + (size_t)y * (rowbytes + 1u);
        const uint8_t filter = row[0];
        uint8_t *cur = row + 1;
        switch (filter) {
        case 0:
            break;
        case 1:
            for (size_t i = (size_t)bpp; i < rowbytes; ++i) cur[i] = (uint8_t)(cur[i] + cur[i - bpp]);
            break;
        case 2:
            if (prev) for (size_t i = 0; i < rowbytes; ++i) cur[i] = (uint8_t)(cur[i] + prev[i]);
            break;
        case 3:
            for (size_t i = 0; i < rowbytes; ++i) {
                const int a = (i >= (size_t)bpp) ? cur[i - bpp] : 0;
                const int b = prev ? prev[i] : 0;
                cur[i] = (uint8_t)(cur[i] + ((a + b) >> 1));
            }
            break;
        case 4:
            for (size_t i = 0; i < rowbytes; ++i) {
                const int a = (i >= (size_t)bpp) ? cur[i - bpp] : 0;
                const int b = prev ? prev[i] : 0;
                const int c = (prev && i >= (size_t)bpp) ? prev[i - bpp] : 0;
                cur[i] = (uint8_t)(cur[i] + paeth_predict(a, b, c));
            }
            break;
        default:
            mosaico_psram_free(raw);
            return false;
        }
        prev = cur;
    }

    /* ---- box filter down to the badge, alpha flattened over black ---- */
    const uint32_t N = SC_PNG_BADGE_PX;
    for (uint32_t dy = 0; dy < N; ++dy) {
        const uint32_t sy0 = (uint32_t)((uint64_t)dy * h / N);
        uint32_t sy1 = (uint32_t)((uint64_t)(dy + 1) * h / N);
        if (sy1 <= sy0) sy1 = sy0 + 1u;
        for (uint32_t dx = 0; dx < N; ++dx) {
            const uint32_t sx0 = (uint32_t)((uint64_t)dx * w / N);
            uint32_t sx1 = (uint32_t)((uint64_t)(dx + 1) * w / N);
            if (sx1 <= sx0) sx1 = sx0 + 1u;

            uint32_t sr = 0, sg = 0, sb = 0, sa = 0, n = 0;
            for (uint32_t sy = sy0; sy < sy1 && sy < h; ++sy) {
                const uint8_t *row = raw + (size_t)sy * (rowbytes + 1u) + 1u;
                for (uint32_t sx = sx0; sx < sx1 && sx < w; ++sx) {
                    const uint8_t *px = row + (size_t)sx * (size_t)bpp;
                    uint32_t r, g, b, a = 255u;
                    switch (ctype) {
                    case 0:
                        r = g = b = px[0];
                        if (trns && trns_len >= 2u && px[0] == trns[1]) a = 0u;
                        break;
                    case 2:
                        r = px[0]; g = px[1]; b = px[2];
                        if (trns && trns_len >= 6u &&
                            px[0] == trns[1] && px[1] == trns[3] && px[2] == trns[5]) a = 0u;
                        break;
                    case 3: {
                        const uint32_t i = px[0];
                        if (i >= plte_entries) { r = g = b = 0; a = 0u; break; }
                        r = plte[i * 3u];
                        g = plte[i * 3u + 1u];
                        b = plte[i * 3u + 2u];
                        if (trns && i < trns_len) a = trns[i];
                        break;
                    }
                    case 4:
                        r = g = b = px[0]; a = px[1];
                        break;
                    default: /* 6 */
                        r = px[0]; g = px[1]; b = px[2]; a = px[3];
                        break;
                    }
                    if (a == 0u) continue;
                    sr += r * a;
                    sg += g * a;
                    sb += b * a;
                    sa += a;
                    ++n;
                }
            }

            uint32_t r = 0, g = 0, b = 0;
            if (sa > 0 && n > 0) {
                r = sr / sa;
                g = sg / sa;
                b = sb / sa;
                /* average coverage of the box, so a transparent halo thins out
                 * instead of punching a hard ring into the black page */
                const uint32_t cover = sa / n;
                r = r * cover / 255u;
                g = g * cover / 255u;
                b = b * cover / 255u;
            }
            out[(size_t)dy * N + dx] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        }
    }

    mosaico_psram_free(raw);
    return true;
}
