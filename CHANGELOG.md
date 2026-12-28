# Changelog

## Unreleased

## 1.1.14 — 2026-12-28

- **根治「USB 一坏就回不了 Vibe Mode、只能叫人按按键」的应用层结构性缺陷**：
  1. 删除 1.1.12 加入的 `iris_keepalive_task`（`iris_guard`）每 ~63 秒停 IRIS、关开 USB UTMI 总线时钟并硬复位 USB 寄存器的循环：实测它清不掉 S31 CPU-only 看门狗复位遗留的 HS USB DMA 状态，反而每 63 秒触发一次 Windows 重新枚举失败（`VID_0000&PID_0002` Code 43，`LastArrivalDate` 每分钟跳动一次）。恢复官方 1.1.6 的做法：启动时干净调用一次 `mosaico_iris_start()`，运行期绝不后台拆断 USB 总线。
  2. 新增局域网 Wi-Fi 切换生命线（`score_recovery_http.c` + 纯 C 鉴权 `score_recovery_auth.c`）：在固定 TCP **19789** 端口提供 `GET /health`（只读版本探测）与 `POST /vibe`（需 `X-SB-Token` 头，token 由本机 Wi-Fi STA MAC 确定性派生、常量时间比对；独立 `ctrl_port = ESP_HTTPD_DEF_CTRL_PORT + 7`、PSRAM 栈、3 个最大连接，不干扰 `board_prov_http`）。校验通过后严格按官方 `mosaico_iris.c` `enter_recovery_rpc` 的顺序执行 `esp_iris_mark_planned_restart()` → `mosaico_boot_request_recovery()`（先验证 `vibe_mode` 分区镜像并写 `sysmeta` 启动意图）→ 6144 内部 RAM 栈任务延时 1.5s 执行 `esp_restart()` 干净重启进 Vibe Mode（绝不使用 esptool `--after hard-reset` 看门狗硬复位）。
  3. 主机单测新增 `test_recovery_auth.c`（确定性、MAC 区分、大小写兼容、截断/超长/非 hex/NULL 拒绝）；`common_sources` 只加纯 C 的 `score_recovery_auth.c`，HTTP 服务文件放在 `firmware_sources` 仅编进固件。其余 1.1.13 修复（HTTP `Date` 响应头校时走字、6s 六灯全亮追逐、KICK OFF 横幅与白框常亮、`HH:MM 开赛`）原样保留。

## 1.1.13 — 2026-12-28

- 清理 `sync_clock_from_http` 内残留的旧 `esp_http_client_get_header` 复查（避免校时已成功仍打印 `HTTP Date clock sync failed` 误报）；新增 `test_pre_clock_and_kickoff_bitmap` 位图测试锁定表针分钟角度（0°/90°/270°）与黄色 `HH:MM` 开赛字渲染，主机 ctest 3/3 通过。

**根治 1.1.9–1.1.12 模拟时钟始终停在 12:00 的代码级根因，并把进球扩展板灯效改为清晰可见的 6 秒全场点亮追逐。**

- 时钟根因（模拟器联网实测复现 + IDF 6.2 源码核实）：自 1.1.9 起 `score_net.c` 的 `harvest_clock_from_client()` 与 `sync_clock_from_http()` 用 `esp_http_client_get_header(cli, "Date", ...)` 取响应 Date 头；而 IDF 6.2 `esp_http_client.c` 中该函数查的是 `client->request->headers`（**我方发出的请求头**，根本不含 `Date`），响应头在 `client->response->headers` 里且受 `CONFIG_ESP_HTTP_CLIENT_SAVE_RESPONSE_HEADERS` 裁剪。因此 `Date` 永远取不到、`time(NULL)` 停在 1970、`now_epoch()` 恒返回 0，表盘双针恒指 12:00（真机与模拟器皆然）。
- 时钟修法：提取纯函数 `score_net_parse_http_date()`（RFC-7231 IMF-fixdate → UTC epoch，主机/目标共用），新增 `HTTP_EVENT_ON_HEADER` 事件回调 `clock_http_event_handler`（大小写不敏感匹配响应 `Date`，不受上述 Kconfig 裁剪影响），在全部 4 个 `esp_http_client_config_t`（纯 HTTP 探测、`fetch_url` 比分/临时场轮询、`fetch_blob`、`crest_fetch`）上挂接，删除错误的 `get_header` 读取。校时后表针立即显示北京时间并随系统时钟走字。
- 扩展板灯效增强（`score_led.c`）：原进球追逐仅 1.5s 且前 200ms 后才 2 亮 4 暗（暗珠再除 3，叠加 96/255 限流后实测仅约 `RGB(24,11,2)`），伴随长音效时肉眼极易漏看。现改为 6s 窗口（在 8s 进球接管期内）：前 400ms 6 灯全量彩色满亮，随后追逐亮珠跑动、其余 4 灯保持完整主队琥珀/客队青色底色不再除 3；图案计算与 RMT 发送解耦，主机可直接断言每颗灯珠 RGB；新增 `sc_led_get_rgb` 诊断读回。
- 测试：新增 Date 解析精确 epoch 与非法串拒绝断言（`test_view.c`）、6 灯进球/追逐全亮与回落比分灯条断言（`test_led_clock.c`）；主机 `ctest` 3/3 通过。沿用 1.1.12 的 USB IRIS 挂载自愈与横幅常亮、未开赛 `HH:MM 开赛` 显示。

