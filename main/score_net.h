/* Score Box — ESPN poller contract.
 *
 * The poller only fetches: it hands each league payload to one ingest callback
 * and asks that callback how long to wait before the next request for that
 * league. All parsing and goal detection stay in the model/app so the host
 * tests can drive them without a network. */
#ifndef SCORE_NET_H
#define SCORE_NET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "score_model.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Returns the next poll interval for `league_idx`, in milliseconds. */
typedef uint32_t (*sc_net_ingest_fn)(uint8_t league_idx, const char *json, size_t len);

void sc_net_set_ingest(sc_net_ingest_fn fn);

/* Starts the poller task on the board; a no-op on the host build. */
bool sc_net_start(void);
void sc_net_stop(void);
bool sc_net_running(void);

/* Ask the poller to re-fetch every league as soon as the link is up. */
void sc_net_refresh_now(void);

/* Host/tests: deliver a payload exactly as the poller would. */
void sc_net_inject(uint8_t league_idx, const char *json, size_t len);

const char *sc_net_url(uint8_t league_idx);

/* Parse RFC 7231 IMF-fixdate ("Mon, 28 Dec 2026 00:11:37 GMT") into UTC epoch
 * seconds. Pure function shared by the firmware clock sync and host tests. */
bool score_net_parse_http_date(const char *s, int64_t *out_epoch);

/* ---- club crests -------------------------------------------------------
 * 队徽不进固件：按 ESPN team id 从数据出口取 52x52 RGB565，只留在 PSRAM，
 * 退出应用即释放。每一支球队都走同一条路，所以不会出现「这几队有徽、那几
 * 队没有」的落差；取不到时画暗环 + 缩写占位，绝不显示空白。 */
#define SC_CREST_PX 52
#define SC_CREST_BYTES (SC_CREST_PX * SC_CREST_PX * 2)

/* 命中返回 52x52 RGB565（行优先）指针；未命中返回 NULL 并自动入队下载。 */
const uint16_t *sc_crest_get(const char *espn_id);
/* 主动排队下载（待机预拉 / 开赛前准备），重复调用安全。 */
void sc_crest_request(const char *espn_id);
/* 推进一次下载：应用每帧调用，内部限流且单次不阻塞画面。 */
void sc_crest_step(void);
int sc_crest_cached_count(void);
void sc_crest_reset(void);

/* ---- 临时场的实时源 -----------------------------------------------------
 * 一条 S 赛的比分不能靠重发整份 events.json 来刷新：那份文件是所有场次共用
 * 的，改它等于广播。所以每条临时场自带一个 feed 代号，端侧只拉它自己那份
 * 小 JSON，30 秒一次，互不影响。
 *
 * 回调拿到的是这个场次的原始 JSON（顶层数组，第一条就是它自己），app 层用
 * 同一套 sc_parse_extra 解析，rev 变大才替换。 */
typedef void (*sc_net_feed_fn)(const char *match_id, const char *json, size_t len);
void sc_net_set_feed_ingest(sc_net_feed_fn fn);

/* app 每次合并完 board 调一次。只有 feed 非空、且还在进行中的场次会被排队；
 * 已在排队的场次保留原来的计时，不会因为每帧同步而反复重置。 */
void sc_net_sync_feeds(const sc_match_t *list, int n);

#ifdef __cplusplus
}
#endif
#endif /* SCORE_NET_H */
