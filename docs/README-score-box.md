# 比分盒 Score Box · Mosaico Pocket 实时比分屏

一个独立产品（IDEA），只做一件事：**你运行它的时候**，它盯着 8 支球队的实时比分；有进球就震动 + 响一声；ESPN 判比赛结束就停止该场。退出产品即停止轮询，不跑后台。

## 监控范围（8 队）

| 联赛 | 球队 | ESPN id |
| --- | --- | --- |
| 西甲 esp.1 | 皇马 RMA | 86 |
| 西甲 esp.1 | 巴萨 BAR | 83 |
| 法甲 fra.1 | 巴黎 PSG | 160 |
| 德甲 ger.1 | 拜仁 MUN | 132 |
| 英超 eng.1 | 曼城 MNC | 382 |
| 英超 eng.1 | 切尔西 CHE | 363 |
| 英超 eng.1 | 阿森纳 ARS | 359 |
| 英超 eng.1 | 利物浦 LIV | 364 |

外加欧冠 `uefa.champions` 一起扫（同 8 队按 id 过滤，避免撞名，例如法甲 Paris FC id 6851 不会被误算）。

数据源：`https://site.api.espn.com/apis/site/v2/sports/soccer/{eng.1|esp.1|ger.1|fra.1|uefa.champions}/scoreboard`，只取 `state=in` 与当天 `post`，字段来自 `events[].competitions[].competitors[].{homeAway,score,team{id,abbreviation}}` 与 `status.type`。

## 轮询节奏

- 该联赛有 live 比赛：30 秒一次
- 全部未开赛/已结束：10 分钟一次（省电，也省得你半夜被无意义的请求吵）
- 请求失败：120 秒后重试
- 5 个联赛各自独立计时，互不阻塞
- 只在 `on_start()` 起网络任务，`on_stop()` 停（最多等 5 秒让它自行退出）

## 界面（480×480 圆屏）

- 单场卡片：联赛标签 / 比分 / 双方缩写 + 全名 / 状态（`63'`、`HT`、`FT`、或开赛本地时间）
- 每页 3 场，`LIVE → 未开赛 → 已结束` 排序，live 按分钟降序
- 无比赛时：`NO MATCH TODAY` + 8 队宫格，证明它盯着的是哪 8 支
- 页脚：`1/1` 之类页码，右侧操作提示

## 防烧屏（这是重点）

屏幕长时间固定画面会留残影，所以做了四段式守护 + 整像素位移：

| 段位 | 触发 | 画面 | 位移周期 / 振幅 |
| --- | --- | --- | --- |
| NORMAL | 刚运行 / 有操作 / 有进球 | 完整界面，全亮度 | 1 s / 3 px |
| DIM | 静置 60 s | 整幅压暗（dim 96） | 1.5 s / 6 px |
| SAVER | 静置 180 s | 只留大比分 + 联赛 + 队名 + 分钟，dim 120 | 2 s / 10 px |
| DEEP | 静置 600 s | 近黑底 + 一个 3 px 漂移点（dim 216） | 3 s / 14 px |

另外：

- 位移用 16 点闭环偏移表，不是简单来回抖动，避免自己造出规律性残影
- 每 300 秒做一次全屏 wash（先渲黑一帧再重绘），清残留电荷
- 全局不用纯白，正文用 `#E4EAF2`，最大面积接近黑；单测断言 NORMAL 帧纯白像素数为 0
- 任何点击、任何进球都会把屏幕立刻拉回 NORMAL 并清零偏移

## 提醒

- 进球：`mosaico_rt_haptic(MOSAICO_HAPTIC_ALERT)` 震一下 + 400 ms 双音上行提示音（16 kHz 单声道，走系统提示音通道，可压在语音通道上）
- 顶部 4 秒 `GOAL RMA 1-3` 横幅
- 比分差按 `(home+away)` 总数与上一次快照比较，ESPN 改判回退也按降序处理，不重复报警

## 交互

- 多页：点一下翻下一页（页尾循环）
- 只有 1 页：点一下 = 立刻手动刷新，顶部显示 `REFRESHING` 4 秒

## 构建

主机侧（逻辑 + 渲染单测，含 6 张 480×480 预览帧）：

