// SPDX-License-Identifier: OFL-1.1
#include "score_font.h"

#ifndef ESP_PLATFORM
#include <stdio.h>
#include <stdlib.h>
#endif

static mosaico_cfont_face_t s_faces[SC_FONT_COUNT];
static mosaico_cfont_t s_cfont;
static bool s_inited = false;

void sc_font_init(void)
{
    if (s_inited) return;
    static const uint8_t k_target_px[SC_FONT_COUNT] = {18u, 24u, 30u, 24u, 48u, 80u};
    for (int i = 0; i < SC_FONT_COUNT; ++i) {
        const mb_font_face_t *mb = &g_mb_fonts[i];
        const bool is_disp = (i == MB_FONT_DISP_48 || i == MB_FONT_DISP_80);
        s_faces[i] = (mosaico_cfont_face_t){
            .line_height = mb->line_height,
            .ascent = mb->ascent,
            .glyph_count = mb->glyph_count,
            .glyphs = mb->glyphs,
            .bitmap = mb->bitmap,
            .target_px = k_target_px[i],
            .fallback_face = is_disp ? (uint8_t)MB_FONT_LG : MOSAICO_CFONT_NO_FALLBACK,
            .prefer_otf_cjk = !is_disp,
        };
    }
    mosaico_cfont_init(&s_cfont, s_faces, SC_FONT_COUNT, SC_FONT_BODY);
    /* Host: no dynamic/system font fallback; baked faces are self-contained. */
    mosaico_cfont_set_auto_system_font(&s_cfont, false);
#ifndef ESP_PLATFORM
    /* Host previews have no font partition. Mirror the device exactly by
     * attaching the very same GFB1 blob the device mmaps (font.bin), which
     * carries ~6.6k CJK glyphs. SCORE_GFB overrides the default path. */
    const char *gfb_path = getenv("SCORE_GFB");
    if (!gfb_path || !*gfb_path) gfb_path = "C:\\sb-build\\system-update\\font.bin";
    FILE *gf = fopen(gfb_path, "rb");
    if (gf) {
        if (fseek(gf, 0, SEEK_END) == 0) {
            const long n = ftell(gf);
            if (n > 0 && fseek(gf, 0, SEEK_SET) == 0) {
                void *buf = malloc((size_t)n);
                if (buf && fread(buf, 1, (size_t)n, gf) == (size_t)n) {
                    const bool ok = mosaico_cfont_attach_gfb_bundle(&s_cfont, buf, (size_t)n);
                    fprintf(stderr, "[sc_font] gfb=%s bytes=%ld attach=%d\n",
                            gfb_path, n, ok ? 1 : 0);
                }
            }
        }
        fclose(gf);
    } else {
        fprintf(stderr, "[sc_font] gfb not found: %s\n", gfb_path);
    }

    /* Optional OTF path kept as a second try; the buffer must outlive the cache. */
    const char *otf_path = getenv("SCORE_CJK_OTF");
    if (otf_path && *otf_path) {
        FILE *fp = fopen(otf_path, "rb");
        if (fp) {
            if (fseek(fp, 0, SEEK_END) == 0) {
                const long n = ftell(fp);
                if (n > 0 && fseek(fp, 0, SEEK_SET) == 0) {
                    void *buf = malloc((size_t)n);
                    if (buf && fread(buf, 1, (size_t)n, fp) == (size_t)n) {
                        const bool ok = mosaico_cfont_attach_ttf(&s_cfont, buf, (size_t)n);
                        fprintf(stderr, "[sc_font] otf=%s bytes=%ld attach=%d\n",
                                otf_path, n, ok ? 1 : 0);
                    }
                }
            }
            fclose(fp);
        }
    }
#endif
    s_inited = true;
}

void sc_font_deinit(void)
{
    if (s_inited) {
        mosaico_cfont_deinit(&s_cfont);
        s_inited = false;
    }
}

int sc_font_measure(sc_font_id_t id, const char *utf8)
{
    if (!s_inited) sc_font_init();
    return mosaico_cfont_measure(&s_cfont, (int)id, utf8);
}

int sc_font_line_height(sc_font_id_t id)
{
    if (!s_inited) sc_font_init();
    return mosaico_cfont_line_height(&s_cfont, (int)id);
}

void sc_font_draw(mosaico_canvas_t *c, sc_font_id_t id, int x, int y,
                  const char *utf8, uint16_t color, uint8_t alpha)
{
    if (!s_inited) sc_font_init();
    mosaico_cfont_draw(&s_cfont, c, (int)id, x, y, utf8, color, alpha);
}

void sc_font_draw_aligned(mosaico_canvas_t *c, sc_font_id_t id, int x, int y,
                          int max_w, mosaico_align_t align,
                          const char *utf8, uint16_t color, uint8_t alpha)
{
    if (!s_inited) sc_font_init();
    mosaico_cfont_draw_aligned(&s_cfont, c, (int)id, x, y, max_w, align,
                               utf8, color, alpha);
}
