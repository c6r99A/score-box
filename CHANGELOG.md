# Changelog

## Unreleased

## 1.1.9 — 2026-12-27

**修复 1.1.8 上板后模拟时钟仍停 12:00：改为直接从已成功拉取的比分 HTTPS 响应头 `Date` 校准系统时钟。**

- 真机实证：1.1.8 比分已能刷成直播态（考文垂 `0:1` 切尔西、`45' 上半场`），证明板上比分请求链路本身可用（ESP-IDF 当前配置未强制按系统时间拒绝证书 `notBefore`），但独立去连 `connect.rom.miui.com` / 百度 / QQ 的纯 HTTP 校时请求在本路由器网络下未成功，系统 `time(NULL)` 仍停在 1970，导致模拟时钟 `now_epoch()==0` 画 12:00 且轮询留在 10 分钟慢档。
- 修法：`score_net.c` 新增 `harvest_clock_from_client()`，在 `fetch_url` 每次 `esp_http_client_fetch_headers()` 之后若系统时间未校准，直接读取该响应自带的 `Date` 头（RFC-1123 转 UTC epoch 后 `settimeofday`），**零额外网络请求**，比分拉通即自动校准时钟；纯 HTTP 兜底探测超时由 8s 缩至 4s 防止长时间占用网络任务。
- 本版固件通过 `esptool` 底层串口下载通道写入 `ota_0`（`0x210000`）并写 `otadata`（`0x9000`）指定启动 `ota_0`，绕开板端已卡死的 IRIS 后台服务握手。

## 1.1.8 — 2026-12-27

**取消单场事件横幅与外圈灯框的 380ms 黑白频闪，改为常亮状态灯，消除近距离观看眼疲劳。**

- 用户实拍反馈 `KICK OFF` 顶部白框与外圈白边持续闪烁、看着眼睛疼。根因：`score8_board.c` 的 `event_banner()` 原本内置 `(now_ms / 380) & 1` 的亮灭切换，横幅整块（480×18）与外圈 2px 灯环（四角四条）每 380ms 在 `#E8EEF6` 高亮白与 `#101418` 近黑之间反转（合计上万像素），1.1.7 把该相位接入 `frame_signature` 后它从“平时被节流冻住”变成常态连续频闪（周期 760ms，约 1.3 次/秒）。
- 修法不是简单调慢频率（大面积亮块慢闪同样累眼），而是**彻底取消横幅与四周灯框的时间闪烁**：`KICK OFF` / `FULL TIME` / `HALF TIME` 等事件横幅恒为常亮灯色底 + 深色字，外圈 2px 灯环恒为常亮灯色；真正的瞬时事件提醒交由进球 8 秒动画、震动、音效和板载灯带承担（符合工业 HMI“常态常亮、闪烁仅限瞬时报警”规范与 WCAG 舒适性原则）。
- `frame_signature` 移除 `vis==1` 的 380ms 横幅相位项；顺带把 `row_board` LIVE 小绿点（2×2 像素点，500ms）相位条件收紧到实际绘制它的 `vis==2 || vis==3` 场景（原先 `vis==1` 单场无此点也被多余触发重绘）。
- 回归测试 `test_app_time_driven_redraw` 改为断言：单场 `KICK OFF` 在非分钟边界、无网络 ingest 的 5.8 秒窗口内帧缓冲像素变化次数**严格为 0**（旧断言要求 ≥6 次闪烁变化）。
- **修复开球时间已过仍卡 `KICK OFF 0:0 未开赛` 且模拟时钟死停 12:00 的时钟源故障（业主 22:02 实拍反馈，考文垂 22:00 开球到 22:05 仍未开赛）**：
  - 根因链：SDK 默认 SNTP 只连单一 `ntp.aliyun.com`（UDP 123），在本网络未同步成功 → 系统 `time(NULL)` 停在 1970；同时 `mosaico_board_clock_snapshot()` 在 `board_clock_init` 未置 `s_initialized` 时也直接返回 false，导致 `now_epoch()` 恒返回 0（真机时钟针恒指 12:00、`soon` 窗口失效、`kickoff_is_near()` 恒 false → 轮询不进入 60 秒临近档而留在 10 分钟档）；更致命的是 `time(NULL)` 为 1970 时 HTTPS 证书有效期（`notBefore` 2026）校验失败，形成「UDP NTP 不通 → 时钟 1970 → HTTPS 被拒 → 一直画旧缓存比分」闭环。
  - 修法：①`score_net.c` 新增纯 HTTP `Date` 响应头校时（首选 `http://connect.rom.miui.com/generate_204` 204 直连，备选百度/QQ，无需 TLS 证书时间，RFC-1123 解析后 `settimeofday`），`net_task` 在线且 `time(NULL)` 未达现代 epoch 时先校时（失败每 60s 重试），并把 `link_online()` 检查移到清除 `s_refresh` 之前防止离线吞掉手动刷新；②`score_app.c` 的 `now_epoch()` / `tz_offset_sec()` 改为直接读 `time(NULL)` 与 `localtime_r`/`gmtime_r`（时区 `CST-8` 兜底 +8h），不再依赖 `mosaico_board_clock_snapshot` 的初始化状态。