```
cmake -S tests/sim -B build-sim -G Ninja -DCMAKE_BUILD_TYPE=Debug ^
  -DMOSAICO_IDEA_SDK_ROOT=<sdk> -DCMAKE_C_COMPILER=<mingw gcc> ^
  -DZLIB_ROOT=<mingw root> -DMOSAICO_HOST_ENABLE_FREETYPE=OFF
cmake --build build-sim
ctest --test-dir build-sim --output-on-failure
```

固件侧（只 build，不 flash）：

```
idf.py -B build-fw -DIDF_TARGET=esp32s31 ^
  -DMOSAICO_IDEA_SDK_ROOT=<sdk> -DMOSAICO_DEVELOPMENT_EXTERNAL_SDK=ON ^
  -DMOSAICO_DEVELOPMENT_EXTERNAL_BSP=ON -DMOSAICO_REQUIRE_BUNDLED_BSP=OFF ^
  -DMOSAICO_ALLOW_UNVERIFIED_BSP=ON -DMOSAICO_BSP_ROOT=<bsp> build
```

装机只走 `python mosaico.py iris system-update`。**禁止 `idf.py flash`**：会写穿 Recovery 分区。

## 更新通道（一条命令）

两条路，各管一段：`update.ps1` 管**装到自己这台设备**，`publish.ps1` 管**让别人能拿到新版**。

### 对外发布（他人下载/更新）

`publish.ps1` 把「出包 → 算 sha256 → 汇到 `dist/app` → 推 Cloudflare Pages → 写 `version.json`」串成一条：

```
.\publish.ps1             # 出包 + 发布 + 更新 version.json（默认）
.\publish.ps1 -NoPack     # 复用现有 .irisfw，只重新发布
.\publish.ps1 -Check      # 只比对本地版本与线上版本，不上传
.\publish.ps1 -SkipUpload # 只备到 dist\app，不推 CF
```

发布后的地址（`https://score-box-data.pages.dev`，0 流量费）：

| 用途 | 地址 |
|---|---|
| 版本清单 | `/app/version.json`（version / bytes / sha256 / url / released） |
| 固定包名（永远指向最新） | `/app/score-box-latest.irisfw` |
| 带版本号（可回滚） | `/app/score-box-<version>.irisfw` |
| 历史版本 | `/app/versions.json`（最近 12 条） |

版本号取自 `product.json` 的 `product.version`；升版本只改这一个字段，再跑一次 `.\publish.ps1`。
校验下载包完整性用 `version.json` 里的 `sha256`（不是 COS，也不走任何计费出口）。

### 装到自己设备

`update.ps1` 把「编译 → 出 `.irisfw` 更新包 → 经 ESP-Iris 安装」串成一条：

```
.\update.ps1             # 编译 + 出包 + 装到在线设备
.\update.ps1 -PackOnly   # 只出包：build-fw\mosaico_score_box-system-update.irisfw
.\update.ps1 -NoBuild    # 复用现有产物直接装
.\update.ps1 -Status     # 版本 / 产物 / 设备可见性
```

- 更新包由 `prepare_system_update.py` + `esp_iris.py bundle build` 生成（与 CMake `system-update-bundle` 目标等价，但不经过慢速 ldgen），内含 partition-table、应用 BIN、model/font 资源分区与 `manifest.json`（每组件带 sha256），安装端逐项校验，比 `app-update`（仅代码）更适合新项目。
- 安装入口必须是 **SDK 的 `mosaico.py`**（`sdk-upstream/mosaico-idea-sdk-main/mosaico.py`）。工作区根那个同名脚本没有 `ESPTOOLPY_FLASHMODE_DIO → QIO` 的兼容补丁，会误报 "Application violates the Mosaico firmware contract"。
- 本工程构建目录是 `build-fw/`，而 CLI 只认 `project/build`；已在产品根建了目录联接 `build → build-fw`（`mklink /J`），因此可直接 `--project products\score-box --skip-build` 走正统通道。不要删这个联接。
- CMake 侧需要 `-DESP_IRIS_PYTHON=<ESP-Iris 宿主 venv python>` 才会真正构建 bundle；本机已固定在 `build-fw` 缓存里（`%LOCALAPPDATA%\esp-mosaico\runtimes\esp-iris\<hash>\py3.13\Scripts\python.exe`），缺它时该 target 只打印 "ESP-Iris host environment unavailable" 并失败。
- 无网/远程场景：把 `.irisfw` 文件本身作为「更新包」传出（丢进对话附件或局域网共享），到具备 ESP-Iris 的机器上 `system-update --bundle` 即可，无需重编。

