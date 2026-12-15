# iamfplay

Open-source IAMF (Immersive Audio Model and Formats) player for Linux: decodes
raw `.iamf` or MP4 (plain and fragmented) with the AOMedia reference decoder and
plays through PipeWire, binaural by default. This is the playback half of an open Dolby Atmos alternative — the
format, decoder and renderer are AOMedia's; this is the missing Linux sink.

```
iamfplay file.iamf                      # binaural to the default sink
iamfplay movie.mp4                      # MP4 / fMP4 works the same way
iamfplay file.iamf --layout 7.1.4       # render to speakers
iamfplay file.iamf --target my-sink     # pick a PipeWire sink by node name
iamfplay file.iamf --out out.wav        # write a WAV instead of playing
```

Options: `--binaural` (default), `--ss N` (sound system 0–14), `--layout
mono|stereo|5.1|5.1.2|5.1.4|7.1.4`, `--bits 16|24|32`, `--rate HZ` (default
48000), `--mix ID`, `--start SEC`, `--target NODE`, `--out FILE.wav`.

While playing, stdin takes one command per line: `p` pause/resume, `s SEC`
(or `seek SEC`) seek, `q` quit. `--progress` also prints `DUR <seconds>` and
`PAUSED`/`RESUMED` lines on stderr.

Seek goes to the nearest IAMF frame: raw streams are indexed once at start
(a scan of the OBU headers — one frame is a temporal delimiter plus its
frame OBUs, or one OBU of each audio-frame type when there is none), MP4
skips packets through libiamf's demuxer. The decoder is re-created at the
target, so the first frame after a seek is a short resync fade-in (~20 ms)
and the first ~0.5 s of rendered content converges on the original.

## GUI

```
./iamfgui.py            # or: iamfgui
```

A Qt window: pick a file, choose layout and output sink, Play/Stop, Pause
(Resume), a seek slider and a clock (`elapsed / total` — the slider enables
once `iamfplay` reports the duration), and the decoder's log. `desktop/` holds
the launcher entry and icon:

```
install -Dm644 desktop/iamfplay.desktop ~/.local/share/applications/iamfplay.desktop
install -Dm644 desktop/iamfplay.svg \
  ~/.local/share/icons/hicolor/scalable/apps/iamfplay.svg
update-desktop-database ~/.local/share/applications
kbuildsycoca6
```
 It only spawns `iamfplay --progress` and
reads its stderr, so the CLI stays the single implementation. Needs PySide6
(system package) — the shebang is `/usr/bin/python3` for that reason.

## Bundled samples

Installed to `/usr/share/iamfplay/` and listed in the GUI's Sample menu. All
are original synthesis (royalty-free) from `samples/make-*.py` except the
AOMedia conformance vector:

| File | Size | Content |
|---|---|---|
| `sample-object.iamf` | 329,395 B | 10 s, 1OA: plucked arpeggio orbiting every 5 s at 40° up |
| `sample-object-duet.iamf` | 395,095 B | 12 s, 1OA: two arpeggios counter-rotating at ±25° / −10° |
| `sample-object-3oa.iamf` | 1,560,928 B | 12 s, 3OA (16 ch): chimes orbiting every 6 s, sweeping ±35° elevation |
| `sample-object-waltz.iamf` | 394,926 B | 12 s, 1OA: a 3/4 waltz (bass + two light beats) tracing a figure-8 — 95° left-right swing, ±35° up-down bob |
| `sample-object-rain.iamf` | 1,472,792 B | 12 s, 3OA (16 ch): 90 band-limited noise droplets at fixed 3D directions — many static objects, no single mover |
| `sample-7.1.4.iamf` | 992,297 B | 12 s, 7.1.4: source steps round the ring while a tone alternates front/back overhead |
| `sample-5.1.iamf` | 513,449 B | 12 s, 5.1: arpeggio walks L R C Ls Rs over a pad, steady LFE |
| `sample.iamf` | 32,309 B | AOMedia conformance vector (short stereo, known reference render) |