- **未开赛单场大屏直接显示几点开赛（业主同日拍板）**：原单场 `sc8_board_face` 下半区右侧对未开赛场次只画 `--'` + `未开赛`，用户看不出几点开球；现改为当 `start_epoch > 0` 且未进入 30 分钟临场窗口（临场窗口中间大字本就显示开球时刻）时，在右下信息位列按用户本地时区直接显示 `HH:MM` + `开赛`（与多场卡片 `state_line` 的时区换算一致）；`start_epoch` 缺失时才回退 `--'` / `未开赛`。

## 1.1.7 — 2026-12-27

**修屏保黑到像关机、进球动画被冻结不播、表盘分针与闪烁停更；平滑漂移并保证屏保像素零裁切。**

- 帧脏签名（`frame_signature`）纳入时间相位：进球 8 秒接管每帧（200ms tick）重绘（修复前 8 秒只画第 0 帧静态画面）；NORMAL/DIM 下表盘分针跨分钟刷新、单场横幅 380ms 闪烁与双/三场 LIVE 灯 500ms 闪烁按节拍重绘，不再等网络 `updated_ms` 变化才动。
- 屏保自动阶梯取消 DEEP：无操作 60s 进 DIM（看板调暗不漂移）、180s 进 SAVER 夜面，之后一直保持 SAVER，不再因 10 分钟空闲掉到“纯黑底一颗 4×4 暗点”的假黑屏状态。`SC_GUARD_DEEP` 枚举与渲染保留兼容但不被自动进入。
- SAVER 轨道改为 32 格正弦表定点线性插值的连续 Lissajous 曲线（周期 233s / 307s），从 `(0,0)` 起振，200ms 帧间隔单步位移不超过 1px（原表索引跳步最大 14px）。
- `content_bounds()` 改为逐像素精确包围盒：SAVER 夜面任意偏移夹紧后亮像素数严格守恒（实测 3,721 组偏移 0 丢失，`x` 最大 478，不再擦边丢 8px）。
- 删除从未真正显示的 60 秒 wash 黑帧逻辑（异步 invalidate 在同一 tick 内被下一帧覆盖）及死接口 `sc_guard_take_wash`；`sc_guard_shift_period_ms` 改为真实轨道周期并接入轨道计算；修正 DIM 首注释、busy 注释、SAVER 换页注释、fallback 分支一致性。
- 测试：新增 `test_app_time_driven_redraw` 端到端回归（时钟跨分钟无 ingest 也刷新、横幅 380ms 闪烁、进球动画 4.6s ≥15 次不同帧重绘、超时保持 SAVER 且亮像素充足），`test_parse`/`test_view` 增加平滑轨道与精确零丢失断言；主机 `ctest` 2/2 通过。
- 修复系统级自动熄屏在比分盒底下触发导致的真黑屏与帧冻结：`idle_sleep_policy` 由 `IDLE_SLEEP_NEVER` 改为 `IDLE_SLEEP_DISABLED`（原写法只清默认超时，仍会被持久化的用户 `idle_sleep_minutes` 覆盖；系统熄屏后物理面板黑屏、`on_frame` 暂停，但截图仍可能抓到缓存亮板）。同时处理 `MOSAICO_PRODUCT_EVENT_POWER` 标脏重绘。
- 修复 NTP 未完成同步时表盘停在 12:00：`now_epoch()` / `tz_offset_sec()` 在 `unix_time >= 1700000000`（现代有效时间戳）时即采用系统 epoch，不再强绑 `snap.synchronized`（NTP UDP 123 被网络拦截但 HTTPS 比分已拉通时，`time(NULL)` 经证书有效期校验已是正确时间）。
- 本地开发版持久化与真机终验：保存后核验到 Vibe Mode 新建了不同本地卡 ID（最终有效卡 `d1bb1b`），已按详情页 ID 像素比对清除过时的同名开发卡 `d334fa`（不动 `mini_box` 等其他项目卡与商店卡）。独立 C 验收在 1.1.7 上全部通过：3 小时空闲上限锁 SAVER、SAVER 1h 单步最大 1px 且 1h 真实渲染 0 丢像素（最小留边 1px）、时钟无 ingest 跨分钟刷新、双行 LIVE 6s 12 次帧变化、进球 6.6s 34 次重绘 35 种不同帧、11m40s 空闲仍为完整夜面（10,896 亮像素而非 16px 单点）。真机切到其他应用再回「我的 IDEA」运行本地开发卡，回读仍为 `1.1.7` / `normal` / `crash_count=0`。

