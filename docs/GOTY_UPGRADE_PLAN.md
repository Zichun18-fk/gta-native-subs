# GTA Native Subs GOTY Upgrade Plan

## Product Goal

Make GTA Native Subs feel like a finished native subtitle system for the four
supported channels: **Radio, Music, NPC, and Police**.

The target is stable resource-driven subtitles first, waveform matching as a
fallback, clean cue timing, no gratuitous flashes, low overhead, and
predictable behavior on Clancy and Vodka.

Story/tutorial/mission dialogue localization and extra game localization
archives are intentionally out of scope. All work below applies only to the
four supported subtitle databases.

## Architecture Decision: Active Resource First, Waveform Fallback

Waveform/fingerprint recognition is reactive: it needs a 1-6 second audio
window, is sensitive to mix/EQ/overlap, needs confirmation, and can lose a lock
during quiet or low-landmark passages.

The game already exposes the playing audio wave resources in process memory:

- active wave pool objects
- a 1280-slot active mask
- per-slot total/current sample cursors and sample format
- bank directory entries and stem program headers

Decoding those slots gives the exact playing resource plus real playback
milliseconds. The runtime now uses that as the main path:

1. Scan active game wave slots on the native matcher worker.
2. Decode `speech` (`0xFF020001`) and `stem` (`0xFF250001`) resource keys.
3. Compute total duration and current position from the game cursor.
4. Look up `(mode, stream index, stream id, duration)` in a generated compact
   `wave-map.sqlite` derived from the installed Radio/Music/NPC/Police
   GameSub databases.
5. If the resource matches the current lock, refresh its position from the
   real cursor and hold the lock while the wave slot is active.
6. If there is exactly one unambiguous active resource for a channel, lock it
   directly without waiting for fingerprint confirmation.
7. Keep waveform matching active whenever no unambiguous resource match is
   available.

## Observed Root Causes

1. **Radio lock churn**
   - Radio format `coast=0.8s` was shorter than one missed query interval.
   - Same-track relocks occurred every 1 to 3 seconds during normal playback.
   - Short 3 to 10 second station segments were vulnerable to 2-confirm delay.
   - Long talk segments could lose lock during low-landmark stretches.

2. **Music gap flashes and missing lines**
   - Vocal tracks returned the song title whenever no lyric cue was active.
   - The title appeared in inter-line and instrumental gaps.
   - Music lock expired during low-landmark intervals and dropped lyric cues.

3. **NPC and Police resource latency**
   - Waveform matching can detect a speech clip only after enough of the
     window has played.
   - Speech-bank resources already carry `stream_index`, stream id, and exact
     cursor duration, so resource lookup can display without that wait.

4. **Overlay and capture**
   - The layered GDI+ overlay is verified above the running Vodka game.
   - Auto loopback falls back to the default device after 3 seconds without
     signal, which includes loading screens and loses process isolation.

## Upgrade Workstreams

### P0. Active Wave Resource Pipeline (Radio / Music / NPC / Police)

Status: implemented and live-validated on Vodka 0.7.7 (Xbox 1.0.2.1)

- [x] Verify Xbox `1.0.2.1` title image globals for the active wave pool,
      active mask, cursor array, and bank pool.
- [x] Verify cursor semantics: `field0 = total samples`,
      `field1 = current samples`; duration/position match GameSub timelines.
- [x] Decode speech-bank resources (`0xFF020001`) to
      `(stream index, stream id, duration)`.
- [x] Decode stem-bank resources (`0xFF250001`) to
      `(stream id, duration)`.
- [x] Build `tools/build_wave_map.py` and `wave-map.sqlite` (about 64 MB)
      with integer track IDs and exact-duration lookup.
- [x] Integrate `WaveAudioTracker` into `NativeMatchEngine`: direct cursor
      position refresh, conservative direct lock, waveform suppression while
      a resource lock is active, waveform fallback otherwise.
- [x] Live memory probe matched active stem slots to Music tracks
      (`bebef7a5`, `cc692393`, etc.) with millisecond duration agreement.
- [x] Live memory probe matched active speech slots to three Police tracks
      (`audio_acffa000_1e753831`, `audio_d8799000_19c6ad77`,
      `audio_16437000_1d3ee87a`).