Regenerate an object sample with its script, then encode the WAV with the
matching iamf-tools template: `samples/make-object-waltz.py` ->
`/tmp/owaltz/waltz_FOA.wav` (`1OA_opus.textproto`), `samples/make-object-rain.py`
-> `/tmp/orain/rain_TOA.wav` (`3OA_opus.textproto`).

## Making an IAMF from a movie

```
./mkiamf movie.mkv            # -> movie.iamf next to it
./mkiamf movie.mkv out.iamf
./mkiamf song.flac out.iamf   # audio-only works too (wav flac mp3 m4a ogg opus aac)
./mkiamf ~/Downloads          # whole folder, recursive
./mkiamf -j 4 ~/Downloads     # ... 4 encodes at a time
```

Batch mode walks the whole folder and converts anything with an audio stream
that ffmpeg can read — any container, video or audio only, no extension
needed — skipping files that are not media and any file that already has a
`.iamf` beside it (so it resumes), keeping going after a failure (each one
printed as `FAILED: <file> :: <reason>`, from ffmpeg's or the encoder's own
error), and ending with `batch: N converted, N skipped, N failed` (exit 1 if
anything failed). `-v` / `--verbose` also dumps the full encoder log (and
ffmpeg's output on an extract failure) for each failed file.
`-j N` runs N encodes concurrently (default `nproc`); each job gets its own
temp dir, so the only shared resource is CPU.

Picks the track with the most channels, extracts 24-bit/48 kHz WAV, and encodes
with iamf-tools. Layout picks the template (stereo / 5.1 / 5.1.2 / 7.1.4);
anything else is downmixed to 5.1. Needs `encoder_main` built (below).

## Build

Needs libiamf built first (see below), then:

```
cmake -S . -B build -G Ninja && ninja -C build
./test.sh          # decodes a conformance vector, asserts SNR > 100 dB
```

## Building libiamf (the fiddly part)

```
git clone --depth 1 https://github.com/AOMediaCodec/libiamf
cd libiamf && git submodule update --init --depth 1     # oar renderer
```

Two upstream breakages to work around:

1. The OAR renderer fetches **pffft from bitbucket**, which no longer serves
   anonymous git. Use the GitHub mirror at a commit that still has `pffft.c`
   at the repo root:
   ```
   git clone https://github.com/marton78/pffft && git -C pffft archive 2a19584 | tar -x -C ../pffft-v1
   ```
2. gcc 16 + `-fPIC` rejects pffft's `always_inline` ("body can be overwritten
   at link time"). Configure with `-DCMAKE_C_FLAGS=-fno-semantic-interposition`.

```
cmake -S code -B code/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DIAMF_TEST_TOOL=ON -DFETCHCONTENT_SOURCE_DIR_PFFFT=$PWD/../pffft-v1 \
      -DCMAKE_C_FLAGS=-fno-semantic-interposition
ninja -C code/build
```

## Design

- `src/main.c` — argument parsing, MP4-vs-raw sniffing (`ftyp` at offset 4),
  and the two decode loops.
- `mkiamf` — the movie → `.iamf` wrapper (ffmpeg extract + iamf-tools encode).
- `iamfgui.py` — Qt front-end; spawns `iamfplay --progress`, reads `POS`/`DUR`
  lines for the clock and slider, and writes `pause`/`seek SEC` to its stdin.
- `src/sink.c` — output backends behind one struct: a PipeWire stream
  (thread loop, RT process callback) and a WAV writer for tests. The two share
  a single-producer/single-consumer byte ring; the producer polls when full so
  the RT callback never takes a lock.
- Decoding and rendering (including binaural) are libiamf's; nothing is
  reimplemented here. MP4 demuxing compiles libiamf's own reader
  (`test/tools/iamfdec/src/mp4*.c`) straight from the source tree — no copy,
  no ffmpeg.

## Not done yet

- Head tracking from a real IMU, HRTF personalisation.