## 1.1.12 — 2026-12-28

**补齐 1.1.11 自愈盲区：USB 协议栈启动但未物理挂载（`tud_mounted()==false`，电脑端显示 `VID_0000` 描述符请求失败）时的 USB 控制器/PHY 硬复位自愈（不黑屏、不进深睡）。**

- 实测根因补充：1.1.11 上板后 `esp_iris_is_started()` 已为真，但 USB 仍被电脑识别为 `USB\VID_0000&PID_0002`（设备描述符请求失败）。即便后续重进官方未改动的 Vibe Mode Recovery 和干净 `system-update` 复位，`VID_0000` 依旧存在；电脑端删除故障节点、重启 USB 根集线器乃至 PCI xHCI 主控均无效，证实根因是 S31 单 DWC USB 控制器/HS DMA/PHY 在之前 ROM 下载模式看门狗硬复位后进入了只有数字域掉电才能清除的残留状态（官方 `esp_iris_transport_usb.c` 注释明确：“S31's pinned SDK resets CPUs without resetting the HS USB DMA engine”）。而 `esp_iris_is_started()` 只代表协议栈任务已启动，不能代表物理链路已挂载。
- 修法（`main.c` `iris_guard` 自愈，任务栈在 PSRAM）：
  1. `!esp_iris_is_started()`：每 10s 重试幂等的 `mosaico_iris_start()`；
  2. 已启动但 `tud_mounted()` 为假且持续约 60s：执行 `mosaico_iris_stop()` → `usb_utmi_ll_enable_bus_clock(false)` 关闭 USB OTG/UTMI 全部四路总线时钟并静置 1.5s → `usb_utmi_ll_enable_bus_clock(true)` 恢复时钟 → `usb_utmi_ll_reset_register()` 硬复位脉冲（AHB 总线、APB 总线、PHY 三路硬件复位线全走一遍）→ 50ms 后 `mosaico_iris_start()` 重新拉起并挂载。
  3. 若持续未挂载，每约 65 秒再做一次上述硬复位循环，直到物理挂载成功为止。**不使用 CPU 深度睡眠**：实测调 `esp_deep_sleep_start()` 会把 `sleep_cpu/sleep_modes/sleep_gpio` 整套约 13KB 的 IRAM 休眠汇编代码链进固件导致内部 RAM 静态预算超限（299,986 > 294,912），而硬复位只增加几十字节静态占用、且在纯充电场景下也不会黑屏重启。
- 同时收编 1.1.11 的 `net_task` 24 KB 栈迁 PSRAM（释放内部 RAM 给 TinyUSB DMA/IRIS）、1.1.10 的扩展板双路 6 灯点亮与限流、1.1.9 的 HTTPS `Date` 校时、1.1.8 的横幅常亮与不闪，以及未开赛 `HH:MM 开赛` 显示。

## 1.1.11 — 2026-12-27

**修复“比分盒跑起来后失去远程切 Vibe Mode 能力、每次推新版都要业主手动按按键”的应用层根因；完整收编 1.1.10 扩展板灯效与 1.1.9 时钟校准修复。**

- 根因（对照官方源码核实）：比分盒是官方规定的 USB-only IRIS 应用（官方基线 `verify_product_baseline.py` 强制 `CONFIG_ESP_IRIS_TRANSPORT_TCP=n`，故 Wi-Fi 下不能走 IRIS 切模式，插数据线走 USB IRIS 才是官方远程切换通道）。而 `main.c` 原先只在 `app_main` 末尾调用一次 `mosaico_iris_start()`，一旦当时因内部 RAM/DMA 内存被业务任务挤占导致 IRIS/TinyUSB 启动失败，只打一条日志便永久放弃：USB `0x4002` 会话和 `enter_recovery` RPC 从此不再上线，电脑插着线也发不出切 Vibe Mode 指令。同时 `score_net.c` 的 `net_task` 用普通 `xTaskCreate` 抢占 24 KB 内部 RAM 栈（旁边的 `crest_task` 早已放 PSRAM），加剧内部 DMA 内存紧张。
- 修法：①`main.c` 增加常驻 `iris_guard` 守护任务（栈放 PSRAM、15 秒巡检，利用官方 `mosaico_iris_start()` 线程安全且幂等特性），只要 `esp_iris_is_started()` 为假就自动重试拉起 IRIS，直到 USB 链路与 `enter_recovery` 就绪，绝不一次失败就放弃；②`net_task` 24 KB 栈改为 `xTaskCreateWithCaps(..., MALLOC_CAP_SPIRAM)` 并配套 `vTaskDeleteWithCaps(NULL)` 自退出，释放 24 KB 内部 RAM 给 TinyUSB DMA 与 IRIS 协议栈。
- 本版完整包含 1.1.10 的「双槽 GPIO15+GPIO38 扩展板 6 灯点亮与限流」、1.1.9 的「从比分 HTTPS 响应 `Date` 头校时」、1.1.8 的「横幅/白框去频闪」与「未开赛显示 `HH:MM 开赛`」。
- 恢复与刷入方式对齐官方 Vibe Mode Recovery 原则：通过官方 `system-update` 经 Vibe Mode（支持 Wi-Fi TCP 19772 IRIS）通道刷入，不再用 esptool 看门狗硬复位直写 `ota_0` 绕过启动契约（S31 看门狗复位会遗留 USB DMA 运行态导致 `VID_0000` 描述符失败）。

