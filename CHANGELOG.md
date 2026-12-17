# Changelog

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
