# 比分盒 · 8-bit Football Scoreboard

![release](https://img.shields.io/github/v/release/c6r99A/score-box?label=release)
![license](https://img.shields.io/github/license/c6r99A/score-box)

给 [ESP-Mosaico Pocket](https://mosaico.ai) 做的 8-bit 足球比分桌面摆件。
480×480 AMOLED，直连 ESPN 公开记分牌，只盯八支球队。

![比分盒](docs/screenshots/board.png)

## 它是什么

一块放在桌上的比分屏。开机联网后自动拉当前比赛，用红白机味道的像素画面显示队徽、
中文队名、大号比分和比赛分钟。没有菜单、没有 App、不用手机。

```
┌──────────────────────────────┐
│  队徽   1 : 3   队徽          │  ← 记分牌：橙顶条 + 深色比分窗
│         71' 下半场            │
├──────────────────────────────┤
│   草皮条纹 · 中线 · 中圈       │  ← 球场：十名球员 + 浮动球
│   白色球门 · 场边广告带        │
└──────────────────────────────┘
```

## 硬件

| 项 | 值 |
|---|---|
| 主板 | ESP-Mosaico Pocket（ESP32-S31，16MB Flash） |
| 屏幕 | 480×480 AMOLED，四角大圆角 |
| 内存 | 内置 PSRAM，抓取缓冲、队徽槽、事件 PCM 都走 PSRAM |
| 扩展 | Module-Interaction（6 颗 WS2812 + 马达），接上才有灯带与震动 |

## 功能

- **8-bit 硬边画风**：2px 逻辑网格，调色板压暗、无纯白，AMOLED 防烧屏
- **实时比分**：ESPN 公开端点，三十秒级刷新，无需 API key；无数据时显示"没有比赛 / 等待开赛"
- **只盯八支球队**：皇马、巴萨、巴黎、拜仁、曼城、切尔西、阿森纳、利物浦，覆盖英超 / 西甲 / 德甲 / 法甲 / 欧冠
- **多场自适应**：一场整屏球场，两场上下各半，三场一完整 + 两条横卡，四场以上 2×2 转播墙分页轮播
- **真队徽**：按 ESPN team id 内嵌 RGB565 位图，绘制端 chroma-key 去方底，不依赖网络图片
- **中文队名**：内置点阵汉字，不占字体分区
- **四类事件分流**：进球 / 点球罚进 / 红牌 / 罚失，画面、音效、震动、灯效各不相同
- **黑底屏保**：李萨如轨迹环行 + 每分钟全黑洗屏

## 事件反馈

四种事件不是同一套动画换个标题，是分开处理的：

| 事件 | 画面 | 声音 | 震动 | 灯带 |
|---|---|---|---|---|
| 进球 | 全屏 `GOAL` + 球门破网 | 四音上行琶音，约 0.6 s | 短震一次 | 队色爆闪 + 跑马灯 |
| 点球（罚进） | 全屏 `PENALTY` | 同进球音 | 短震一次 | 同进球灯效 |
| 红牌 | 全屏 `RED` + 被罚球队名 | 下行双音，比进球低沉 | 双震 | 整条灯带红闪 900 ms |
| 罚失 | 全屏 `MISS` + 球网构图，暗色调 | 单音下滑 | 轻点一下 | 单次暗白三段衰减 500 ms |

音效是开机时在 PSRAM 预生成 PCM，触发零延迟，不受音频通道忙闲影响。
事件播完自动回到比分画面，不需要任何操作。

<p align="center">
  <img src="docs/screenshots/goal.png" width="240" alt="进球画面">
  <img src="docs/screenshots/saver.png" width="240" alt="屏保">
</p>

## 屏保

AMOLED 最怕静止画面。无赛或比赛结束后，设备切到夜间屏保：

- 底色纯黑，只留少量信息（比分 + 队徽 + 队名，或"没有比赛 / 等待开赛"）
- 整幅内容按李萨如轨迹在屏内缓慢环行：两轴周期 233 s / 307 s，互质，不会长期压同一片像素
- 位移幅度 72 px，边缘裁切填黑，不拉伸、不露黑边
- 每分钟插一帧全黑洗屏，加上整屏压暗

屏保期间收到进球等事件，立刻退屏保、回全亮画面，声音震动灯一起上。

## 安装

从 [Releases](https://github.com/c6r99A/score-box/releases) 下载对应 `.irisfw`，设备进入 Vibe Mode 后：

```
python mosaico.py iris app-update --project products/score-box --skip-build
```

装既有 Idea 一律走 `app-update`（它会同步更新 Ideas 槽位里的版本登记）；不要用 `system-update`
直写分区，否则 Ideas 里显示的版本和板子上的实际版本会错位。

也可以在 [自建实例](https://mosaico.ai/zh-hans/software/ZUkHCetkQ5pD) 或 IDEA 中心点「安装」。
发版、更新、回滚的完整口径见 [RELEASE.md](RELEASE.md)。

## 版本

| 版本 | 日期 | 说明 |
|---|---|---|
| v1.1.5 | 2026-12-23 | 临时热门赛事通道（免发版接 S 赛）、真队徽 PNG 解码、无图不再铺灰块、非足球不画球场 |
| [v1.1.4](https://github.com/c6r99A/score-box/releases/tag/v1.1.4) | 2026-12-22 | 事件四类分流、罚失事件、PSRAM 预生成音效、黑底环行屏保 |
| v1.1.3 | 2026-12-22 | 屏保黑底化、多场页版式重排 |
| v1.1.2 | 2026-12-22 | 多场布局、屏保位移收敛 |
| [v1.1.1](https://github.com/c6r99A/score-box/releases/tag/v1.1.1) | 2026-12-22 | 修复实机栈溢出 |
| [v1.1.0](https://github.com/c6r99A/score-box/releases/tag/v1.1.0) | 2026-12-21 | 首个提交版，存在崩溃，请勿使用 |

社区提交的版本号与此处 tag 一一对应。

## 从源码构建

需要 [esp-mosaico-vibe](https://github.com/esp-mosaico/esp-mosaico-vibe) SDK 与 ESP-IDF 6.2。

```sh
cd products/score-box
python ../../mosaico.py project package
```

产物在 `dist/`，`.irisfw` 可直接烧写。

模拟器（不需要硬件）：

```sh
cmake -S tests/sim -B build-sim
cmake --build build-sim
ctest --test-dir build-sim --output-on-failure
```

## 数据与隐私

设备直连 ESPN 公开记分牌接口，不需要账号，不上传任何用户数据。
队徽内嵌进固件，开机即用，不拉网络图片。接口没数据就显示"没有比赛"，不虚构对阵。

## 已知限制

- 只覆盖上述八支球队与五个赛事，其他比赛不显示
- 事件接管是一幅静态 8-bit 构图，靠配色与构图区分类型，不是逐帧动画
- 点球大战阶段暂按常规时间比分显示
- 灯带与震动依赖 Module-Interaction 扩展板，不接也能正常显示与发声

## 许可

MIT，见 [LICENSE](LICENSE)。

队徽为各俱乐部商标，本项目仅作球队识别用途，不用于商业目的。