## 1.1.10 — 2026-12-27

**修复交互扩展板 6 颗灯进球/比分全灭（声音提醒正常、灯一颗不亮）；收编 1.1.9 时钟校准与不闪横幅修复。**

- 用户真机反馈：第二个进球时比分盒有声音提醒，但扩展板上的灯一个都没亮。根因：①`score_led.c` 把交互子板 WS2812 数据脚硬编码为左插槽 `GPIO15`，而 BSP 官方映射 `bsp_subboard_map_gpio(slot, GPIO15)` 在右插槽对应的是 `GPIO38`（`subboard.c` 镜像对表 `{GPIO_NUM_15, GPIO_NUM_38}`）——插右槽时信号全发去了左槽空脚，灯自然全黑；②原实现未按官方驱动做亮度限流，全亮冲击瞬间最高 255 通道值易拉低插槽 3.3V 电源轨引起灯珠欠压复位；③手写 `copy_encoder` 符号数组换成官方验证过的 `bytes_encoder`（GRB 字节流 + `msb_first` + 每次写完 60us 复位锁存延时，与 `mp_subboards_esp.c` 完全一致）。
- 修法：同时开两个 RMT TX 通道（左 `GPIO15`、右 `GPIO38`）同步下发相同的 6 灯 GRB 帧（用户把交互扩展板插左槽或右槽都能亮，无需手动选槽），`bytes_encoder` 10MHz 标准时序，亮度上限收敛至 `96/255`（约 37%，保护 `VCC_3V3` 轨不欠压又保证桌面清晰可见）；保留进球 1.5s 主队琥珀/客队青色追逐灯、红卡闪红、失点暗白闪，以及平时主 3 灯 + 客 3 灯的比分灯条（进几球亮几颗）。
- 本版完整包含 1.1.9 的「从比分 HTTPS 响应 `Date` 头校时修 12:00 死表盘」、1.1.8 的「KICK OFF 横幅与外框去频闪」和「未开赛场次右下显示 `HH:MM 开赛`」。
- 说明：1.1.9 虽编译通过并推 GitHub，但因板端 USB 设备描述符请求失败与 IRIS TCP 未监听，始终未能上板（1.1.8 上板后独立 HTTP 校时也未成功），直接由 1.1.10 取代上板验证；1.1.9 提交与标签保留作历史节点不回写。

## 1.1.9 — 2026-12-27

**修复 1.1.8 上板后模拟时钟仍停 12:00：改为直接从已成功拉取的比分 HTTPS 响应头 `Date` 校准系统时钟。**

- 真机实证：1.1.8 比分已能刷成直播态（考文垂 `0:1` 切尔西、`45' 上半场`），证明板上比分请求链路本身可用（ESP-IDF 当前配置未强制按系统时间拒绝证书 `notBefore`），但独立去连 `connect.rom.miui.com` / 百度 / QQ 的纯 HTTP 校时请求在本路由器网络下未成功，系统 `time(NULL)` 仍停在 1970，导致模拟时钟 `now_epoch()==0` 画 12:00 且轮询留在 10 分钟慢档。
- 修法：`score_net.c` 新增 `harvest_clock_from_client()`，在 `fetch_url` 每次 `esp_http_client_fetch_headers()` 之后若系统时间未校准，直接读取该响应自带的 `Date` 头（RFC-1123 转 UTC epoch 后 `settimeofday`），**零额外网络请求**，比分拉通即自动校准时钟；纯 HTTP 兜底探测超时由 8s 缩至 4s 防止长时间占用网络任务。
- 落地记录：1.1.9 增量编译与打包成功、主机 `ctest` 2/2 通过，但板端进入 USB 描述符失败 + IRIS 端口关闭的卡死态，1.1.9 未实际上板，由上文的 1.1.10 合并灯板修复后一起上板。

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
