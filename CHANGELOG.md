# Changelog

## [1.3.2] - 2026-12-17

### Changed

- Automatic engine discovery now scans each ancestor directory for versioned
  `Veyra-LocalizationPlus*` and `GTA6Subtitles*` installations, so a default
  config finds sibling folders such as `Veyra-LocalizationPlus-2.2.5.9`.
- Extended `tools/validate_install.py` to validate native
  Veyra-LocalizationPlus GameSub engines without requiring GTA6Subtitles'
  optional Python bridge.
- Added an `-EngineRoot` parameter to `tests/run_all.ps1` so the complete
  native regression suite can run directly against an installed
  Veyra-LocalizationPlus release.

### Verified

- Upgraded the installed subtitle engine to Veyra-LocalizationPlus v2.2.5.9
  (commit `297171f6d3`, AMD full Windows x64 package).
- Verified all three AMD split volumes and the merged ZIP against the
  official SHA256 values before extraction.
- Passed the complete native compatibility suite against the new
  `gamesub_compat.dll` and Python 3.12.10 runtime.
- Regenerated `wave-map.sqlite` (1,155,961 mappings, 1,944 more Police
  mappings) and `event-map.sqlite` (40,459 tracks).
- Live Vodka validation loaded `gamesub_compat.dll` from the new engine root
  and produced Music, Police, and NPC wave locks and overlay captions.

## [1.3.1] - 2026-12-17

### Changed

- Updated project attribution and runtime documentation to identify
  **Veyra-LocalizationPlus / GameSub** as the subtitle library engine
  upstream.
- Automatic engine discovery now recognizes `Veyra-LocalizationPlus*`
  directories that contain a compatible `GameSub\resources.json`.
- Added the `VEYRA_LOCALIZATIONPLUS_ROOT` environment variable as an
  explicit engine-root override.
- Corrected GameSub resource links throughout README, third-party notices,
  and GitHub release notes.

## [1.3.0] - 2026-12-17

### Added

- Three-zone movie subtitle layout: Music/Radio on the left, Police on the
  right, and NPC dialogue centered along the bottom.
- Independent layered windows for the media, police, and NPC zones so only
  changed zones redraw their bitmap.
- Private OPPO Sans loading from `mods\gtasubs-data\fonts` with Regular,
  Medium, and Bold faces; missing fonts fall back to system sans-serif.
- `tools/fetch_oppo_sans.py` downloads the official OPPO package directly on
  each user's machine and extracts only the three required TTF files.
- One-click installer (`Install-GTANativeSubs.cmd` / `install.ps1`) with
  automatic Vodka and Clancy detection, optional custom mods paths, dry-run,
  and preservation of existing `gtasubs.ini`.
- `sideVerticalPercent` controls the shared left/right column center;
  `verticalPercent` controls the bottom dialogue anchor.
- Chinese README with installation, font setup, Wave Map generation, update,
  configuration, validation, and troubleshooting guides.
- Demo, settings, and Vodka live screenshots under `docs/images`.

### Changed

- Default subtitle typography is smaller and more balanced: NPC uses the base
  size, while media and police zones scale to 84% and 82%.
- Source labels are enabled by default and use concise names: 音乐, 电台,
  警用电台, and 路人对话.
- Channel accents use restrained movie-subtitle colors without cards or
  filled subtitle boxes.
- The settings preview now renders all three zones with sample or safely
  shortened live captions using the same GDI+ subtitle renderer.
- Removed the obsolete single-block alignment controls from the settings UI.

### Verified

- `tools/verify_ui.ps1` verifies three visible zone windows, their geometric
  relationship, all-zone caption toggling, settings persistence, and OPPO Sans
  selection.
- Live Vodka 0.7.7 validation on Xbox 1.0.2.1 loaded OPPO Sans, four native
  sources, event hooks, and `wave-map.sqlite`, and displayed Media, Police,
  and NPC zones in the game.

## [1.2.0] - 2026-12-17

### Added

- Native active-wave resource tracker (`WaveAudioTracker`) for the Xbox
  `1.0.2.1` title image. It reads the game's active wave pool, decodes speech
  and stem bank metadata, and follows the real stream cursor and duration.
- `tools/build_wave_map.py` builds `wave-map.sqlite` from the local Radio,
  Music, NPC, and Police GameSub databases using
  `(mode, stream index, stream id, duration)` lookup keys.
- Direct playback position refresh for an already locked track: when a wave
  slot matches the current Radio/Music/NPC/Police lock, subtitles follow the
  game's stream cursor instead of waiting for fresh fingerprint evidence.
- Conservative direct locking when exactly one unambiguous active resource is
  present; ambiguous or multi-source playback falls back to waveform matching.
- `deploy.ps1` now deploys `gtasubs-data\wave-map.sqlite` as well.

### Fixed

- Radio, Music, NPC, and Police subtitle gaps caused by quiet or
  low-landmark sections after a valid lock.
- Music lyric gaps and song-title flashes are further protected by continuous
  resource-cursor position refreshes.
- Police and NPC clips whose resource is present in the installed libraries
  can display immediately from the active speech bank, before waveform
  confirmation completes.

### Scope

- Supported subtitle channels are Radio, Music, NPC, and Police only.
  Story/tutorial/mission dialogue and extra game localization archives are
  intentionally out of scope.

## [1.1.2] - 2026-12-17

### Added

- Native C++ audio-hash subtitle mod for Clancy and VODKA native `mods`.
- Radio, Music, NPC, and Police source tracking with optional selection.
- WASAPI process-tree loopback with default-device fallback.
- Clancy `clancy-image-*` and Vodka/LARP `larp-image-*` title module support.
- GDI+ movie-style bilingual subtitle overlay with configurable size, width,
  opacity, outline, line spacing, alignment, font family, and position.
- Two-pane light/dark settings window with live preview, keyboard navigation,
  switches, sliders, segmented controls, and configuration persistence.
- GPL-3.0-or-later licensing, third-party notices, CI build workflow, release
  packaging workflow, and release archive script.

### Fixed

- Music vocal gaps no longer fall back to flashing the song title.
- Short lyric gaps hold the previous line briefly to avoid flicker.
- Music lock retention increased to bridge low-landmark sections.
- Radio, NPC, and Police lock retention improved to avoid intermittent
  track re-lock gaps.
- Added same-track continuation matching with position-continuity validation.
- Radio high-confidence matches can lock or switch in a single confirmation.
- Vodka title module naming compatibility for the native speech-event hook.

### Known Limits

- Story/tutorial dialogue that is absent from the installed Radio, Music,
  NPC, and Police subtitle databases cannot be displayed without a matching
  external data source or an additional story-dialogue pipeline.
- GTA title assets, subtitle libraries, fingerprints, GameSub, Clancy, and
  VODKA binaries are not distributed with this project.

## [1.0.0] - 2026-12-17

- Initial native C++ ASI implementation replacing the standalone WPF/Python
  recognition queue.
