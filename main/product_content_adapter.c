/** Score Box — product-owned scene and behaviour.
 *
 * The framework keeps chrome, power, voice and hardware; this file only maps
 * the product lifecycle onto the score app. */
#include "product_content_adapter.h"

#include <string.h>

#include "mosaico_runtime.h"
#include "mosaico_product_manifest.h"
#include "score_app.h"

typedef struct {
    uint8_t schema;
    uint8_t reserved[3];
} product_persistent_state_t;

static product_persistent_state_t s_persistent_state = { .schema = 1u };

static bool product_state_validate(const void *data, size_t size, void *context)
{
    (void)context;
    if (data == NULL || size != sizeof(product_persistent_state_t)) return false;
    product_persistent_state_t value;
    memcpy(&value, data, sizeof(value));
    return value.schema <= 1u && value.reserved[0] == 0u &&
           value.reserved[1] == 0u && value.reserved[2] == 0u;
}

const mosaico_board_product_state_t *product_state_descriptor_get(void)
{
    static const mosaico_board_product_state_t state = {
        .schema_version = 1u,
        .data = &s_persistent_state,
        .size = sizeof(s_persistent_state),
        .validate = product_state_validate,
    };
    return &state;
}

static mosaico_theme_t THEMES[] = {
    {
        .key = "score",
        .acc = { .red = 0x2F, .green = 0xD0, .blue = 0x7A },
    },
};

static mosaico_mode_t s_modes[MOSAICO_SPEC_MAX_MODES];
static mosaico_guide_line_t s_guide[1];

/* ---- product ops ------------------------------------------------------- */

static void product_start(void *context)
{
    (void)context;
    (void)sc_app_start();
}

static void product_stop(void *context)
{
    (void)context;
    sc_app_stop();
}

static void product_event(void *context, const mosaico_product_event_t *event)
{
    (void)context;
    if (event == NULL) return;
    sc_app_event(event->type, event->payload, event->payload_size);
}

static void product_frame(void *context, const mosaico_ctx_t *ctx,
                          uint32_t now_ms, uint32_t elapsed_ms)
{
    (void)context;
    (void)ctx;
    (void)elapsed_ms;
    sc_app_frame(now_ms);
}

static bool product_tap(void *context, const mosaico_ctx_t *ctx,
                        int16_t x, int16_t y)
{
    (void)context;
    (void)ctx;
    return sc_app_tap(x, y);
}

static const mosaico_product_ops_t PRODUCT_OPS = {
    .on_start = product_start,
    .on_stop = product_stop,
    .on_event = product_event,
    .on_tap = product_tap,
    .on_frame = product_frame,
};

/* ---- adapter ----------------------------------------------------------- */

const mosaico_content_adapter_t *product_content_adapter_get(void)
{
    static mosaico_content_adapter_t adapter;
    if (!adapter.id) {
        for (uint8_t index = 0; index < mosaico_product_manifest_contract.mode_count; ++index) {
            s_modes[index].zh = mosaico_product_manifest_contract.modes[index].zh;
            s_modes[index].en = mosaico_product_manifest_contract.modes[index].en;
            s_modes[index].styles = mosaico_product_manifest_contract.modes[index].style_count;
        }
        adapter.id = mosaico_product_manifest_contract.product_id;
        adapter.version = mosaico_product_manifest_contract.product_version;
        THEMES[0].zh = mosaico_product_manifest_contract.product_name_zh;
        THEMES[0].en = mosaico_product_manifest_contract.product_name_en;
        adapter.themes = THEMES;
        adapter.theme_count = 1;
        adapter.default_theme = 0;
        adapter.modes = s_modes;
        adapter.mode_count = mosaico_product_manifest_contract.mode_count;
        adapter.guide_lines = s_guide;
        s_guide[0].zh = mosaico_product_contract_text(
            &mosaico_product_manifest_contract, "home.action", false);
        s_guide[0].en = mosaico_product_contract_text(
            &mosaico_product_manifest_contract, "home.action", true);
        adapter.guide_line_count = 1;
    }
    return &adapter;
}

const mosaico_product_descriptor_t *product_descriptor_get(void)
{
    static mosaico_product_descriptor_t descriptor;
    if (!descriptor.abi_version) {
        mosaico_product_descriptor_from_legacy(&descriptor, product_content_adapter_get());
        descriptor.ops = &PRODUCT_OPS;
        descriptor.context = NULL;
        descriptor.capabilities = mosaico_product_manifest_contract.capabilities;
        descriptor.policy.frame_interval_ms = sc_app_frame_interval_ms();
        /* Monitoring must continue while the product is open, so system idle
         * sleep never fires underneath it; the app-level guard owns the panel.
         * IDLE_SLEEP_NEVER only clears the default timeout and still yields to
         * a persisted user idle_sleep_minutes (which blacks the physical panel
         * and pauses on_frame while the cached surface keeps showing a stale
         * board). IDLE_SLEEP_DISABLED turns system idle sleep off outright. */
        descriptor.power.idle_sleep_policy = MOSAICO_PRODUCT_IDLE_SLEEP_DISABLED;
    }
    return &descriptor;
}
