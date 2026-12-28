/* Score Box — ESPN scoreboard poller.
 *
 * On the board this is a single FreeRTOS task with a 192 KB PSRAM scratch
 * buffer; it never touches the model directly. On the host it compiles to
 * stubs so the same app code links in the simulator tests. */
#include "score_net.h"
#include "score_model.h"
#include "crest_embedded.h"
#include "png_decode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static sc_net_ingest_fn s_ingest;

/* Longest ESPN team id we keep around ("132334" today, padded for growth). */
#define SC_CREST_ID_MAX 20

/* 临时工单的两个固定出口：提交方只写代号，图和小 JSON 都从这里取，端侧不会
 * 因为一条记录被改坏而去连别的域名。必须放在任何使用点之前（feed 槽位数组在最上面）。 */
#define SC_EXTRA_IMG_BASE  "https://bxgj2030.top/extra/img/"
#define SC_EXTRA_FEED_BASE "https://bxgj2030.top/extra/feed/"
#define SC_EXTRA_IMG_MAX   (512u * 1024u)
#define SC_FEED_MAX        4
#define SC_FEED_IDLE_MS    30000u
#define SC_FEED_RETRY_MS   60000u

static const char *const k_urls[SC_LEAGUE_COUNT] = {
    "https://site.api.espn.com/apis/site/v2/sports/soccer/eng.1/scoreboard",
    "https://site.api.espn.com/apis/site/v2/sports/soccer/esp.1/scoreboard",
    "https://site.api.espn.com/apis/site/v2/sports/soccer/ger.1/scoreboard",
    "https://site.api.espn.com/apis/site/v2/sports/soccer/fra.1/scoreboard",
    "https://site.api.espn.com/apis/site/v2/sports/soccer/uefa.champions/scoreboard",
};

bool score_net_parse_http_date(const char *s, int64_t *out_epoch)
{
    if (!s || !out_epoch) return false;
    const char *comma = strchr(s, ',');
    if (!comma) return false;
    int day = 0, year = 0, hh = 0, mm = 0, ss = 0;
    char mon[4] = {0};
    if (sscanf(comma + 1, "%d %3s %d %d:%d:%d", &day, mon, &year, &hh, &mm, &ss) != 6) return false;
    static const char k_mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char *mp = strstr(k_mon, mon);
    if (!mp || (mp - k_mon) % 3 != 0) return false;
    if (day < 1 || day > 31 || hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60) return false;
    if (year < 2023) return false;
    const int month = (int)(mp - k_mon) / 3 + 1;
    const int y = year - (month <= 2);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const int mp2 = (month + 9) % 12;
    const unsigned doy = (unsigned)((153 * mp2 + 2) / 5 + day - 1);
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    const int64_t days = (int64_t)era * 146097 + (int64_t)doe - 719468;
    *out_epoch = days * 86400 + hh * 3600 + mm * 60 + ss;
    return true;
}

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

/* Host: read the same assets off disk so previews match the panel exactly.
 * SCORE_CREST_DIR holds either <key>.raw (the baked 52x52 the eight followed
 * clubs ship with) or <key>.png (what a temporary fixture's contributor
 * uploads). Both land in one slot table, so a preview cannot tell them apart --
 * which is exactly the promise made to the contributor. */
static uint16_t *s_host_px[32];
static char s_host_id[32][SC_CREST_ID_MAX];

static int host_slot_of(const char *key)
{
    for (int i = 0; i < 32; ++i) {
        if (s_host_px[i] && strcmp(s_host_id[i], key) == 0) return i;
    }
    return -1;
}

static int host_free_slot(void)
{
    for (int i = 0; i < 32; ++i) {
        if (!s_host_px[i]) return i;
    }
    return -1;
}

static const uint16_t *host_store(int slot, const char *key)
{
    strncpy(s_host_id[slot], key, SC_CREST_ID_MAX - 1);
    s_host_id[slot][SC_CREST_ID_MAX - 1] = '\0';
    return s_host_px[slot];
}

