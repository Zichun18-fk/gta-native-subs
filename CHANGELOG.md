# Changelog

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
