# GTA 原生字幕 · GTA Native Subs

面向 GTA 6 Xbox `1.0.2.1`、Clancy 与 VODKA 的原生 C++ 字幕 mod。字幕库引擎上游为 **[Veyra-LocalizationPlus](https://github.com/liusihang/Veyra-LocalizationPlus)**，通过 GTA6Subtitles / GameSub 的 Windows 桥接与兼容库读取其资源清单、音频指纹和字幕库。它把游戏中的电台、音乐、路人对话和警用电台直接映射到字幕时间轴，运行时不做语音识别，也不需要联网。

**简体中文文档 · 原生 C++ · 零运行时 ASR · 三分区电影字幕 · 一键安装 · GPL-3.0 开源**

[立即下载](https://github.com/Zichun18-fk/gta-native-subs/releases/latest) · [一键安装教程](#一键安装) · [实机截图](#实机截图) · [安装 Veyra 字幕库引擎与数据](#安装-veyra-localizationplus-字幕库引擎与数据)

[![License: GPL v3](https://img.shields.io/badge/license-GPL--3.0--or--later-blue.svg)](LICENSE)
[![Latest release](https://img.shields.io/github/v/release/Zichun18-fk/gta-native-subs)](https://github.com/Zichun18-fk/gta-native-subs/releases/latest)
[![Repository](https://img.shields.io/badge/GitHub-Zichun18--fk%2Fgta--native--subs-181717)](https://github.com/Zichun18-fk/gta-native-subs)
[![Docs: 简体中文](https://img.shields.io/badge/docs-%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-EA4335)](README.md)

## 实机截图

以下为 Vodka 0.7.7 实机画面：左侧为电台字幕，右侧为警用电台字幕，下方为路人对话字幕，使用 OPPO Sans 与电影式描边阴影。

![Vodka 实机三分区字幕](docs/images/ingame-vodka-1.3.0.png)

> 本仓库不包含游戏画面、游戏资源、字幕数据库或第三方程序。上方仅是实际运行效果展示。

## 界面与设置预览

1920×1080 三分区布局示例（背景为自绘示例场景，不是游戏画面）：

![三分区字幕示例](docs/images/overlay-demo.png)

Windows 设置页与实时三分区预览：

![设置页与字幕预览](docs/images/settings-preview.png)

## 项目特色

- **Veyra-LocalizationPlus 字幕库引擎**：已使用 `v2.2.5.9`（提交 `297171f6d3`）完成四库原生与实机验证；复用其 GameSub 资源清单、compact/police_unified 指纹库与 SQLite 字幕数据格式，Windows 侧由 GTA6Subtitles 桥接层和原生 C++ matcher 直接消费。
- **原生 ASI 插件**：`gtasubs.asi` 由 Clancy 或 VODKA 的原生 `mods` 加载器加载，不是 Python 子进程外壳，也不会残留独立字幕窗口。
- **资源事件优先，音频哈希兜底**：优先读取游戏活跃波槽、资源 ID、真实播放游标和 `wave-map.sqlite`，没有可靠资源命中时再使用原生 C++ 音频指纹匹配。
- **运行时零 ASR**：不需要麦克风、不调用在线语音识别服务，也不需要把环境中的微信、浏览器或系统提示音纳入识别。
- **四个明确频道**：只处理 Radio、Music、NPC 与 Police，不扩展剧情本地化或教程对话数据。
- **WASAPI 进程回环**：优先只捕获 `clancy.exe` 或 `vodka.exe` 的声音；进程回环无声时自动回退到默认播放设备。
- **电影式三分区字幕**：左侧音乐/电台、右侧警用电台、下方主对话；支持中英双语、描边、阴影、自动换行、来源标签和音乐曲目标题。
- **完整外观自定义**：可调字号、对话宽度、透明度、描边、英文字号、中英间距、侧栏高度、对话区域高度、加粗、英文显示、来源标签与字体。
- **OPPO Sans 私有加载**：从 `mods\gtasubs-data\fonts` 三个 TTF 字重直接加载，不安装到系统字体目录；缺失时自动回退系统无衬线字体。
- **低开销分层渲染**：媒体、警察、路人分别使用独立透明分层窗口，只更新实际变化的分区，不挂 D3D12 swapchain，避免干扰 OptiScaler 或帧生成。
- **Windows 设置程序**：支持浅色/深色、高对比度、键盘导航、即时预览、保存后立即生效及跨启动持久化。
- **一键部署**：Release 提供 `Install-GTANativeSubs.cmd`，可自动定位并同时安装到 Vodka 与 Clancy，并保留已有配置。
- **开源可复现**：GPL-3.0-or-later，含完整 C++ 源码、原生匹配回归测试、UI 自动化、构建脚本、部署脚本与 Release 打包流程。

## 工作原理

```text
clancy.exe / vodka.exe
  ├─ 游戏活跃波槽、资源 ID、采样游标
  │    └─ wave-map.sqlite ──> 字幕轨道与精确时间偏移
  └─ 进程回环音频（11.025 kHz 单声道）
       └─ 原生 C++ 指纹与波形校验 ──> 资源锁定失败时的兜底
                                      │
                                      ▼
             Veyra-LocalizationPlus / GameSub 资源清单、SQLite 字幕与指纹库
                                      │
                                      ▼
                           Radio / Music / NPC / Police
                                      │
                                      ▼
                独立媒体层 + 独立警察层 + 独立路人对白层
```

Police 使用紧凑候选、DCT 模板恢复、Butterworth 滤波和归一化波形相关验证。全部识别核心都在原生 C++ 中执行；Python 只用于构建数据库或可选兼容测试，不是运行时依赖。

## 系统要求

- Windows 10 2004 或更高版本，x64
- 受支持的游戏版本：Xbox/GDK `1.0.2.1`
- Clancy 或 VODKA，以及可用的 `mods` 目录
- [Veyra-LocalizationPlus](https://github.com/liusihang/Veyra-LocalizationPlus) 字幕库引擎上游；推荐并已验证 [v2.2.5.9 全功能版](https://github.com/liusihang/Veyra-LocalizationPlus/releases/tag/v2.2.5.9)，其中内置 2026.12.7 Radio、Music、NPC、Police 四套库
- GTA6Subtitles / GameSub Windows 桥接与兼容库
- 自行合法获取的游戏本体与音频资源
- 仅为运行核心功能时不需要 Python；生成地图或下载字体时需要 Python

## 一键安装

1. 关闭正在运行的游戏和语音识别程序。不要同时运行旧的 `AIGitSubs.exe` 与 `gtasubs.asi`。
2. 从 [GitHub Releases](https://github.com/Zichun18-fk/gta-native-subs/releases/latest) 下载 `gtasubs-native-subs-<版本>-win64.zip` 和对应 `.sha256`。
3. 在 PowerShell 中校验压缩包：

```powershell
Get-FileHash -LiteralPath .\gtasubs-native-subs-1.3.2-win64.zip -Algorithm SHA256
Get-Content -LiteralPath .\gtasubs-native-subs-1.3.2-win64.zip.sha256
```

4. 将完整 ZIP 解压到可写目录，双击根目录的 `Install-GTANativeSubs.cmd`。
5. 安装器会自动搜索常见目录中的 Vodka 与 Clancy，例如：

```text
D:\GTA6_xbox\Vodka-0.7.7\mods
D:\GTA6_xbox\Clancy-1.9.3\mods
```

6. 安装器会复制 `gtasubs.asi`，在目标不存在 `gtasubs.ini` 时写入默认配置；已有配置会被保留。若安装包内带有 `wave-map.sqlite`、`event-map.sqlite` 或本地 OPPO Sans，也会一并同步。
7. 在设置页确认四个来源已启用，然后启动游戏。

也可以从 PowerShell 精细控制：

```powershell
# 自动检测 Vodka 与 Clancy，并安装能检测到的目标
.\install.ps1 -Target Auto

# 同时要求安装到 Vodka 与 Clancy
.\install.ps1 -Target Both

# 只安装到指定 mods 目录
.\install.ps1 -ModsDirectory 'D:\GTA6_xbox\Vodka-0.7.7\mods'

# 只查看将要安装的位置
.\install.ps1 -Target Auto -DryRun

# 用发布包默认配置覆盖已有 gtasubs.ini
.\install.ps1 -Target Both -ForceConfig
```

可通过环境变量 `GTASUBS_VODKA_MODS`、`GTASUBS_CLANCY_MODS` 指定自定义目录，也可用 `GTASUBS_SEARCH_ROOT` 增加自动搜索根目录。

## 安装 Veyra-LocalizationPlus 字幕库引擎与数据

本项目的字幕库引擎来自 **[Veyra-LocalizationPlus](https://github.com/liusihang/Veyra-LocalizationPlus)**。`gtasubs.asi` 的原生路径直接读取其 GameSub 资源清单、compact/police_unified 指纹库和 SQLite 字幕；Windows 上通常由 GTA6Subtitles 0.3.0+ 提供对应的 `GameSub`、兼容 DLL 与可选 Python 桥接。

当前已验证引擎版本为 **v2.2.5.9**：从 [v2.2.5.9 Release](https://github.com/liusihang/Veyra-LocalizationPlus/releases/tag/v2.2.5.9) 下载与显卡对应的三卷全功能 ZIP，校验分卷 SHA256，合并并核对完整 ZIP SHA256 后解压；只把解压目录作为 `engineRoot` 即可，插件原生路径不需要启动 Veyra 播放器。

本项目的 Release **不附带** Veyra-LocalizationPlus、GTA6Subtitles、GameSub、字幕数据库、音频指纹、地图数据库或游戏资源。所需的引擎文件与字幕库请从上游发布页单独获取：

### 推荐字幕库来源

- **[Veyra-LocalizationPlus Releases](https://github.com/liusihang/Veyra-LocalizationPlus/releases)**：从发布页下载适合当前 GTA6Subtitles / GameSub 版本的字幕库，再按发布说明安装 Radio、Music、NPC 与可选的 Police 字幕。

`v2.2.5.9` 全功能包已经包含兼容的引擎和四套库；替换引擎后必须重新生成本项目的 `wave-map.sqlite` 与 `event-map.sqlite`。

请确认字幕包与当前 GTA6Subtitles / GameSub 版本兼容。只安装实际使用的库即可，不需要 Police 库时可以不准备它。

原生匹配路径至少需要以下引擎文件存在：

```text
<engineRoot>\GameSub\resources.json
<engineRoot>\GameSub\app\gamesub\gamesub_compat.dll
```

如果仅使用原生路径，Python 只用于生成 Wave Map、下载 OPPO Sans 或手动脚本操作；只有回退到 GameSub Python worker 时才需要：

```text
<engineRoot>\Bridge\worker.py
<engineRoot>\GameSub\runtime\python.exe
```

若引擎目录位于非标准路径，在 `gtasubs.ini` 中填写。自动检测会搜索 `Veyra-LocalizationPlus*` 与 `GTA6Subtitles*`：

```json
"engineRoot": "D:\\GTA6_xbox\\GTA6Subtitles-0.3.0"
```

也可使用环境变量 `VEYRA_LOCALIZATIONPLUS_ROOT` 或 `GTASUBS_ENGINE_ROOT` 指向包含 `GameSub\resources.json` 的引擎根目录。安装完字幕库后，按 GTA6Subtitles / GameSub 的说明关闭程序并完成字幕导入。

## 安装 OPPO Sans

OPPO Sans 的版权归 OPPO 所有。本项目遵循字体许可，不把 TTF 放入 Git 仓库或 Release 压缩包。请让每位用户直接从 OPPO 官方下载：

```powershell
python .\tools\fetch_oppo_sans.py `
  --output 'D:\GTA6_xbox\Vodka-0.7.7\mods\gtasubs-data\fonts'
```

Clancy 与 Vodka 若分别使用不同目录，请各自执行一次。脚本只会从 OPPO 官方 ZIP 中取出本项目需要的三个文件：

```text
OPPOSans-Regular.ttf
OPPOSans-Medium.ttf
OPPOSans-Bold.ttf
```

若 `python` 不在 `PATH`，可使用 GameSub 自带运行时：

```powershell
& 'D:\GTA6_xbox\GTA6Subtitles-0.3.0\GameSub\runtime\python.exe' `
  .\tools\fetch_oppo_sans.py `
  --output 'D:\GTA6_xbox\Vodka-0.7.7\mods\gtasubs-data\fonts'
```

字体缺失时 mod 仍可运行，会自动回退到 `Microsoft YaHei UI` 或系统通用无衬线字体。

## 生成 Wave Map

`wave-map.sqlite` 把游戏活跃波槽映射到已安装字幕库中的轨道。它不随 GitHub Release 分发，需要从你的本地 GameSub 数据生成：

```powershell
python .\tools\build_wave_map.py `
  --engine-root 'D:\GTA6_xbox\GTA6Subtitles-0.3.0' `
  --output 'D:\GTA6_xbox\Vodka-0.7.7\mods\gtasubs-data\wave-map.sqlite'
```

Clancy 目录请把 `--output` 改为对应的 `mods\gtasubs-data\wave-map.sqlite`。没有地图时，mod 仍会使用原生音频指纹匹配；有地图时可从真实播放游标直接刷新字幕位置，并减少停顿、歌词间隙和资源切换抖动。

## 首次运行

1. 启动 Clancy 或 VODKA，再启动游戏。
2. 进入游戏后按 `Ctrl+F7` 打开设置，确认“来源”页中 Radio、Music、NPC、Police 的开关符合需求。
3. 在“字幕”页调整字号、宽度、透明度、描边、英文大小、行距、侧栏高度与对话区域高度。预览会使用与游戏内相同的 GDI+ 渲染逻辑。
4. 点击“保存更改”后设置立即生效，并写入同目录 `gtasubs.ini`。
5. 按 `Ctrl+F6` 随时显示或隐藏全部字幕分区。
6. 查看运行日志：

```text
mods\gtasubs-data\logs\gtasubs-mod.log
```

正常日志应包含 `Loaded private font family: OPPO Sans`、`Native wave map loaded`、`Native: ready (4 sources)` 与 `Overlay shown zone=...`。

## 快捷键

| 功能 | 默认快捷键 |
| --- | --- |
| 显示/隐藏全部字幕 | `Ctrl+F6` |
| 打开/关闭设置面板 | `Ctrl+F7` |

两个快捷键均可修改：

```json
"hotkeys": {
  "toggleCaptions": "Ctrl+F6",
  "togglePanel": "Ctrl+F7"
}
```

支持 `Ctrl`、`Alt`、`Shift`、`Win` 与 `F1` 到 `F24`、字母、数字、空格、Tab、Esc、Insert、Delete、Home、End。

## 三分区字幕布局

- **左侧栏**：音乐与电台共享左侧栏，音乐在上、电台在下；每个块左侧有频道色条，音乐可额外显示曲目标题。
- **右侧栏**：警用电台右对齐显示，右侧有冷蓝强调色条。
- **下方**：路人对话居中显示，宽度独立，是默认的最高视觉层级。
- **来源标签**：开启后在每个分区显示“音乐”“电台”“警用电台”“路人对话”，减少来源混淆。
- **不抢焦点**：透明层使用 `WS_EX_NOACTIVATE`，不会抢走游戏输入。
- **电影字幕风格**：软阴影、描边、自动换行、中英文两层字号，无卡片、无实心底板。

## 配置说明

`gtasubs.ini` 使用 JSON 语法。常用字段如下：

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `engineRoot` | 自动检测 | 包含 `GameSub\resources.json` 的 Veyra-LocalizationPlus / GameSub 或 GTA6Subtitles 根目录 |
| `captureEnabled` | `true` | 是否启用进程音频回环 |
| `speechHooksEnabled` | `true` | 是否启用 Xbox 1.0.2.1 对白事件 Hook |
| `nativeMatcher` | `true` | 使用原生 C++ 匹配器 |
| `loopbackMode` | `"auto"` | `auto`、`process` 或 `default` |
| `sources.radio/music/npc/police` | 按需 | 启用对应来源 |
| `overlay.fontSize` | `28` | 路人主字幕基准字号；侧栏自动按 84% / 82% 缩放 |
| `overlay.width` | `1100` | 下方对话区域宽度 |
| `overlay.showChannelLabels` | `true` | 显示来源标签与音乐曲目标题 |
| `overlay.insetPercent` | `3` | 左右安全边距百分比 |
| `overlay.sideVerticalPercent` | `42` | 左右侧栏的垂直中心，范围 20 到 65 |
| `overlay.verticalPercent` | `90` | 下方对话区域的底部锚点，范围 55 到 96 |
| `overlay.fontFamily` | `"OPPO Sans"` | 字幕字体；缺失时自动回退 |
| `overlay.english` | `true` | 显示英文字幕 |
| `overlay.englishScalePercent` | `70` | 英文相对中文字号百分比 |
| `overlay.opacity` | `244` | 字幕文字透明度，范围 80 到 255 |
| `overlay.outlineWidth` | `3` | 描边宽度，范围 0 到 10 |
| `overlay.lineGap` | `6` | 中英文间距 |
| `overlay.bold` | `true` | 中文主字幕加粗 |
| `overlay.demoMode` | `false` | 不加载引擎与音频，仅显示示例字幕 |
| `overlay.showPanelOnStart` | `false` | 启动时自动打开设置 |

旧配置中的 `horizontalPercent`、`horizontalAlign` 仍会读取和保存以保持兼容，但三分区模式使用固定语义布局，不再依赖这两个字段定位。

## 更新版本

1. 关闭游戏。
2. 用新的 Release 压缩包执行 `Install-GTANativeSubs.cmd`，或运行：

```powershell
.\install.ps1 -Target Both
```

3. 默认保留现有 `gtasubs.ini`。需要恢复新版本默认配置时加 `-ForceConfig`。
4. 如字幕库发生更新，请重新生成 `wave-map.sqlite`。

## 常见问题

**游戏内完全没有字幕**

- 检查是否同时运行了旧 `AIGitSubs.exe`，两者不要并用。
- 打开设置“来源”页，确认所需来源已启用并点击保存。
- 检查日志是否出现 `Engine: path not found` 或字幕库加载失败。
- 确认已安装第三方字幕数据库，而不只是 `gtasubs.asi`。

**日志显示找不到字体**

- 确认 `mods\gtasubs-data\fonts` 中存在三个 `OPPOSans-*.ttf`。
- 重新运行 `tools\fetch_oppo_sans.py`；不要从非官方来源下载修改版字体。
- 字体缺失不会影响识别，只会回退系统无衬线字体。

**电台或音乐仍偶发漏句**

- 优先确认 `mods\gtasubs-data\wave-map.sqlite` 已从本机字幕库生成。
- 检查 `loopbackMode`，默认 `auto` 会在进程回环无信号时回退到默认设备。
- 在“来源”页只启用实际需要的库，可降低资源占用与串台概率。

**安装器提示无法写入**

- 先关闭游戏与启动器，再重新运行 `Install-GTANativeSubs.cmd`。
- 若自动检测失败，使用 `.\install.ps1 -ModsDirectory "<你的 mods 目录>"`。

## 从源码构建

需要 Windows 10/11 x64、Visual Studio 2022 Build Tools 与 x64 C++ 工具链。

```powershell
.\build.ps1
```

输出：

```text
build\dist\gtasubs.asi
build\dist\gtasubs.ini
build\dist\gtasubs.pdb
```

开发期间的部署命令：

```powershell
.\deploy.ps1 -ModsDirectory 'D:\GTA6_xbox\Clancy-1.9.3\mods'
.\deploy.ps1 -ModsDirectory 'D:\GTA6_xbox\Vodka-0.7.7\mods'
```

## 自动化验证

```powershell
# 原生指纹、匹配器、DCT 模板、波形校验、Police 端到端回归
.\tests\run_all.ps1

# 直接针对已安装的 Veyra-LocalizationPlus 引擎运行完整回归
.\tests\run_all.ps1 -EngineRoot 'D:\GTA6_xbox\Veyra-LocalizationPlus-2.2.5.9'

# 三分区窗口、快捷键、设置交互、保存持久化与 UI 截图
.\tools\verify_ui.ps1

# 检查第三方字幕安装是否完整
python .\tools\validate_install.py 'D:\GTA6_xbox\Veyra-LocalizationPlus-2.2.5.9'
```

## 发布

```powershell
# 更新 src\Common.h 与 CMakeLists.txt 的版本后构建
.\build.ps1

# 生成发布 ZIP 与 .sha256
.\tools\package_release.ps1
```

推送到 `v*` 标签会触发 GitHub Actions 自动构建并发布 Release。打包脚本不会包含字体、字幕库、指纹库、Wave Map 或游戏文件。

## 许可证与开发来源

本项目采用 [GNU GPL-3.0-or-later](LICENSE)。

开发来源、参考项目、第三方许可和未随包分发的内容详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)，包括 Clancy/LarpCity、VODKA、VIctory、LARP、GTA6Subtitles/GameSub、[Veyra-LocalizationPlus 字幕库引擎上游](https://github.com/liusihang/Veyra-LocalizationPlus)、audfprint、Microsoft ApplicationLoopback 示例、ViceSub 原生资源结构研究、Apple Design Skill、MinHook、miniz 与 nlohmann/json。

本项目与 Rockstar Games、Take-Two Interactive 及上述兼容层、字幕库项目不存在隶属或官方背书关系。请自行合法获取游戏和第三方数据，并遵守各自许可。
