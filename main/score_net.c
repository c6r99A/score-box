/* Score Box — ESPN scoreboard poller.
 *
 * On the board this is a single FreeRTOS task with a 192 KB PSRAM scratch
 * buffer; it never touches the model directly. On the host it compiles to
 * stubs so the same app code links in the simulator tests. */
#include "score_net.h"
#include "score_model.h"
#include "crest_embedded.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static sc_net_ingest_fn s_ingest;

/* Longest ESPN team id we keep around ("132334" today, padded for growth). */
#define SC_CREST_ID_MAX 20

static const char *const k_urls[SC_LEAGUE_COUNT] = {
    "https://site.api.espn.com/apis/site/v2/sports/soccer/eng.1/scoreboard",
    "https://site.api.espn.com/apis/site/v2/sports/soccer/esp.1/scoreboard",
    "https://site.api.espn.com/apis/site/v2/sports/soccer/ger.1/scoreboard",
    "https://site.api.espn.com/apis/site/v2/sports/soccer/fra.1/scoreboard",
    "https://site.api.espn.com/apis/site/v2/sports/soccer/uefa.champions/scoreboard",
};

void sc_net_set_ingest(sc_net_ingest_fn fn) { s_ingest = fn; }

const char *sc_net_url(uint8_t league_idx)
{
    return league_idx < SC_LEAGUE_COUNT ? k_urls[league_idx] : "";
}

#ifndef ESP_PLATFORM

bool sc_net_start(void) { return true; }
void sc_net_stop(void) {}
bool sc_net_running(void) { return false; }
void sc_net_refresh_now(void) {}

void sc_net_inject(uint8_t league_idx, const char *json, size_t len)
{
    if (s_ingest && json && len) (void)s_ingest(league_idx, json, len);
}

/* Host: read the same .raw files off disk so previews match the panel exactly.
 * SCORE_CREST_DIR points at dist/crest; without it the ring placeholder shows. */
const uint16_t *sc_crest_get(const char *espn_id)
{
    static uint16_t *s_host_px[32];
    static char s_host_id[32][SC_CREST_ID_MAX];
    if (!espn_id || !espn_id[0]) return NULL;
    for (int i = 0; i < 32; ++i) {
        if (s_host_px[i] && strcmp(s_host_id[i], espn_id) == 0) return s_host_px[i];
    }
    const char *dir = getenv("SCORE_CREST_DIR");
    if (!dir) dir = "dist/crest";
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.raw", dir, espn_id);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    int slot = -1;
    for (int i = 0; i < 32; ++i) {
        if (!s_host_px[i]) { slot = i; break; }
    }
    if (slot < 0) {
        fclose(f);
        return NULL;
    }
    uint8_t tmp[SC_CREST_BYTES];
    const size_t got = fread(tmp, 1, SC_CREST_BYTES, f);
    fclose(f);
    if (got != SC_CREST_BYTES) return NULL;
    s_host_px[slot] = (uint16_t *)malloc(SC_CREST_BYTES);
    if (!s_host_px[slot]) return NULL;
    for (int i = 0; i < SC_CREST_PX * SC_CREST_PX; ++i) {
        s_host_px[slot][i] = (uint16_t)(tmp[i * 2] | ((uint16_t)tmp[i * 2 + 1] << 8));
    }
    strncpy(s_host_id[slot], espn_id, SC_CREST_ID_MAX - 1);
    s_host_id[slot][SC_CREST_ID_MAX - 1] = '\0';
    return s_host_px[slot];
}
void sc_crest_request(const char *espn_id) { (void)espn_id; }
void sc_crest_step(void) {}
int sc_crest_cached_count(void) { return 0; }
void sc_crest_reset(void) {}

#else /* ESP_PLATFORM */

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mosaico_board.h"

#define SC_NET_BUF_BYTES (192u * 1024u)
#define SC_NET_RETRY_MS  120000u
#define SC_NET_TAG "score.net"

static TaskHandle_t s_task;
static TaskHandle_t s_crest_task;
static volatile bool s_stop;

static void crest_task(void *arg);
static volatile bool s_refresh;
static char *s_buf;

static uint32_t tick_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * (uint32_t)portTICK_PERIOD_MS;
}

static bool link_online(void)
{
    mosaico_board_network_snapshot_t snap;
    return mosaico_board_network_snapshot(&snap) &&
           snap.state == MOSAICO_BOARD_NETWORK_ONLINE;
}

