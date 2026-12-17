# Data And Protocol Notes

## Native Runtime Path

The default native matcher reads the installed subtitle databases directly:

- Radio / Music / NPC: `*.postings.index.json` + mmap NPY arrays + SQLite tracks
- Police: `unified.postings.index.json` + mmap NPY arrays + SQLite tracks/identities
- Police reference PCM: decoded on demand from compressed DCT templates
- Subtitles: read on demand from `subtitle_cue`

No Python worker is started in the native path. The VASR protocol below is kept
only for the optional GameSub build 5 fallback.

The first mod version reuses the installed GameSub build 5 engine and its pinned
LocalizationPlus databases.

## Runtime Manifest

`gtasubs.asi` reads:

```text
<engineRoot>\GameSub\resources.json
```

It writes a filtered manifest beside it:

```text
<engineRoot>\GameSub\resources.gtasubsmod.json
```

Only sources enabled in `gtasubs.ini` are marked active. The original
`resources.json` is never modified. If NPC coverage data exists under
`<engineRoot>\data\coverage`, the active NPC subtitle path is rewritten to that
coverage database.

## Worker Protocol

The worker is launched as:

```text
GameSub\runtime\python.exe -X utf8 -u -B Bridge\worker.py GameSub resources.gtasubsmod.json
```

Audio frames are sent over standard input. Each frame has a 32-byte little-endian
header followed by its payload:

```text
offset  size  field
0       4     magic 0x52534156 ("VASR")
4       4     kind
8       8     sequence
16      8     pts in microseconds
24      4     payload byte length
28      4     reserved
```

Kinds used by the mod:

```text
1  JSON configuration payload
3  16 kHz mono f32le PCM payload
4  quit
5  stream gap
```

Standard output is newline-delimited JSON. Events currently consumed:

```text
resource_status
resource_error
error
caption
music
```

## Audio Source

The mod uses Windows WASAPI Process Loopback with the current `clancy.exe`
process ID and `PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE`. The requested
capture format is 11.025 kHz, mono, 32-bit float, matching the GameSub landmark
grid directly. Audio from unrelated desktop
applications is not included.

## Direct Event Map

`tools/build_event_map.py` builds `gtasubs-data/event-map.sqlite` from the
installed Radio, Music, and NPC track metadata plus the zh-Hans subtitle
databases.

Tables:

```text
tracks(audio_id, channel, title, duration)
cues(audio_id, a, b, src, zh)
keys(key, audio_id, rank)
pairs(key, audio_id, rank)
```

The Xbox 1.0.2.1 speech hook reads the two resource names from
`aud_speech_line_play_q`. `pairs` is queried first, then `keys`; a match loads
only that track's cues. No event map is preloaded into memory.

The current verified signature is:

```text
title image SizeOfImage = 0x0B06D000
aud_speech_line_play_q  = title + 0x1AA9BB0
entry                   = 41 57 41 56 41 55
```

The hook verifies the entry bytes before installing and does nothing when the
title build differs.