const uint16_t *sc_crest_get(const char *key)
{
    if (!key || !key[0]) return NULL;
    const int hit = host_slot_of(key);
    if (hit >= 0) return s_host_px[hit];

    const char *dir = getenv("SCORE_CREST_DIR");
    if (!dir) dir = "dist/crest";

    char path[512];
    snprintf(path, sizeof(path), "%s/%s.raw", dir, key);
    FILE *f = fopen(path, "rb");
    if (f) {
        uint8_t tmp[SC_CREST_BYTES];
        const size_t got = fread(tmp, 1, SC_CREST_BYTES, f);
        fclose(f);
        if (got != SC_CREST_BYTES) return NULL;
        const int slot = host_free_slot();
        if (slot < 0) return NULL;
        s_host_px[slot] = (uint16_t *)malloc(SC_CREST_BYTES);
        if (!s_host_px[slot]) return NULL;
        for (int i = 0; i < SC_CREST_PX * SC_CREST_PX; ++i) {
            s_host_px[slot][i] = (uint16_t)(tmp[i * 2] | ((uint16_t)tmp[i * 2 + 1] << 8));
        }
        return host_store(slot, key);
    }

    snprintf(path, sizeof(path), "%s/%s.png", dir, key);
    f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > (4L * 1024L * 1024L)) { fclose(f); return NULL; }
    uint8_t *png = (uint8_t *)malloc((size_t)sz);
    if (!png) { fclose(f); return NULL; }
    const size_t got = fread(png, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(png); return NULL; }

    const int slot = host_free_slot();
    if (slot < 0) { free(png); return NULL; }
    s_host_px[slot] = (uint16_t *)malloc(SC_CREST_BYTES);
    if (!s_host_px[slot]) { free(png); return NULL; }
    if (!sc_png_decode_badge(png, (size_t)sz, s_host_px[slot])) {
        free(s_host_px[slot]);
        s_host_px[slot] = NULL;
        free(png);
        return NULL;
    }
    free(png);
    return host_store(slot, key);
}

void sc_crest_request(const char *key) { (void)key; }
void sc_crest_step(void) {}
int sc_crest_cached_count(void) { return 0; }
void sc_crest_reset(void) {}

/* Host: a feed is injected by the test, never fetched. */
void sc_net_set_feed_ingest(sc_net_feed_fn fn) { (void)fn; }
void sc_net_sync_feeds(const sc_match_t *list, int n) { (void)list; (void)n; }

#else /* ESP_PLATFORM */

#include <strings.h>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "mosaico_board.h"
#include <sys/time.h>
#include <time.h>

#define SC_CLOCK_VALID_EPOCH 1700000000 /* 2023-11-14 UTC */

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

static bool clock_is_set(void)
{
    return (int64_t)time(NULL) >= (int64_t)SC_CLOCK_VALID_EPOCH;
}

static void apply_http_date_header(const char *s)
{
    if (clock_is_set() || !s) return;
    int64_t epoch = 0;
    if (!score_net_parse_http_date(s, &epoch)) return;
    if (epoch < SC_CLOCK_VALID_EPOCH) return;
    struct timeval tv = { .tv_sec = (time_t)epoch, .tv_usec = 0 };
    if (settimeofday(&tv, NULL) == 0) {
        ESP_LOGW(SC_NET_TAG, "system clock set from HTTP Date -> epoch=%lld", (long long)epoch);
    }
}

/* 1.1.13 root-cause fix: esp_http_client_get_header() looks up client->request->headers
 * (OUTGOING request headers), where Date never exists, so the clock stayed at 1970 and
 * the dial stayed at 12:00 forever even with healthy network. Read the RESPONSE Date
 * header via HTTP_EVENT_ON_HEADER instead (independent of CONFIG_ESP_HTTP_CLIENT_SAVE_RESPONSE_HEADERS). */
static esp_err_t clock_http_event_handler(esp_http_client_event_t *evt)
{
    if (!evt || clock_is_set()) return ESP_OK;
    if (evt->event_id == HTTP_EVENT_ON_HEADER && evt->header_key && evt->header_value &&
        strcasecmp(evt->header_key, "Date") == 0) {
        apply_http_date_header(evt->header_value);
    }
    return ESP_OK;
}

/* Plain HTTP carries no certificate time check, so it works even while the
 * board clock is stuck at 1970 and all HTTPS calls would fail validation. */