### v1.0.0 实测证据

| 项 | 值 |
|---|---|
| 更新包 | 3,886,421 B，sha256 `880EE34D8A6F7B3B8935FF40F54F87479B6AA497B576325169C3A0BBEF4F1ABD` |
| 包内 application | 5,104,272 B，sha256 `ee0f34291801dba109412a437881595b8f2858d12f0eff5c8579ad1d24b935e1` = `mosaico_score_box.bin` |
| 布局指纹 | `target_layout_sha256 = fa6e172ed46e14dc1468b26e9edbbe6a0bb7dd9e73bb8d93ed99530c3d9d6a15`（即分区表哈希） |
| 布局来源 | 与 `products/mini-box/partitions.csv` 完全同源（md5 `5629EA9C9E3B3F3B168CC841E8492F6C`） |
| target | chip_id 32 / flash 16 MB，ota_0@0x210000、model@0x910000、font@0x970000 |
| 完整检视 | `docs/system-update-1.0.0.inspect.json` |

设备侧状态：`192.168.31.198:19772` 探测不通、`iris list` 两个已配对端点均 `offline`，装机步骤待设备上电后执行 `.\update.ps1`。

## 数据出口（Cloudflare Pages · 0 流量费）

上社区领编号后他人会下载安装包，COS 流量费不由本项目承担，因此**全部静态资源已搬离 COS**。

资格与账号（2026-12-21 用台账 Token 直调 API 实测，非文档推断）：

| 项 | 实测值 |
| --- | --- |
| 账号 | `17313688@qq.com's Account`，`type=standard` |
| 付费订阅 | **0 个**（纯免费账号） |
| Pages 权限 | 有：`pages/projects` 可建可部署 |
| 内测码 | **不需要**，项目从零直建 |

出口与实测（395 文件 / 2,931,075 B = 226 队徽 + 168 天赛程）：

```
https://score-box-data.pages.dev/crest/index.json        200  4,264 B
https://score-box-data.pages.dev/crest/real-madrid.raw   200  5,408 B
https://score-box-data.pages.dev/day/20261221.json       200  5,931 B
```

部署命令（**必须走 wrangler**，不要手搓 multipart manifest）：

```powershell
$env:CLOUDFLARE_API_TOKEN = "<Account·Pages:Edit token>"
$env:CLOUDFLARE_ACCOUNT_ID = "3e03b4584c4cd7a87adc1b1c23a96f3c"
npx --yes wrangler@latest pages deploy dist --project-name score-box-data --branch main --commit-dirty=true
```

踩过的坑（省下次时间）：直调 `POST .../deployments` 时 manifest 要求「`/` 开头路径 + 32 位小写 MD5 值」；即便校验通过，若 zip 内条目路径不带前导斜杠，会出现**文件登记成功但 GET 返回 500**（manifest 与 blob 对不上）。wrangler 内部自洽，7.5 秒推完 395 文件。

已探明的死路（勿重试）：

| 通道 | 实测结果 |
| --- | --- |
| GitHub raw | 境内请求超时 |
| Gitee | 仓库 blocked，423 Locked |
| CNB raw | 404 |
| EdgeOne **Pages** zone | 主账号 API `UnauthorizedOperation` |
| EdgeOne 主域（bxgj2030.top 三站 online、免费版） | 可用但源站仍是 COS，有回源费，本产品不用 |

设备侧：`main/score_net.c` 的队徽 / 赛程 base URL 指向 `https://score-box-data.pages.dev`。

## 已知限制

- ESPN 默认按美东"当天"返回，北京凌晨开球的场次可能落在相邻日期窗口（当前未加 `?dates=` 前后补偿）
- 分区表仍是单 `main_app(ota_0)`，没有 OTA 备份槽（继承自脚手架，未改分区表）
- 语音/按键未申请所有权，只在产品内响应 tap
