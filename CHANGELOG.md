# Changelog

## Unreleased

## 1.1.4 — 2026-12-22

**每个事件有自己的反馈。** 之前红牌、点球、罚失都共用「进球」那套声光，语义是错的。

- 事件反馈分流（声音 / 震动 / 灯带三条线一起改）：
  - 进球、点球命中、乌龙：上行四音方波琶音（392/523/659/784 Hz）+ 强震 +
    按得分方队色跑马 1.5 s。
  - 红牌：两声 220 Hz 低音重击（带 55 Hz 抖动）+ 双击震动 + 整条灯带红色闪两次。
  - 点球罚失 / 被扑：下行三音（392→330→262 Hz，尾音拖长）+ 轻点震动 +
    单次暗白闪。
- 修复 `details` 解析缺陷：ESPN 把点球命中写成 `Penalty - Scored`，不含
  `Goal` 字样，旧代码只测 `Goal`，**所有罚进的点球都被整条丢弃**。
- 新增 `SC_EV_MISS` 事件与画面：灰色 `MISS` 标题 + 球门网 + 罚球者 +
  队徽 + 比分，不参与调色板闪烁（罚失不是庆祝）。
- 三套提示音全部预生成在 PSRAM，共约 40 KiB，不占静态内部 RAM。

## 1.1.3 — 2026-12-22

- 版本号三处统一到固件描述符（`CMakeLists.txt` / `product.json` / 打包脚本），
  之前只有 bundle 标签写了新版本，bin 内仍是 1.1.0。
- 屏保位移改为 `clamp` 填黑，不再 `wrap` 把文字切成两半；幅度收到 72 px
  （内容最宽 336 px，`(480-336)/2` 是物理上限）。

## 1.1.2 — 2026-12-22

- 双场、三场改成**独立列表版式**（`row_board`），不再把单场卡缩小塞进去：
  固定列 `ROW_COL_L/ROW_COL_R/ROW_COL_CREST`，比分按 `g5_width("0:0",2)`
  定宽居中，徽章压在 60 px 圆底盘上，左右钳在同一对竖线。
- 五个联赛标志改为真机取色（从足记 APP 七个 Tab 采样底色，主题底色 + alpha
  填白生成 44×44 RGB565），不再手绘、不再铺灰卡。
- 新增夜间屏保面 `face_night`：纯黑底，只留队徽、队名、比分与状态，
  舍去背景、草带与联赛标签。

## 1.1.1 — 2026-12-22

修复 ESP-Mosaico 社区实机审核复现的崩溃。

- `score_net` 任务栈 **8 KiB → 24 KiB**。审核报告：该任务在拉取并处理 ESPN
  比分 JSON 时发生 Stack protection fault，崩溃时栈指针已越出栈底，连续失败
  后设备跳回 Vibe Mode。日志显示任务栈约 8184 字节。
- `score_crest` 任务栈 **6 KiB → 12 KiB**，与队徽下载同一调用深度对齐。
- 大缓冲区确认不占任务栈：192 KiB 抓取缓冲与 5.4 KiB 徽章缓冲走
  `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`。
- 构建链修正：手工打包时 `ar rc` 曾写入 `C:\sb-build\libmain.a`，而链接脚本
  读取 `esp-idf/main/libmain.a`，导致源码修改未进入固件。现已改为写入正确的
  归档路径，并用 `objdump` 反汇编核实 `xTaskCreate` 的栈参数已生效。

## 1.1.0 — 2026-12-21

- 整套画面改为 **8-bit 红白机风**：4px 网格（120×120 逻辑格）、点阵 5×7 拉丁
  字与内置 16×16 宋体点阵汉字，全部硬边，调色板压到 ≤0xE8 无纯白。
- 队徽恢复**真徽章**并按块取平均色降采样（单场 20 格 / 双场 14 / 三卡 13 /
  待机阵 16）。删掉旧的「亮度归一 + 4 档量化」，那一步把颜色压成明度，
  队徽糊成马赛克。
