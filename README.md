# GTA Native Subs

Clancy / Vodka native subtitle mod for the installed GTA6Subtitles / GameSub data
stack.

## Current Scope

- Native x64 `gtasubs.asi`, loaded by Clancy or Vodka from `mods\`
- Native C++ audio-hash matching for Radio, Music, and NPC compact landmark libraries
- Native C++ Police candidate retrieval, DCT template decode, waveform verification, and identity mapping
- Native active-wave resource lookup for Radio, Music, NPC, and Police
  (`wave-map.sqlite`), with exact stream cursor positions when a generated map
  is installed and waveform matching retained as the fallback
- No ASR or speech recognition at runtime
- WASAPI process loopback restricted to the host process (`clancy.exe` or `vodka.exe`), with automatic default-device fallback after 3 seconds of digital silence
- Radio, Music, NPC, and Police independent tracking and source selection
- Bilingual cinematic overlay: full wrapping, layered soft shadow and outline, sans-serif Chinese/English hierarchy, optional channel and music metadata, no cards or borders
- Multiple active sources stack vertically with configurable font size, width, opacity, outline, alignment, font family, line spacing, English scale, and screen position
- Two-pane settings window (`字幕` / `来源`) with a live subtitle preview rendered by the same GDI+ pipeline as the game overlay
- Settings adapt to system light/dark appearance and high contrast, with visible keyboard focus, Tab navigation, arrow-key segmented controls, and Esc dismissal
- `Ctrl+F6` toggles captions and `Ctrl+F7` toggles the settings window
- Applying settings updates the overlay immediately and persists to `gtasubs.ini`
- Xbox 1.0.2.1 speech-event hook supports Clancy `clancy-image-*` and Vodka/LARP `larp-image-*` title images, with runtime signature verification
- SQLite event map and optional active-wave map for direct resource to subtitle-track lookup
- No D3D12 swapchain hook

Do not run the standalone `AIGitSubs.exe` and `gtasubs.asi` at the same time.
Both operate on the same subtitle libraries and can display duplicate subtitles.

## Architecture

The default path is fully native:

```text
clancy.exe / vodka.exe audio
  -> WASAPI loopback (11.025 kHz mono f32)
  -> C++ STFT / landmark fingerprints
  -> mmap compact postings + game-sub compatibility DLL
  -> waveform tracker fallback + active game-wave resource cursor lookup
  -> SQLite subtitle lookup
  -> shared GDI+ per-pixel-alpha cinematic subtitle renderer
  -> game overlay + live settings preview
```

The active-wave path scans the game's own playing wave slots, decodes the
stream resource and total/current sample cursor, and maps
`(mode, stream index, stream id, duration)` to a track in the installed Radio,
Music, NPC, or Police database. When the map matches the waveform lock it keeps
the position exact through quiet passages; when there is one unambiguous active
resource it can lock without waiting for an audio window. Waveform matching
remains active whenever no unambiguous resource match is available.

Police additionally uses mmap track/template files, miniz decompression,
orthogonal IDCT reference reconstruction, Butterworth filtering and normalized
waveform correlation verification. Python GameSub is only an optional fallback
when `nativeMatcher` is false or a native source fails to load.

## Build

Requirements:

- Windows 10 2004 or newer
- Visual Studio 2022 Build Tools with the x64 C++ compiler

```powershell
Set-Location -LiteralPath 'E:\codeProject\gtasubs-mod'
.\build.ps1
```

Output:

```text
build\dist\gtasubs.asi
build\dist\gtasubs.ini
build\dist\gtasubs.pdb
```

## Validate The Installed Subtitle Stack

```powershell
python .\tools\validate_install.py
```

## Deploy To Clancy Or Vodka

```powershell
.\deploy.ps1
.\deploy.ps1 -ModsDirectory 'D:\GTA6_xbox\Vodka-0.7.7\mods'
```

The default target is Clancy. Files are copied to the selected `mods` folder:

```text
D:\GTA6_xbox\Clancy-1.9.3\mods\gtasubs.asi
D:\GTA6_xbox\Clancy-1.9.3\mods\gtasubs.ini
D:\GTA6_xbox\Vodka-0.7.7\mods\gtasubs.asi
D:\GTA6_xbox\Vodka-0.7.7\mods\gtasubs.ini
```

## Install From GitHub Releases

1. Download `gtasubs-native-subs-<version>-win64.zip` and its `.sha256`.
2. Verify the archive hash with `Get-FileHash -Algorithm SHA256`.
3. Extract `gtasubs.asi` and `gtasubs.ini` into your Clancy or VODKA `mods`
   folder.
4. Install the external GTA6Subtitles / GameSub stack and desired subtitle
   packages separately. They are not included in this release.
5. If automatic engine discovery does not find your install, set `engineRoot`
   in `gtasubs.ini` to the folder containing `GameSub`.
6. Optional but recommended: generate the active-wave resource map from your
   installed GameSub databases with the bundled script:

```powershell
python .\tools\build_wave_map.py `
  --engine-root 'D:\GTA6_xbox\GTA6Subtitles-0.3.0' `
  --output '<your mods folder>\gtasubs-data\wave-map.sqlite'
