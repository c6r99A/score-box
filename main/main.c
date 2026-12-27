/** Minimal product entry point. System interaction stays in the baseline. */
#include "esp_log.h"
#include "esp_iris.h"
#include "nvs_flash.h"
#include "mosaico_board_product.h"
#include "mosaico_iris.h"
#include "mosaico_product_manifest.h"

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "hal/usb_utmi_ll.h"
extern bool tud_mounted(void) __attribute__((weak));
#endif

#ifndef MOSAICO_PRODUCT_DESCRIPTOR_GETTER
#error "MOSAICO_PRODUCT_DESCRIPTOR_GETTER must come from product.json"
#endif

#ifdef MOSAICO_PRODUCT_BOARD_CONFIG_GETTER
extern const mosaico_board_config_t *MOSAICO_PRODUCT_BOARD_CONFIG_GETTER(void);
#endif
extern const mosaico_product_descriptor_t *MOSAICO_PRODUCT_DESCRIPTOR_GETTER(void);

static const mosaico_board_config_t *product_board_config_get_default(
    const mosaico_product_descriptor_t *descriptor)
{
#ifdef MOSAICO_PRODUCT_BOARD_CONFIG_GETTER
    (void)descriptor;
    return MOSAICO_PRODUCT_BOARD_CONFIG_GETTER();
#else
    static mosaico_board_config_t config;
    if (!config.abi_version) {
        config = (mosaico_board_config_t)MOSAICO_BOARD_CONFIG_INIT(descriptor);
    }
    return &config;
#endif
}

#ifdef ESP_PLATFORM
/* 1.1.12 root-cause fix: never leave score box running without a MOUNTED USB IRIS link.
 * 1.1.11 only checked esp_iris_is_started(), which stays true once the TinyUSB
 * task is created even when the physical USB link never mounts on the host
 * (e.g. after an S31 CPU-only watchdog reset left the HS USB DMA engine dirty).
 * Official Recovery Vibe Mode has Wi-Fi TCP IRIS as a lifeline, but the official
 * baseline keeps normal IDEA apps USB-only for IRIS, so score box must keep its
 * own USB 0x4002 + enter_recovery channel healthy without physical buttons.
 *
 * Recovery ladder when started but tud_mounted() is false:
 *  - every 10s: restart IRIS if esp_iris_is_started() became false;
 *  - every ~60s unmounted: stop IRIS, gate all USB OTG/UTMI bus clocks OFF
 *    for 1.5s, re-enable clocks, pulse hardware AHB + APB + PHY reset lines
 *    via usb_utmi_ll_reset_register(), then start IRIS again.
 * Unlike TinyUSB soft csftrst (which can hang on dirty DMA), hard AHB/APB/PHY
 * resets plus a 1.5s clock/power-down window clear a wedged HS USB DMA/PHY state
 * without a CPU deep sleep (which would pull ~13KB of sleep IRAM code into
 * internal RAM and blow the static budget, or cause a 3s black-screen reboot).
 * No deep sleep is used: on pure chargers a pulse just re-enumerates cleanly
 * and never blacks out the scoreboard. */
static uint32_t s_unmounted_ticks;

static void iris_keepalive_task(void *arg)
{
    (void)arg;
    s_unmounted_ticks = 0;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        if (!esp_iris_is_started()) {
            const esp_err_t err = mosaico_iris_start();
            if (err == ESP_OK || esp_iris_is_started()) {
                ESP_LOGI("product", "IRIS stack re-established");
            } else {
                ESP_LOGW("product", "IRIS stack start failed (%s); retry in 10s",
                         esp_err_to_name(err));
            }
            continue;
        }

        if (tud_mounted == NULL || tud_mounted()) {
            s_unmounted_ticks = 0;
            continue;
        }

        s_unmounted_ticks++;
        if (s_unmounted_ticks < 6) {
            continue;
        }
        s_unmounted_ticks = 0;

        ESP_LOGW("product", "USB unmounted ~60s; hardware AHB/APB/PHY + clock-gate reset");
        (void)mosaico_iris_stop();
        usb_utmi_ll_enable_bus_clock(false);
        vTaskDelay(pdMS_TO_TICKS(1500));
        usb_utmi_ll_enable_bus_clock(true);
        usb_utmi_ll_reset_register();
        vTaskDelay(pdMS_TO_TICKS(50));
        (void)mosaico_iris_start();
    }
}
#endif

void app_main(void)
{
    esp_err_t error = nvs_flash_init();
    if (error != ESP_OK) {
        ESP_LOGE("product",
                 "NVS initialization failed; stored data preserved: %s",
                 esp_err_to_name(error));
        return;
    }

    /* Track failures in product initialization before starting the USB link. */
    error = esp_iris_boot_probe();
    if (error != ESP_OK) {
        ESP_LOGE("product", "ESP-Iris boot tracking failed: %s", esp_err_to_name(error));
        return;
    }

    const mosaico_product_descriptor_t *descriptor =
        MOSAICO_PRODUCT_DESCRIPTOR_GETTER();
    const char *contract_error = NULL;
    if (!mosaico_product_contract_validate(&mosaico_product_manifest_contract,
                                         descriptor, &contract_error)) {
        ESP_LOGE("product", "Product manifest mismatch: %s",
                 contract_error ? contract_error : "unknown");
        return;
    }

    const mosaico_board_config_t *config =
        product_board_config_get_default(descriptor);
    if (config == NULL || config->product != descriptor) {
        ESP_LOGE("product", "Board config and manifest select different products");
        return;
    }
#ifdef MOSAICO_FRAMEWORK_ENABLE_IRIS
    error = mosaico_iris_prepare_screen();
    if (error != ESP_OK) {
        ESP_LOGE("product", "Screen capture initialization failed: %s",
                 esp_err_to_name(error));
        return;
    }
#endif

    if (!mosaico_board_start_ex(config)) {
        ESP_LOGE("product", "Mosaico IDEA SDK startup failed");
        return;
    }

    error = mosaico_iris_start();
    if (error != ESP_OK) {
        ESP_LOGE("product", "ESP-Iris startup failed: %s",
                 esp_err_to_name(error));
    }
#ifdef ESP_PLATFORM
    if (xTaskCreateWithCaps(iris_keepalive_task, "iris_guard", 4096, NULL, 5,
                            NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE("product", "IRIS keepalive task create failed");
    }
#endif
}