- 关键事件画面：进球（球门 + 网 + 门将 + 球）、点球（门将站在门线、球在点球点）、
  红牌（白边红卡被手举着）。事件来自 ESPN scoreboard 的 `details`，
  点球 / 红牌 / 乌龙都能实时取到。
- 三场同开：三卡紧凑布局，右侧窄槽放分钟，进行中闪绿点；八队最多四场，
  四场以上三卡窗口每 4 秒滚动。
- 新增 `score_led.c`：扩展板 6 颗 WS2812 走 RMT（GPIO15，10 MHz），
  「灯就是比分」——左 3 颗主队进球数（琥珀）、右 3 颗客队（青蓝），
  进球时按进球方颜色跑马灯 1.5 秒。
- 进球音效改成**四音上行方波琶音**（392/523/659/784 Hz），8-bit 幅度阶梯。

- 队徽改为**按 ESPN team id 全量导出**（`a.espncdn.com`，229 队 0 失败），
  设备侧走 PSRAM 16 槽 LRU 缓存 + 独立低优先级下载任务，退出应用释放；
  host 预览读本地 `dist/crest`。删除内置 241 KB 队徽头（与「全有或全无」要求冲突）。
- 队徽导出加**高光压制**：任何分量 >232 按最大分量归一，成品最亮落在 #E8EEF6，
  不再出现 0xFFFF 纯白（AMOLED 防烧屏铁律，`assert(white == 0)` 恢复通过）。
- 绘制端加 **chroma-key**：队徽 raw 的方底（0x05070A）不落点，
  在卡片/圆盘等浅底上不再出现方块。
- 单场布局重做：徽 64px + 队名成组，两侧共用同一左基准线；IDLE 8 徽网格
  收进圆屏弦内（56→54px，4×2）；双场改为**一队一行、比分右对齐**的记分牌样式，
  中文队名不再被 84px 窄槽截断。
- 进球态加进球方队徽（88px），「进球！」回到 HERO 字号，比分降为 DIGIT。
- host 预览字体改为挂**设备同源 `font.bin`（GFB1，6652 字）**：
  原先挂 OTF 时 `mosaico_cfont_attach_ttf` 返回 0，中文全变 `?`；
  现在预览与真机同一份字库，`SCORE_GFB` 可覆盖路径。
- 新增 `publish.ps1`：对外更新通道（出包 → sha256 → `dist/app` → CF Pages →
  `version.json` + `versions.json`），`-Check` 比对本地与线上版本。
- 数据出口搬离 COS：静态资源（226 队徽 + 168 天赛程，395 文件 / 2.9 MB）上线
  Cloudflare Pages `score-box-data.pages.dev`，账号实测为纯免费（付费订阅 0），
  静态请求与带宽不限量、无内测码要求；境内直连实测 200。
- 记录直调部署 API 的 manifest 约束（`/` 前缀 + 32 位 MD5）与 zip 路径不一致会导致
  GET 500 的坑，统一改走 `wrangler pages deploy`。
- 核定死路：GitHub raw 境内超时、Gitee 423、CNB raw 404、EdgeOne Pages zone 无权限。

## 1.0.0 — 2026-12-20

- Initialized the product from the Mosaico IDEA SDK scaffold revision 5.
- Added the retained esp-mosaico-utils Recovery, ESP-Iris USB control and
  recovery-assisted OTA for normal firmware running from `ota_0`.
- Added health-gated application acceptance.
- Added the baseline-owned isolated firmware release gate and same-commit
  product-version rules for every baseline gitlink or scaffold upgrade.
- Restricted product release metadata to stable `X.Y.Z` versions without
  leading zeros, prerelease suffixes or build metadata.
- Routed routine status, logs and application OTA through ESP-Iris Gateway,
  with `mosaico.py iris system-update` for layout and resource changes.
