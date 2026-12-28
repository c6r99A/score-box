#include "score_recovery_http.h"

#ifdef ESP_PLATFORM

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_iris.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mosaico_boot.h"
#include "score_recovery_auth.h"

#define TAG "sb_vibe"

static httpd_handle_t s_httpd = NULL;
static uint8_t s_sta_mac[6];
static volatile bool s_restart_scheduled = false;

/* Same clean shutdown path as official mosaico_iris enter_recovery_rpc:
 * write recovery intent -> esp_restart() (system reset, never watchdog hard reset).
 * Official source warns stack must be >= ~6 KiB so esp_wifi_stop() inside
 * esp_restart() completes; use the exact official 6144 stack in internal RAM. */
static void sb_vibe_restart_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
    vTaskDelete(NULL);
}

static esp_err_t health_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    const char *ver = esp_app_get_description()->version;
    char body[128];
    int n = snprintf(body, sizeof(body),
                     "{\"ok\":true,\"app\":\"score-box\",\"version\":\"%s\"}",
                     ver ? ver : "");
    if (n < 0) n = 0;
    return httpd_resp_send(req, body, n);
}

static esp_err_t vibe_post_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json; charset=utf-8");

    if (s_restart_scheduled) {
        return httpd_resp_sendstr(req,
            "{\"ok\":true,\"already_scheduled\":true,\"target\":\"vibe_mode\"}");
    }

    char token[32] = {0};
    const size_t tok_len = httpd_req_get_hdr_value_len(req, "X-SB-Token");
    if (tok_len == 0 || tok_len >= sizeof(token) ||
        httpd_req_get_hdr_value_str(req, "X-SB-Token", token, sizeof(token)) != ESP_OK ||
        !sc_recovery_token_valid(token, s_sta_mac)) {
        memset(token, 0, sizeof(token));
        httpd_resp_set_status(req, "403 Forbidden");
        return httpd_resp_sendstr(req, "{\"error\":\"forbidden\"}");
    }
    memset(token, 0, sizeof(token));

    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *vibe = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_TEST, "vibe_mode");
    if (running == NULL || vibe == NULL || running->address == vibe->address) {
        httpd_resp_set_status(req, "409 Conflict");
        return httpd_resp_sendstr(req, "{\"error\":\"not_applicable\"}");
    }

    /* Exact official sequence from mosaico_iris.c enter_recovery_rpc(). */
    esp_err_t err = esp_iris_mark_planned_restart();
    if (err == ESP_OK) err = mosaico_boot_request_recovery();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "prepare Vibe Mode intent failed: %s", esp_err_to_name(err));
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"error\":\"intent_failed\"}");
    }

    s_restart_scheduled = true;
    if (xTaskCreate(sb_vibe_restart_task, "sb_to_vibe", 6144, NULL, 5, NULL) != pdPASS) {
        s_restart_scheduled = false;
        (void)mosaico_boot_select(running->address);
        ESP_LOGE(TAG, "cannot create restart task");
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"error\":\"no_mem\"}");
    }

    ESP_LOGI(TAG, "remote Wi-Fi switch accepted -> clean reboot into Vibe Mode");
    return httpd_resp_sendstr(req,
        "{\"ok\":true,\"target\":\"vibe_mode\"}");
}

void sc_recovery_http_start(void)
{
    if (s_httpd != NULL) return;

    if (esp_read_mac(s_sta_mac, ESP_MAC_WIFI_STA) != ESP_OK) {
        ESP_LOGE(TAG, "read STA MAC failed; Wi-Fi lifeline not started");
        return;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = SC_VIBE_HTTP_PORT;
    /* board_prov_http uses ESP_HTTPD_DEF_CTRL_PORT + 1 and ESP-IDF default is +0;
     * keep well clear of both. */
    config.ctrl_port = ESP_HTTPD_DEF_CTRL_PORT + 7;
    config.max_open_sockets = 3;
    config.max_uri_handlers = 4;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 3;
    config.send_wait_timeout = 3;
    config.stack_size = 6144;
    config.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

    esp_err_t err = httpd_start(&s_httpd, &config);
    if (err != ESP_OK) {
        s_httpd = NULL;
        ESP_LOGE(TAG, "Wi-Fi lifeline httpd_start failed: %s", esp_err_to_name(err));
        return;
    }

    const httpd_uri_t health_uri = {
        .uri = "/health", .method = HTTP_GET, .handler = health_get_handler,
    };
    const httpd_uri_t vibe_uri = {
        .uri = "/vibe", .method = HTTP_POST, .handler = vibe_post_handler,
    };
    if (httpd_register_uri_handler(s_httpd, &health_uri) != ESP_OK ||
        httpd_register_uri_handler(s_httpd, &vibe_uri) != ESP_OK) {
        ESP_LOGE(TAG, "register Wi-Fi lifeline routes failed");
        httpd_stop(s_httpd);
        s_httpd = NULL;
        return;
    }

    ESP_LOGI(TAG, "Wi-Fi Vibe switch lifeline listening on TCP %d",
             SC_VIBE_HTTP_PORT);
}

#endif /* ESP_PLATFORM */
