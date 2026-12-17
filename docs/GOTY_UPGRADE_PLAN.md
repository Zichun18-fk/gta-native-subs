# GTA Native Subs GOTY Upgrade Plan

## Product Goal

Make GTA Native Subs feel like a finished, game-native subtitle system:
stable lock, clean cue timing, zero gratuitous flashes, transparent failure
states, low overhead, and predictable coverage across Clancy and Vodka.

This plan is driven by real Vodka 0.7.7 traffic and logs from the GTA 6 Xbox
1.0.2.1 title, not by assumptions.

## Architecture Decision: Event First, Audio Hash Fallback

Waveform/fingerprint recognition should not be the primary source for known
game dialogue. It is inherently reactive: it needs a 1-6 second audio window,
is sensitive to mix/EQ/overlap, needs confirmation, and cannot display
dialogue that is absent from the local fingerprint database.

The runtime already receives native speech-line callbacks through the
`LinePlay` hook. That hook observes mission/context strings, sound pointers,
and playback parameters at the moment the game schedules or starts a speech
line. The primary path must therefore become:

1. Hook the game's speech/dialogue trigger and native subtitle presentation.
2. Extract the line/resource/text key, speaker, duration, and real playback
   timestamp.
3. Resolve source text from the title's localization resources and map it to
   a compact Chinese translation table.
4. Draw subtitles directly from the event, with no microphone-style guessing.
5. Keep audio fingerprint matching only as a fallback for uncatalogued or
   resource-less audio (radio streams, missing event IDs, external audio).

## Observed Root Causes

1. **Radio lock churn**
   - Radio format `coast=0.8s` was shorter than one missed query interval.
   - Same-track relocks occurred every 1 to 3 seconds during normal playback.
   - Short 3 to 10 second station segments were vulnerable to 2-confirm delay.
   - Long talk segments such as `Weazel News` lost lock during low-landmark
     stretches, causing 20 to 30 second subtitle holes.

2. **Music gap flashes and missing lines**
   - Vocal tracks returned the song title whenever no lyric cue was active.
   - The title appeared in inter-line and instrumental gaps.
   - Music lock expired during low-landmark intervals, dropping several
     consecutive lyric cues before re-locking.
   - Some music tracks in the supplied LocalizationPlus database are genuinely
     sparse, especially instrumental songs.

3. **Mission/story dialogue coverage**
   - Events such as `FT_UP_MMRENT*`, `MTL_AMBUL*`, `IE_DUIT*`,
     `IE_STVEH*`, and `IE_UFOS*` arrive through the hooked speech-line callback.
   - These keys do not exist in any packaged Radio, Music, NPC, or Police
     subtitle database, so hook mapping intentionally returns no match.
   - This is a data-coverage gap, not an overlay or audio-capture failure.

4. **Overlay and capture**
   - The layered GDI+ overlay was verified above the running Vodka game and
     captured in live screenshots.
   - Auto loopback currently falls back to the default device after only
     3 seconds without signal, which includes long loading screens and loses
     process isolation under Vodka.

## Upgrade Workstreams

### P0. Game-Triggered Speech and Native Subtitle Pipeline

Status: discovery complete, implementation next

- [ ] Separate enqueue/preload callbacks from actual playback start. The
  current logs show batches of variants at the same millisecond; `played=1`
  alone is not proof that a line is audible.
- [ ] Inspect the `LinePlay` line/description/sound objects and nearby
  call stacks for native line IDs, subtitle keys, localization hashes,
  speaker IDs, durations, and a later "start playback" or subtitle event.
- [ ] Hook the game's subtitle/dialogue presentation path when located so
  subtitles can be derived from the same event the game uses.
- [ ] Resolve text keys against title localization data and build an offline
  compact `speech-lines` SQLite table (`line key -> zh/en`, duration, speaker,
  source hash).
- [ ] Feed direct event captions into the existing `CaptionLine` / overlay
  pipeline with exact start/end timestamps.
- [ ] Retain waveform matching as fallback only when no event key resolves.

Acceptance:

- A scripted/mission speech trigger displays in the same frame group as the
  game event (target P95 under 100 ms).
- No audio-window wait for mapped speech lines.
- Preload/queue events never cause phantom subtitles.
- Unmapped events are logged once as coverage gaps instead of being confused
  with capture failure.

### P0. Audio-Hash Lock State Machine (Fallback Path)

Status: in progress