static bool sync_clock_from_http(void)
{
    static const char *const k_time_urls[] = {
        "http://connect.rom.miui.com/generate_204",
        "http://www.baidu.com",
        "http://www.qq.com",
    };
    for (size_t i = 0; i < sizeof(k_time_urls) / sizeof(k_time_urls[0]); ++i) {
        esp_http_client_config_t cfg = {
            .url = k_time_urls[i],
            .timeout_ms = 4000,
            .buffer_size = 1024,
            .disable_auto_redirect = true,
            .event_handler = clock_http_event_handler,
        };
        esp_http_client_handle_t cli = esp_http_client_init(&cfg);
        if (!cli) continue;
        bool ok = false;
        if (esp_http_client_open(cli, 0) == ESP_OK) {
            (void)esp_http_client_fetch_headers(cli);
            /* Date is harvested by clock_http_event_handler on HTTP_EVENT_ON_HEADER
             * (and possibly during open()). Never call esp_http_client_get_header()
             * here: it searches outgoing request headers and always misses Date. */
            ok = clock_is_set();
        }
        esp_http_client_close(cli);
        esp_http_client_cleanup(cli);
        if (ok) return true;
    }
    return false;
}

static int fetch_url(const char *url, char *buf, size_t cap)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 12000,
        .buffer_size = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .keep_alive_enable = true,
        .event_handler = clock_http_event_handler,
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

static int fetch_league(uint8_t idx, char *buf, size_t cap)
{
    if (idx >= SC_LEAGUE_COUNT) return -1;
    return fetch_url(k_urls[idx], buf, cap);
}

/* S赛临时工单：独立一条 URL，不进 k_urls、不参与联赛轮询成本核算。
 * 平时多半是空数组，请求一次几 KB。 */
#define SC_EXTRA_URL "https://bxgj2030.top/extra/events.json"

/* ---- 临时场自己的实时源 -------------------------------------------------
 * 只拉"这一场"，不重发整份 events.json。四条上限：同时挂四场 S 赛已经比
 * 任何一个真实夜晚都多，再多就看不过来。 */
typedef struct {
    char key[SC_ASSET_KEY_CAP];
    char mid[SC_ID_CAP];
    uint32_t due;
} sc_feed_slot_t;

static sc_feed_slot_t s_feeds[SC_FEED_MAX];
static int s_feed_n;
static sc_net_feed_fn s_feed_ingest;
static void feed_poll(void);