## 1.1.6 — 2026-12-25

**修非内嵌像素队徽拉取失败（如赫尔城 vs 利物浦只见利物浦徽）。只修下载可靠性，不改像素图标资产与像素格式。**

- 像素队徽仍只来自 `score-box-data.pages.dev/crest/<id>.raw`（52×52 RGB565，229 枚像素成品库），不加任何外部 PNG 原图缩放兜底。
- `score_crest` 栈由 12 KB 内部 RAM 改为 24 KB PSRAM（`xTaskCreateWithCaps(..., MALLOC_CAP_SPIRAM)`，自删除配 `vTaskDeleteWithCaps`），不与 `score_net` 抢内部 RAM 余量。
- `sc_net_start` 检查队徽任务创建返回值，并在任务缺失时允许后续调用补建；创建失败打 `ESP_LOGE`。
- `.raw` 拉取失败打可见 `ESP_LOGW`（含 open 错误码 / HTTP 状态 / 短读字节数），成功打 `ESP_LOGI`；失败队徽 20 秒退避冷却，不再被渲染循环每 400 ms 反复重排。

## 1.1.5 — 2026-12-23

**临时赛事（S 赛）能接了，不占常驻清单。**

- 新增临时工单通道：轮询 `https://bxgj2030.top/extra/events.json`，与五个常驻联赛
  独立计时、独立退避，`SC_LEAGUE_COUNT` / `k_urls` / `k_league_tags` 一个字没动。
- 临时场次排在看板最前，用 `SC_EXTRA_LEAGUE_IDX`（=5）标记，只做数据比较不进数组索引。
- `expires` 过期条目解析阶段直接丢弃；线上把文件改成 `[]` 即整体退出，联赛场次不受影响。
- 临时场次不过八大队过滤（`trim_relevant`），因为告别赛这类对阵本来就不在八大之列。
- 提交方给什么显示什么：`detail` 文案（如 `67'`）原样上屏，端侧不解释任何运动规则。
- 新增 host 单测 `test_parse_extra` / `test_board_extra`（含过期丢弃、临时层排最前、
  清空后联赛保留），`tests/sim/fixtures/extra_events.json` 为样例。
- **8-bit 字库从 216 个字形扩到 GB2312 全字集（6773 个）**：以前字库只收源码里出现的字，
  片库 187 个队名汉字里缺 139 个，临时赛事换个队名首字就直接变空白（真机上「赫尔城」
  显示成「尔城」）。`tools/gen_cn8.py` 现在按 GB2312 全覆盖生成，16px / 12px 两档，
  零空字形。
- 夜面（屏保）队名改 12 字格并按左右半屏夹紧，两行三字名（赫尔城 / 利物浦）不再顶到
  玻璃边缘；超过可用宽度的名字尾部截断，不会写到对手那一栏。
- 漂移改成"先量内容再定位移"：`content_bounds()` 采样求实际点亮范围，把 dx/dy 夹到
  范围内，永远不切字。DIM 面（整幅看板）不再漂移 —— 它是满幅构图，动一下必然被切。
- **看板全屏化**：进板子时 `mosaico_rt_set_status_bar_visible(false)`，退出时还原。系统状态栏 48 px 不透明，压在构图最上面，把机顶顶棚和 `KICK OFF` 横条切掉一半；隐藏后顶棚、灯带、立看台、球门网都完整。
- 新增回归断言：DIM 全程 dx=dy=0；SAVER 在大位移下点亮的像素总量不变（夹紧而非裁掉）；
  三字队名夜面左右各留 ≥2 px。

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