- [x] Add `CompactMatcher::MatchWindowContinuation` for locked tracks.
- [x] Gate continuation by current track ID and predicted position jump.
- [x] Keep Radio, NPC, and Police locks for several missed queries.
- [x] Add high-confidence single-shot Radio lock/switch.
- [x] Extend Music lock retention through low-landmark sections.
- [ ] Validate lock continuity on live Vodka radio and talk segments.
- [ ] Add configurable per-channel coast/continuation metrics to trace logs.

Acceptance:

- Radio cues stay visible through at least 95% of in-database segments.
- No same-track re-lock gaps longer than 500 ms during normal playback.
- A confirmed station change replaces the previous track within 1.5 seconds.
- Music never flashes the track title in a vocal lyric gap.

### P1. Music Subtitle Semantics and Lyrics Continuity

Status: completed in code, live soak pending

- [x] Hide vocal subtitles during lyric gaps longer than 280 ms.
- [x] Hold the previous lyric across micro-gaps to avoid flicker.
- [x] Keep persistent title only for instrumental tracks.
- [x] Keep song metadata as an optional overline when channel labels are on.
- [x] Increase Music coast to 10 seconds to bridge missing matcher windows.
- [ ] Measure per-track missing-cue ratio and document database coverage.
- [ ] Add a diagnostics report that distinguishes "no cue" from "no lock".

### P1. Recognition Quality Tuning

Status: planned

- Add optional trace counters:
  - query attempts, accepted matches, continuation rescues, lock expiry;
  - votes, runner-up margin, age, predicted-vs-matched position error;
  - capture RMS/peak and process-vs-default loopback source.
- Tune Radio/NPC thresholds from live traces, not synthetic-only fixtures.
- Keep Police waveform verification strict to protect against false positives.
- Add regression tests for:
  - continuation match acceptance;
  - position-jump rejection;
  - high-confidence Radio fast switch;
  - silence reset and natural track-duration expiry.

### P1. Story Dialogue Coverage Data Pipeline

Status: discovery complete, implementation pending

The current packaged libraries do not contain the tutorial/story lines seen in
Vodka logs. This is the data source for the P0 event-first pipeline. Work
should proceed in this order:

1. Resolve event keys through title localization resources if an accessible
   context-to-text table exists in the Xbox 1.0.2.1 title package.
2. Hook the game's own subtitle presentation path to capture resolved text
   and timing directly, then translate via local localization tables.
3. Only if neither source is available, create an offline pipeline that
   records event keys + audio, runs offline ASR/alignment, and writes a compact
   verified `event-map` overlay. Runtime ASR remains out of scope.

Do not silently invent missing dialogue. Unmatched events must be logged as
coverage gaps and shown clearly in diagnostics.

### P1. Capture Robustness

Status: planned

- Increase Auto-mode silence grace from 3 seconds to cover game loading.
- Prefer process-tree loopback so desktop/browser audio cannot pollute matches.
- If Auto falls back to the default device, restart a process probe when the
  game world becomes active and switch back once signal is proven.
- Expose loopback mode and captured peak in settings status.

### P2. Overlay and Settings Polish

Status: core visual refactor completed

- [x] Movie-style title-free overlay with sans-serif bilingual hierarchy.
- [x] Full wrapping, layered shadow, configurable position and size.
- [x] Live preview, light/dark themes, high contrast, keyboard navigation.
- [x] Clancy and Vodka/LARP title-image support.
- [ ] Add active-caption diagnostics line to the status pane.
- [ ] Validate 1920x1080, 2560x1440, ultrawide, and 125/150% DPI.
- [ ] Soak-test long sessions for GDI resource stability and frame impact.

## Verification Matrix

1. `.\build.ps1`
2. `.\tests\run_all.ps1`
3. `.\tools\verify_ui.ps1`
4. `python .\tools\validate_install.py`
5. Live Vodka soak:
   - 10 minutes Radio;
   - 10 minutes Music;
   - 5 minutes NPC/Police;
   - compare log lock intervals and screenshots.
6. Deploy identical `gtasubs.asi` and `gtasubs.ini` to Clancy and Vodka.

## Release Gates

- No unexpected same-track re-lock gaps over 500 ms in Radio.
- No song-title flash in vocal lyric gaps.
- No missing in-database lyric cue caused by lock expiry.
- Overlay show/hide events logged and visually verified on Vodka.
- All native, UI, and install validation tests pass.
- Deployment hashes match for both host directories.