static void net_task(void *arg)
{
    (void)arg;
    uint32_t due[SC_LEAGUE_COUNT];
    const uint32_t t0 = tick_ms();
    for (int i = 0; i < SC_LEAGUE_COUNT; ++i) due[i] = t0;
    uint32_t extra_due = t0;
    uint32_t clock_due = t0;

    while (!s_stop) {
        if (!s_buf) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        if (!link_online()) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        const uint32_t loop_now = tick_ms();
        if (!clock_is_set() && (int32_t)(loop_now - clock_due) >= 0) {
            clock_due = loop_now + 60000u;
            if (!sync_clock_from_http()) {
                ESP_LOGW(SC_NET_TAG, "HTTP Date clock sync failed, retry in 60s");
            }
        }
        if (s_refresh) {
            s_refresh = false;
            const uint32_t now = tick_ms();
            for (int i = 0; i < SC_LEAGUE_COUNT; ++i) due[i] = now;
            extra_due = now;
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

        /* S赛临时工单层：与联赛轮询并列，但独立计时、独立失败退避 */
        if (!s_stop) {
            const uint32_t now = tick_ms();
            if ((int32_t)(now - extra_due) >= 0) {
                const int n = fetch_url(SC_EXTRA_URL, s_buf, SC_NET_BUF_BYTES);
                uint32_t interval = SC_NET_RETRY_MS;
                if (n > 0) {
                    interval = s_ingest
                        ? s_ingest(SC_EXTRA_LEAGUE_IDX, s_buf, (size_t)n)
                        : SC_POLL_IDLE_MS;
                    if (interval == 0) interval = SC_POLL_IDLE_MS;
                } else {
                    ESP_LOGD(SC_NET_TAG, "extra fetch failed (%d)", n);
                }
                extra_due = tick_ms() + interval;
                worked = true;
            }
        }

        /* 临时场各自的比分源：自带到期判断，没到期立即返回 */
        if (!s_stop) feed_poll();

        if (!worked) vTaskDelay(pdMS_TO_TICKS(200));
    }
    s_task = NULL;
    vTaskDeleteWithCaps(NULL);
}

bool sc_net_start(void)
{
    if (!s_task) {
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
         * already eats most of 8. Keep a wide margin instead of guessing.
         * 1.1.11: 栈改放 PSRAM（与下方 score_crest 一致），把 24 KB 内部 RAM
         * 留给 TinyUSB DMA 与 IRIS 控制链路，防止内部 RAM 挤占导致 USB IRIS
         * 起不来、比分盒失去远程 enter_recovery 切 Vibe Mode 能力。 */
        if (xTaskCreateWithCaps(net_task, "score_net", 24576, NULL, 4,
                                &s_task, MALLOC_CAP_SPIRAM) != pdPASS) {
            s_task = NULL;
            return false;
        }
    }
    /* 队徽拉取同样跑 TLS 握手：24 KB 栈放 PSRAM，不与内部 RAM 抢余量；
     * 检查创建返回值，且允许后续 sc_net_start 在任务缺失时补建。 */
    if (!s_crest_task) {
        if (xTaskCreateWithCaps(crest_task, "score_crest", 24576, NULL, 2,
                                &s_crest_task, MALLOC_CAP_SPIRAM) != pdPASS) {
            s_crest_task = NULL;
            ESP_LOGE(SC_NET_TAG, "score_crest task create failed (psram stack)");
        }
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
#define SC_CREST_BASE      "https://score-box-data.pages.dev/crest/"
#define SC_CREST_SLOTS     16
#define SC_CREST_QUEUE     24
#define SC_CREST_GAP_MS    400u
#define SC_CREST_FAIL_MAX  8
#define SC_CREST_RETRY_MS  20000u

/* 临时工单的两个固定出口（已上移到文件头，供 feed 槽位数组使用）：见顶部 SC_EXTRA_* 定义。 */

static uint16_t *s_crest_px[SC_CREST_SLOTS];
static char s_crest_id[SC_CREST_SLOTS][SC_CREST_ID_MAX];
static uint32_t s_crest_age[SC_CREST_SLOTS];
static uint32_t s_crest_clock;
static char s_crest_q[SC_CREST_QUEUE][SC_CREST_ID_MAX];
static uint8_t s_crest_qh, s_crest_qt;
static uint32_t s_crest_last_ms;
static char s_fail_id[SC_CREST_FAIL_MAX][SC_CREST_ID_MAX];
static uint32_t s_fail_ms[SC_CREST_FAIL_MAX];
static uint8_t s_fail_next;

static int crest_find(const char *id)
{
    for (int i = 0; i < SC_CREST_SLOTS; ++i) {
        if (s_crest_px[i] && strcmp(s_crest_id[i], id) == 0) return i;
    }
    return -1;
}

static bool crest_in_cooldown(const char *id)
{
    const uint32_t now = tick_ms();
    for (int i = 0; i < SC_CREST_FAIL_MAX; ++i) {
        if (s_fail_ms[i] && strcmp(s_fail_id[i], id) == 0) {
            return (uint32_t)(now - s_fail_ms[i]) < SC_CREST_RETRY_MS;
        }
    }
    return false;
}

static void crest_note_failure(const char *id)
{
    int slot = s_fail_next;
    for (int i = 0; i < SC_CREST_FAIL_MAX; ++i) {
        if (strcmp(s_fail_id[i], id) == 0) { slot = i; break; }
    }
    snprintf(s_fail_id[slot], sizeof(s_fail_id[slot]), "%s", id);
    s_fail_ms[slot] = tick_ms() | 1u;
    if (slot == s_fail_next) s_fail_next = (uint8_t)((slot + 1) % SC_CREST_FAIL_MAX);
}

static void crest_clear_failure(const char *id)
{
    for (int i = 0; i < SC_CREST_FAIL_MAX; ++i) {
        if (strcmp(s_fail_id[i], id) == 0) s_fail_ms[i] = 0;
    }
}

static void crest_enqueue(const char *id)
{
    if (!id || !id[0] || strlen(id) >= SC_CREST_ID_MAX) return;
    if (crest_find(id) >= 0 || crest_in_cooldown(id)) return;
    for (uint8_t i = s_crest_qh; i != s_crest_qt; i = (uint8_t)((i + 1) % SC_CREST_QUEUE)) {
        if (strcmp(s_crest_q[i], id) == 0) return; /* already queued */
    }
    const uint8_t next = (uint8_t)((s_crest_qt + 1) % SC_CREST_QUEUE);
    if (next == s_crest_qh) return; /* full: drop, a later frame retries */
    strncpy(s_crest_q[s_crest_qt], id, SC_CREST_ID_MAX - 1);
    s_crest_q[s_crest_qt][SC_CREST_ID_MAX - 1] = '\0';
    s_crest_qt = next;
}

/* ESPN ids are bare digits; a temporary fixture's badge key is a slug
 * ("nmar-farewell-home"), which is what tells the two delivery formats apart
 * without adding a second field to the cache table. */
static bool key_is_numeric(const char *s)
{
    if (!s || !s[0]) return false;
    for (const char *p = s; *p; ++p) {
        if (*p < '0' || *p > '9') return false;
    }
    return true;
}

static int crest_claim_slot(void)
{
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
    return s_crest_px[slot] ? slot : -1;
}

/* Badge a contributor uploaded: a normal square PNG, any size up to 512 KB.
 * Read it in one growing buffer and let the decoder do the rest. */
static uint8_t *fetch_blob(const char *url, size_t max, size_t *out_len)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 12000,
        .buffer_size = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .keep_alive_enable = true,
        .event_handler = clock_http_event_handler,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return NULL;

    uint8_t *buf = NULL;
    size_t cap = 16384u, len = 0;
    *out_len = 0;

    if (esp_http_client_open(cli, 0) != ESP_OK) goto fail;
    (void)esp_http_client_fetch_headers(cli);
    if (esp_http_client_get_status_code(cli) != 200) goto fail;

    buf = (uint8_t *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!buf) goto fail;

    for (;;) {
        if (len == cap) {
            if (cap >= max) goto fail;
            size_t ncap = cap * 2u;
            if (ncap > max) ncap = max;
            uint8_t *nb = (uint8_t *)heap_caps_malloc(ncap, MALLOC_CAP_SPIRAM);
            if (!nb) goto fail;
            memcpy(nb, buf, len);
            heap_caps_free(buf);
            buf = nb;
            cap = ncap;
        }
        const int n = esp_http_client_read(cli, (char *)buf + len, (int)(cap - len));
        if (n < 0) goto fail;
        if (n == 0) break;
        len += (size_t)n;
    }
    if (len < 64u) goto fail;

    esp_http_client_close(cli);
    esp_http_client_cleanup(cli);
    *out_len = len;
    return buf;

fail:
    if (buf) heap_caps_free(buf);
    esp_http_client_close(cli);
    esp_http_client_cleanup(cli);
    return NULL;
}

static bool crest_fetch(const char *id)
{
    if (!id || !id[0]) return false;

    const bool numeric = key_is_numeric(id);
    uint16_t *dst;
    int slot;

    if (numeric) {
        char url[96];
        snprintf(url, sizeof(url), "%s%s.raw", SC_CREST_BASE, id);

        esp_http_client_config_t cfg = {
            .url = url,
            .timeout_ms = 9000,
            .buffer_size = 1024,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .keep_alive_enable = true,
            .event_handler = clock_http_event_handler,
        };
        esp_http_client_handle_t cli = esp_http_client_init(&cfg);
        if (!cli) return false;

        bool ok = false;
        uint8_t *tmp = NULL;
        int total = 0;
        int status = 0;
        const esp_err_t open_err = esp_http_client_open(cli, 0);

        if (open_err != ESP_OK) {
            ESP_LOGW(SC_NET_TAG, "crest %s raw open failed: %s", id, esp_err_to_name(open_err));
            goto raw_done;
        }
        (void)esp_http_client_fetch_headers(cli);
        status = esp_http_client_get_status_code(cli);
        if (status != 200) {
            ESP_LOGW(SC_NET_TAG, "crest %s raw http %d", id, status);
            goto raw_done;
        }

        tmp = (uint8_t *)heap_caps_malloc(SC_CREST_BYTES, MALLOC_CAP_SPIRAM);
        if (!tmp) goto raw_done;
        while (total < (int)SC_CREST_BYTES) {
            const int n = esp_http_client_read(cli, (char *)tmp + total,
                                               (int)SC_CREST_BYTES - (int)total);
            if (n <= 0) break;
            total += n;
        }
        if (total != (int)SC_CREST_BYTES) {
            ESP_LOGW(SC_NET_TAG, "crest %s raw short read %d/%u", id, total, (unsigned)SC_CREST_BYTES);
            goto raw_done;
        }

        slot = crest_claim_slot();
        if (slot < 0) goto raw_done;
        dst = s_crest_px[slot];
        for (int i = 0; i < SC_CREST_PX * SC_CREST_PX; ++i) {
            dst[i] = (uint16_t)(tmp[i * 2] | ((uint16_t)tmp[i * 2 + 1] << 8));
        }
        ok = true;

    raw_done:
        if (tmp) heap_caps_free(tmp);
        esp_http_client_close(cli);
        esp_http_client_cleanup(cli);
        if (!ok) return false;
        ESP_LOGI(SC_NET_TAG, "crest %s raw loaded (5408B)", id);
    } else {
        char url[128];
        snprintf(url, sizeof(url), "%s%s.png", SC_EXTRA_IMG_BASE, id);
        size_t blob_len = 0;
        uint8_t *blob = fetch_blob(url, SC_EXTRA_IMG_MAX, &blob_len);
        if (!blob) {
            ESP_LOGW(SC_NET_TAG, "badge %s png fetch failed", id);
            return false;
        }
        slot = crest_claim_slot();
        if (slot < 0) {
            heap_caps_free(blob);
            return false;
        }
        dst = s_crest_px[slot];
        if (!sc_png_decode_badge(blob, blob_len, dst)) {
            heap_caps_free(blob);
            ESP_LOGW(SC_NET_TAG, "badge %s not a readable png", id);
            return false;
        }
        heap_caps_free(blob);
    }

    strncpy(s_crest_id[slot], id, SC_CREST_ID_MAX - 1);
    s_crest_id[slot][SC_CREST_ID_MAX - 1] = '\0';
    s_crest_age[slot] = ++s_crest_clock;
    crest_clear_failure(id);
    return true;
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
    if (!crest_fetch(id)) crest_note_failure(id);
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
    memset(s_fail_id, 0, sizeof(s_fail_id));
    memset(s_fail_ms, 0, sizeof(s_fail_ms));
    s_fail_next = 0;
}

/* Crest downloads run on their own low-priority task so a slow 5 KB fetch can
 * never stall the frame; the renderer only ever reads finished slots. */
static void crest_task(void *arg)
{
    (void)arg;
    ESP_LOGI(SC_NET_TAG, "crest task up (24KB psram stack), hwm=%u",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    while (!s_stop) {
        sc_crest_step();
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    s_crest_task = NULL;
    vTaskDeleteWithCaps(NULL);
}

/* ---- 临时场的实时比分 ---------------------------------------------------- */

void sc_net_set_feed_ingest(sc_net_feed_fn fn) { s_feed_ingest = fn; }

void sc_net_sync_feeds(const sc_match_t *list, int n)
{
    if (!list || n <= 0) {
        s_feed_n = 0;
        return;
    }

    sc_feed_slot_t next[SC_FEED_MAX];
    int k = 0;
    for (int i = 0; i < n && k < SC_FEED_MAX; ++i) {
        const sc_match_t *m = &list[i];
        if (!m->feed[0]) continue;
        /* 只在真正进行中才值得 30 秒一次；赛前和完场交给静态记录 */
        if (m->state != SC_STATE_LIVE) continue;

        memset(&next[k], 0, sizeof(next[k]));
        strncpy(next[k].key, m->feed, SC_ASSET_KEY_CAP - 1);
        strncpy(next[k].mid, m->id, SC_ID_CAP - 1);
        next[k].due = tick_ms();

        for (int j = 0; j < s_feed_n; ++j) {
            if (strcmp(s_feeds[j].key, next[k].key) == 0) {
                next[k].due = s_feeds[j].due; /* 已在排队就保留原计时 */
                break;
            }
        }
        ++k;
    }

    memcpy(s_feeds, next, sizeof(next[0]) * (size_t)k);
    s_feed_n = k;
}

static void feed_poll(void)
{
    if (s_feed_n <= 0 || !s_feed_ingest) return;
    if (!link_online()) return;

    const uint32_t now = tick_ms();
    for (int i = 0; i < s_feed_n; ++i) {
        if ((int32_t)(now - s_feeds[i].due) < 0) continue;

        char url[128];
        snprintf(url, sizeof(url), "%s%s.json", SC_EXTRA_FEED_BASE, s_feeds[i].key);
        const int n = fetch_url(url, s_buf, SC_NET_BUF_BYTES);
        if (n > 0) {
            s_feed_ingest(s_feeds[i].mid, s_buf, (size_t)n);
        } else {
            ESP_LOGD(SC_NET_TAG, "feed %s fetch failed (%d)", s_feeds[i].key, n);
        }
        s_feeds[i].due = tick_ms() + (n > 0 ? SC_FEED_IDLE_MS : SC_FEED_RETRY_MS);
        return; /* 一次只发一个，主循环马上回来发下一个 */
    }
}

#endif /* ESP_PLATFORM */
