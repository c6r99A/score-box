# 比分盒 · 8-bit Football Scoreboard

![release](https://img.shields.io/github/v/release/c6r99A/score-box?label=release)
![license](https://img.shields.io/github/license/c6r99A/score-box)

给 [ESP-Mosaico Pocket](https://mosaico.ai) 做的 8-bit 足球比分桌面摆件。
480×480 圆形 AMOLED，拉 ESPN 实时比分，做成诺坎普式三屏拼接记分牌的样子。

![比分盒](docs/screenshots/board.png)

## 它是什么

一块放在桌上的足球比分屏。开机联网后自动拉当前轮次的英超比分，
用一个像素化的球场记分牌显示出来：顶棚钢架、看台、草地托底，
中间三块拼接 LED 屏放队徽、中文队名、大号比分和比赛时钟。

没有菜单、没有 App、不用手机。插电、连 WiFi、看比分。

```
┌─ 顶棚钢架 ─────────────────────┐
│  ┌──────┬──────────┬──────┐    │
│  │ 队徽 │   2 : 1   │ 队徽 │    │  ← 三屏拼接 LED
│  │      │   67'     │      │    │
│  └──────┴──────────┴──────┘    │
│        看台 · 草地 · 球门        │
└────────────────────────────────┘
```

## 硬件

| 项 | 值 |
|---|---|
| 主板 | ESP-Mosaico Pocket（ESP32-S31） |
| 屏幕 | 480×480 圆形 AMOLED |
| 内存 | 内置 PSRAM，抓取缓冲区与队徽缓存都走 PSRAM |
| 扩展 | 6 颗 WS2812（左右各 3 颗，对应两队进球数） |

## 功能

- **8-bit 硬边画风**：2px 逻辑网格（240×240 格），调色板压到 ≤0xE8，无纯白（AMOLED 防烧屏）
- **实时比分**：ESPN 公开端点，无需 API key，无网络时显示上次结果并标记过期
- **多场同开**：单场 / 双场 / 三场并排，四场以上三卡窗口每 4 秒滚动
- **真队徽**：按 ESPN team id 下载，PSRAM 16 槽 LRU 缓存，绘制端 chroma-key 去掉方底
- **中文队名**：内置 16×16 点阵汉字，不依赖系统字库，也不占字体分区
- **9 种事件画面**：开球 / 进球 / 点球 / 点球未进 / 红牌 / 半场 / 下半场 / 全场 / 点球大战
- **屏保**：同款柜体，队徽与 `0:0` 缓慢漂移，长时间不操作自动进入
- **灯光**：扩展板 6 颗 WS2812 就是比分，进球时按进球方颜色跑马灯

<p align="center">
  <img src="docs/screenshots/goal.png" width="240" alt="进球画面">
  <img src="docs/screenshots/saver.png" width="240" alt="屏保">
</p>

## 安装

从 [Releases](https://github.com/c6r99A/score-box/releases) 下载对应版本的 `.irisfw`，通过 ESP-Iris 刷入：

```
mosaico.py iris system-update --bundle score-box-1.1.1.irisfw --endpoint tcp:<设备IP>:19772
```

也可以在 ESP-Mosaico 的 Vibe Mode 里直接推送开发版本。

## 版本

| 版本 | 日期 | 说明 |
|---|---|---|
| [v1.1.1](https://github.com/c6r99A/score-box/releases/tag/v1.1.1) | 2026-12-22 | 修复实机栈溢出，**当前推荐** |
| [v1.1.0](https://github.com/c6r99A/score-box/releases/tag/v1.1.0) | 2026-12-21 | 首个提交版，存在崩溃，请勿使用 |

每个版本都会打 git tag，并在 Releases 页附上该版本对应的 `.irisfw` 固件。
社区提交的版本号与此处的 tag 一一对应。

## 从源码构建

需要 [esp-mosaico-vibe](https://git.espressif.com.cn/esp-mosaico/esp-mosaico-vibe) SDK 与 ESP-IDF 6.2。

```sh
cd products/score-box
python ../../mosaico.py project package
python ../../mosaico.py project validate
```

产物在 `dist/`，其中 `*-system-update.irisfw` 就是可刷入的固件包。

## 数据来源

比分来自 ESPN 公开 scoreboard 端点（`site.api.espn.com`），不需要 key。
数据只读，不存服务端，设备重启后重新拉取。ESPN 端点异常时应用保留上一份结果并重试。

## 许可

[MIT](LICENSE)