- [x] Restart Vodka with 1.2.0 and verify end-to-end overlay output and log
      `Native wave lock` events for Music, Radio, NPC, and Police.
      Live session PID 19020 recorded 40 `Native wave lock` events
      (Music 1, Police 14, NPC 11, Radio 4 at audit time), all four overlay
      channels `0/1/2/3` shown, and exact Music cue alignment
      (`e51166a6` lock at 205.927 s -> cue 211.93-214.88 s).

Acceptance:

- A mapped Radio/Music track stays displayed through low-landmark passages
  and follows the game's stream cursor within 100 ms.
- A mapped NPC/Police speech clip appears from the active speech bank without
  waiting for waveform confirmation.
- Ambiguous or unmapped resources fall back to the existing waveform matcher.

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

Status: implemented in code, live soak pending

- [x] Hide vocal subtitles during lyric gaps longer than 280 ms.
- [x] Hold the previous lyric across micro-gaps to avoid flicker.
- [x] Keep persistent title only for instrumental tracks.
- [x] Keep song metadata as an optional overline when channel labels are on.
- [x] Increase Music coast to 10 seconds to bridge missing matcher windows.
- [ ] Measure per-track missing-cue ratio and document database coverage.
- [ ] Add a diagnostics report distinguishing "no cue" from "no lock".

### P1. Four-Channel Coverage Diagnostics

Status: planned

For mapped resource keys only, distinguish:

- resource playing with a subtitle cue
- resource playing with no cue at the current offset
- resource not present in the installed GameSub database
- resource ambiguous in the wave map and therefore left to waveform fallback

Do not add story localization extraction or extra game localization archives.

### P1. Capture Robustness

Status: planned

- Increase Auto-mode silence grace from 3 seconds to cover loading screens.
- Prefer process-tree loopback so desktop/browser audio cannot pollute
  matches.
- Restart a process probe when the game world becomes active and switch back
  once signal is proven.
- Expose loopback mode and captured peak in settings status.

### P2. Overlay and Settings Polish

Status: 1.3.0 three-zone visual refactor completed and live-validated

- [x] Movie-style title-free overlay with sans-serif bilingual hierarchy.
- [x] Full wrapping, layered shadow, configurable position and size.
- [x] Live preview, light/dark themes, high contrast, keyboard navigation.
- [x] Clancy and Vodka/LARP title-image support.
- [x] Split into left Music/Radio, right Police, bottom NPC zones with
      independent layered windows and restrained channel accents.
- [x] Load OPPO Sans Regular/Medium/Bold privately from
      `gtasubs-data\fonts`, with system sans-serif fallback.
- [x] Default to compact movie-style sizes and explicit source labels.
- [x] Redesign settings preview for all three zones and replace obsolete
      alignment controls with side-column and dialogue-height sliders.
- [x] Publish 1.3.0 demo, settings, and live Vodka screenshots.
- [x] Upgrade the installed native subtitle engine to
      Veyra-LocalizationPlus v2.2.5.9 (commit `297171f6d3`), validate the
      new compatibility DLL and four libraries, regenerate Wave/Event maps,
      and confirm live Music, Police, and NPC locks in Vodka.
- [ ] Add active-caption diagnostics line to the status pane.
- [ ] Validate 1920x1080, 2560x1440, ultrawide, and 125/150% DPI.
- [ ] Soak-test long sessions for GDI resource stability and frame impact.

## Verification Matrix

1. `.\build.ps1`
2. `.\tests\run_all.ps1`
3. `.\tools\verify_ui.ps1`
4. `python .\tools\validate_install.py`
5. `python .\tools\build_wave_map.py`
6. Live Vodka soak:
   - 10 minutes Radio;
   - 10 minutes Music;
   - 5 minutes NPC/Police;
   - compare log lock intervals and screenshots.
7. Deploy identical `gtasubs.asi`, `gtasubs.ini`, and generated
   `gtasubs-data\wave-map.sqlite` to Clancy and Vodka.
8. Real Clancy 1.2.0 launch check (deployment hash and host-load smoke already
   pass; Vodka live launch is verified).

## Release Gates

- No unexpected same-track re-lock gaps over 500 ms in Radio.
- No song-title flash in vocal lyric gaps.
- No missing in-database lyric cue caused by lock expiry.
- Wave resource locks produce exact cursor positions and never false-lock
  ambiguous resources.
- Overlay show/hide events logged and visually verified on Vodka.
- All native, UI, and install validation tests pass.
- Deployment hashes match for both host directories.