static int fetch_league(uint8_t idx, char *buf, size_t cap)
{
    esp_http_client_config_t cfg = {
        .url = k_urls[idx],
        .timeout_ms = 12000,
        .buffer_size = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .keep_alive_enable = true,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return -1;

    int result = -1;
    int total = 0;
    if (esp_http_client_open(cli, 0) != ESP_OK) goto done;
    (void)esp_http_client_fetch_headers(cli);
    if (esp_http_client_get_status_code(cli) != 200) goto done;

    while ((size_t)total + 1u < cap) {
        const int n = esp_http_client_read(cli, buf + total, (int)(cap - 1u - (size_t)total));
        if (n < 0) goto done;
        if (n == 0) break;
        total += n;
    }
    buf[total] = '\0';
    result = (total > 64) ? total : -1;

done:
    esp_http_client_close(cli);
    esp_http_client_cleanup(cli);
    return result;
}

static void net_task(void *arg)
{
    (void)arg;
    uint32_t due[SC_LEAGUE_COUNT];
    const uint32_t t0 = tick_ms();
    for (int i = 0; i < SC_LEAGUE_COUNT; ++i) due[i] = t0;

    while (!s_stop) {
        if (!s_buf) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        if (s_refresh) {
            s_refresh = false;
            const uint32_t now = tick_ms();
            for (int i = 0; i < SC_LEAGUE_COUNT; ++i) due[i] = now;
        }
        if (!link_online()) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        bool worked = false;
        for (int i = 0; i < SC_LEAGUE_COUNT && !s_stop; ++i) {
            const uint32_t now = tick_ms();
            if ((int32_t)(now - due[i]) < 0) continue;

            const int n = fetch_league((uint8_t)i, s_buf, SC_NET_BUF_BYTES);
            uint32_t interval = SC_NET_RETRY_MS;
            if (n > 0) {
                interval = s_ingest
                    ? s_ingest((uint8_t)i, s_buf, (size_t)n)
                    : SC_POLL_IDLE_MS;
                if (interval == 0) interval = SC_POLL_IDLE_MS;
            } else {
                ESP_LOGD(SC_NET_TAG, "league %d fetch failed (%d)", i, n);
            }
            due[i] = tick_ms() + interval;
            worked = true;
            vTaskDelay(pdMS_TO_TICKS(80)); /* be kind between hosts */
        }
        if (!worked) vTaskDelay(pdMS_TO_TICKS(200));
    }
    s_task = NULL;
    vTaskDelete(NULL);
}

bool sc_net_start(void)
{
    if (s_task) return true;
    s_stop = false;
    s_refresh = true;
    if (!s_buf) {
        s_buf = (char *)heap_caps_malloc(SC_NET_BUF_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!s_buf) {
        ESP_LOGW(SC_NET_TAG, "no PSRAM scratch buffer, poller disabled");
        return false;
    }
    /* 24 KB. Review found the 8 KB build dying with a Stack protection fault
     * inside this task while it parsed the ESPN JSON; TLS handshake alone
     * already eats most of 8. Keep a wide margin instead of guessing. */
    if (xTaskCreate(net_task, "score_net", 24576, NULL, 4, &s_task) != pdPASS) {
        s_task = NULL;
        return false;
    }
    if (!s_crest_task) {
        (void)xTaskCreate(crest_task, "score_crest", 12288, NULL, 2, &s_crest_task);
    }
    return true;
}

void sc_net_stop(void)
{
    if (!s_task && !s_crest_task) return;
    s_stop = true;
    /* The task deletes itself after the current request times out. */
    for (int i = 0; i < 50 && (s_task || s_crest_task); ++i) vTaskDelay(pdMS_TO_TICKS(100));
    s_task = NULL;
    s_crest_task = NULL;
}

bool sc_net_running(void) { return s_task != NULL; }

void sc_net_refresh_now(void) { s_refresh = true; }

void sc_net_inject(uint8_t league_idx, const char *json, size_t len)
{
    if (s_ingest && json && len) (void)s_ingest(league_idx, json, len);
}

/* ---- club crests --------------------------------------------------------
 * 一张徽 5,408 B。十六个槽（86 KB）放在 PSRAM，够覆盖 8 支主队加当天对手；
 * 不写 flash，所以固件体积不受影响，重启只是重拉。 */
#define SC_CREST_BASE   "https://score-box-data.pages.dev/crest/"
#define SC_CREST_SLOTS  16
#define SC_CREST_QUEUE  24
#define SC_CREST_GAP_MS 400u

static uint16_t *s_crest_px[SC_CREST_SLOTS];
static char s_crest_id[SC_CREST_SLOTS][SC_CREST_ID_MAX];
static uint32_t s_crest_age[SC_CREST_SLOTS];
static uint32_t s_crest_clock;
static char s_crest_q[SC_CREST_QUEUE][SC_CREST_ID_MAX];
static uint8_t s_crest_qh, s_crest_qt;
static uint32_t s_crest_last_ms;

static int crest_find(const char *id)
{
    for (int i = 0; i < SC_CREST_SLOTS; ++i) {
        if (s_crest_px[i] && strcmp(s_crest_id[i], id) == 0) return i;
    }
    return -1;
}

static void crest_enqueue(const char *id)
{
    if (!id || !id[0] || strlen(id) >= SC_CREST_ID_MAX) return;
    if (crest_find(id) >= 0) return;
    for (uint8_t i = s_crest_qh; i != s_crest_qt; i = (uint8_t)((i + 1) % SC_CREST_QUEUE)) {
        if (strcmp(s_crest_q[i], id) == 0) return; /* already queued */
    }
    const uint8_t next = (uint8_t)((s_crest_qt + 1) % SC_CREST_QUEUE);
    if (next == s_crest_qh) return; /* full: drop, a later frame retries */
    strncpy(s_crest_q[s_crest_qt], id, SC_CREST_ID_MAX - 1);
    s_crest_q[s_crest_qt][SC_CREST_ID_MAX - 1] = '\0';
    s_crest_qt = next;
}

static bool crest_fetch(const char *id)
{
    char url[96];
    snprintf(url, sizeof(url), "%s%s.raw", SC_CREST_BASE, id);

    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 9000,
        .buffer_size = 1024,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .keep_alive_enable = true,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return false;

    bool ok = false;
    uint8_t *tmp = NULL;
    int total = 0;

    if (esp_http_client_open(cli, 0) != ESP_OK) goto done;
    (void)esp_http_client_fetch_headers(cli);
    if (esp_http_client_get_status_code(cli) != 200) goto done;

    tmp = (uint8_t *)heap_caps_malloc(SC_CREST_BYTES, MALLOC_CAP_SPIRAM);
    if (!tmp) goto done;
    while (total < (int)SC_CREST_BYTES) {
        const int n = esp_http_client_read(cli, (char *)tmp + total,
                                           (int)SC_CREST_BYTES - (int)total);
        if (n <= 0) break;
        total += n;
    }
    if (total != (int)SC_CREST_BYTES) goto done;

    int slot = -1;
    for (int i = 0; i < SC_CREST_SLOTS; ++i) {
        if (!s_crest_px[i]) { slot = i; break; }
    }
    if (slot < 0) {
        slot = 0;
        for (int i = 1; i < SC_CREST_SLOTS; ++i) {
            if (s_crest_age[i] < s_crest_age[slot]) slot = i;
        }
    }
    if (!s_crest_px[slot]) {
        s_crest_px[slot] = (uint16_t *)heap_caps_malloc(SC_CREST_BYTES, MALLOC_CAP_SPIRAM);
    }
    if (!s_crest_px[slot]) goto done;

    for (int i = 0; i < SC_CREST_PX * SC_CREST_PX; ++i) {
        s_crest_px[slot][i] = (uint16_t)(tmp[i * 2] | ((uint16_t)tmp[i * 2 + 1] << 8));
    }
    strncpy(s_crest_id[slot], id, SC_CREST_ID_MAX - 1);
    s_crest_id[slot][SC_CREST_ID_MAX - 1] = '\0';
    s_crest_age[slot] = ++s_crest_clock;
    ok = true;

done:
    if (tmp) heap_caps_free(tmp);
    esp_http_client_close(cli);
    esp_http_client_cleanup(cli);
    if (!ok) ESP_LOGD(SC_NET_TAG, "crest %s unavailable", id);
    return ok;
}

const uint16_t *sc_crest_get(const char *espn_id)
{
    if (!espn_id || !espn_id[0]) return NULL;
    const int i = crest_find(espn_id);
    if (i >= 0) {
        s_crest_age[i] = ++s_crest_clock;
        return s_crest_px[i];
    }
    /* The eight followed clubs are in flash: paint them on the first frame
     * instead of queueing eight round trips behind a 400 ms gap. */
    const uint16_t *builtin = sc_crest_builtin_lookup(espn_id);
    if (builtin) return builtin;
    crest_enqueue(espn_id);
    return NULL;
}

void sc_crest_request(const char *espn_id)
{
    if (sc_crest_builtin_lookup(espn_id)) return;
    crest_enqueue(espn_id);
}

void sc_crest_step(void)
{
    if (s_crest_qh == s_crest_qt || !link_online()) return;
    const uint32_t now = tick_ms();
    if (s_crest_last_ms && (uint32_t)(now - s_crest_last_ms) < SC_CREST_GAP_MS) return;
    s_crest_last_ms = now;

    char id[SC_CREST_ID_MAX];
    memcpy(id, s_crest_q[s_crest_qh], sizeof(id));
    s_crest_qh = (uint8_t)((s_crest_qh + 1) % SC_CREST_QUEUE);
    if (crest_find(id) >= 0) return;
    (void)crest_fetch(id);
}

int sc_crest_cached_count(void)
{
    int n = 0;
    for (int i = 0; i < SC_CREST_SLOTS; ++i) {
        if (s_crest_px[i]) ++n;
    }
    return n;
}

void sc_crest_reset(void)
{
    for (int i = 0; i < SC_CREST_SLOTS; ++i) {
        if (s_crest_px[i]) {
            heap_caps_free(s_crest_px[i]);
            s_crest_px[i] = NULL;
        }
        s_crest_id[i][0] = '\0';
        s_crest_age[i] = 0;
    }
    s_crest_qh = s_crest_qt = 0;
    s_crest_clock = 0;
    s_crest_last_ms = 0;
}

/* Crest downloads run on their own low-priority task so a slow 5 KB fetch can
 * never stall the frame; the renderer only ever reads finished slots. */
static void crest_task(void *arg)
{
    (void)arg;
    while (!s_stop) {
        sc_crest_step();
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    s_crest_task = NULL;
    vTaskDelete(NULL);
}

#endif /* ESP_PLATFORM */