```

   If `python` is not on `PATH`, use
   `D:\GTA6_xbox\GTA6Subtitles-0.3.0\GameSub\runtime\python.exe`.

You need at least one installed subtitle library. Radio, Music, NPC, and
Police remain separate optional sources. Story/tutorial dialogue coverage
depends on the external subtitle libraries you provide.

Runtime logs are written next to the deployed plugin:

```text
mods\gtasubs-data\logs\gtasubs-mod.log
```

The deploy script also installs:

```text
mods\gtasubs-data\event-map.sqlite
mods\gtasubs-data\wave-map.sqlite
```

Generate or refresh the event map with:

```powershell
python .\tools\build_event_map.py
```

Generate or refresh the active-wave resource map from your installed GameSub
databases with:

```powershell
python .\tools\build_wave_map.py
```

`wave-map.sqlite` contains only resource keys and subtitle-track identifiers
derived from your local GameSub installation; it is not included in the GitHub
release archive.

## Smoke Tests

`tools\smoke_load.ps1` loads a prepared copy of the ASI in a disposable host
process, checks hotkeys/settings/overlay lifecycle, and closes through the
normal message loop. The repository test configs cover:

- `gtasubs.demo.ini`: UI rendering without GameSub or audio
- `gtasubs.engine-smoke.ini`: native Radio + Music loading without capture
- `gtasubs.capture-smoke.ini`: native matching plus WASAPI loopback and fallback
- `gtasubs.npc-smoke.ini` / `gtasubs.music-smoke.ini`: single-source native loads
- `gtasubs.native-all-smoke.ini`: all four native sources, including Police

## Automated Tests

Run the complete native subsystem test suite:

```powershell
.\tests\run_all.ps1
```

It verifies:

- Exact C++ fingerprint extraction against GameSub Python
- Exact compact-posting candidate match, votes, offset, and confidence
- Radio, Music, NPC, and Police end-to-end native engine matching
- Real Police DCT template decoding for short and long templates
- Waveform verifier position, correlation, and decoy threshold
- Native Police candidate retrieval plus waveform verification

Run the native settings interaction test:

```powershell
.\tools\verify_ui.ps1
```

It verifies keyboard Tab/Esc behavior, pane switching, switches, segmented
controls, sliders, live preview rendering, and persistence through `保存更改`.

## Configuration

Edit `gtasubs.ini` before launching. The file uses JSON syntax.

Key fields:

- `engineRoot`: folder containing `GTA6Subtitles-0.3.0\GameSub`
- `sources`: `radio`, `music`, `npc`, `police`
- `speechHooksEnabled`: install the verified 1.0.2.1 speech-line hook
- `nativeMatcher`: use native C++ matching (default `true`)
- `loopbackMode`: `auto`, `process`, or `default`
- `overlay.demoMode`: show four sample channels without capture or matching
- `overlay.showPanelOnStart`: open the status panel on launch
- `overlay.fontSize`, `width`, `opacity`, `outlineWidth`, `lineGap`: primary subtitle sizing and legibility
- `overlay.horizontalPercent`, `verticalPercent`, `horizontalAlign`, `insetPercent`: subtitle placement
- `overlay.fontFamily`: sans-serif font family; defaults to `Microsoft YaHei UI`
- `overlay.english`, `englishScalePercent`, `bold`: bilingual typography controls
- `overlay.showChannelLabels`: show compact source labels and music metadata
- `hotkeys.toggleCaptions`, `hotkeys.togglePanel`: global hotkey strings
- `captureEnabled`: disable process audio capture when testing the UI

## Upgrade Plan

The GOTY stability and recognition upgrade roadmap is maintained in
[`docs/GOTY_UPGRADE_PLAN.md`](docs/GOTY_UPGRADE_PLAN.md).
Release history is in [`CHANGELOG.md`](CHANGELOG.md).

## License and Sources

This project is licensed under **GNU GPL-3.0-or-later**. See
[`LICENSE`](LICENSE).

Development-source credits, third-party licenses, and the list of components
not redistributed are documented in
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). This includes Clancy,
VODKA, VIctory, LARP, GTA6Subtitles, Veyra-LocalizationPlus, audfprint,
Microsoft's ApplicationLoopback reference, ViceSub native resource-hook
research, MinHook, miniz, and nlohmann/json.

No GTA 6 game assets, subtitle databases, fingerprints, GameSub runtime,
Clancy/VODKA binaries, generated event maps, or generated wave maps are
bundled in this repository or its release archives.

