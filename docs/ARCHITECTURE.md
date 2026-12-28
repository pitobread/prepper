# prepper — architecture

Audio forensics, loudness and beat-drift auditing, modeled after `cyanbox`
(`pitobread/cyanbox`). Built as `libprepper` so it can later merge into
cyanbox (or sit beside `beatthis` / DSP pipelines) without UI or
Rekordbox/ANLZ coupling. Linux/CachyOS, meson + ninja, C23, ffmpeg decoder
stack, SQLite cache, libebur128 loudness.

Deterministic and resumable: every scan is keyed on **content hash + size +
mtime**; a re-scan skips any module whose key is unchanged. Safe on gritty /
high-transient electronic music (≈174 BPM drum & bass, vinyl rips,
dubplates): the detectors are evidence-weighted confidence scores, never hard
claims, and each has a false-positive guardrail (§3).

## 1. Directory & build layout

```
prepper/
  meson.build              project, deps, -D_GNU_SOURCE, pkg-config export
  meson.options            beats-backend = stub|cyanbox, cyanbox-path
  include/prepper/
    prepper.h              version, error convention, PPFileKey
    decode.h               module 1 — decoder & metadata probe
    detect.h               module 2 — transcode & upscale detector
    clip.h                 module 3 — clipping & rip-health
    loudness.h             module 4 — LUFS / true-peak normalizer
    beats.h                module 5 — beat-grid wow/flutter auditor
    cache.h                SQLite cache (hash+size+mtime key)
    audit.h                orchestrator (file + library scan)
  src/
    internal.h/.c          FFT, Hann, RMS/peak, 4x true-peak FIR, onset flux,
                           tempo autocorrelation, Theil-Sen, sinusoid fit
    decode.c               ffmpeg open/probe/read (mono f32, native rate)
    detect.c               STFT spectrogram + 3 detectors
    clip.c                 clip runs, true peak, crest, DC, clicks/pops
    loudness.c             libebur128 I/LRA/TP + gain + optional render
    beats.c                drift math + provider dispatch
    beats_stub.c           standalone onset+autocorr grid (always built)
    beats_cyanbox.c        cyanbox adapter (built only with -Dbeats-backend=cyanbox)
    cache.c                SQLite schema, lookup/store/flag/lufs/drift
    audit.c                orchestration + recursive library scan
  cli/prepper.c            prepper audit|scan|lufs|beats|db
  tests/                   synth generators + one test per module
  docs/ARCHITECTURE.md     this file
```

`libprepper` is a static library with a clean public surface (`include/prepper`,
opaque handles, `int` returns / negative errno, the same convention as
cyanbox's `src/common/common.h`). No global state; each context owns its
state. The cyanbox merge seam is `beats_cyanbox.c`: it links cyanbox's
`cb_analysis` (`cb_analyse_beats` → `CBBeatResult`, and `cb_beats_hybrid` when
a Beat This! model is supplied) and expands the `CBGrid` tempo sections into
beat timestamps. It is compiled only when `-Dbeats-backend=cyanbox`, so the
default build is standalone.

Build:

```
meson setup build            # stub beats backend (default)
meson setup build -Dbeats-backend=cyanbox -Dcyanbox-path=../cyanbox
ninja -C build && meson test -C build
```

## 2. SQLite schema

One global database, default `~/.local/share/prepper/prepper.db`
(`pp_cache_default_path`). Versioned by `PRAGMA user_version`, WAL journal.

```sql
CREATE TABLE file_cache(
  id INTEGER PRIMARY KEY,
  path TEXT NOT NULL UNIQUE,
  content_hash TEXT NOT NULL,     -- SHA-256(head 4MiB ‖ tail 4MiB ‖ size)
  size INTEGER NOT NULL,
  mtime_ns INTEGER NOT NULL,
  scanned_at INTEGER NOT NULL,
  schema_ver INTEGER NOT NULL,
  decode_json TEXT, detect_json TEXT, clip_json TEXT,
  loudness_json TEXT, beats_json TEXT);

CREATE TABLE flag(                -- queryable findings
  id INTEGER PRIMARY KEY,
  file_id INTEGER NOT NULL REFERENCES file_cache(id) ON DELETE CASCADE,
  kind TEXT NOT NULL,             -- upscale|lowpass|clip|dc|click|drift|wow
  severity REAL NOT NULL,         -- 0..1 confidence
  evidence_json TEXT NOT NULL,
  created_at INTEGER NOT NULL,
  UNIQUE(file_id, kind));

CREATE TABLE lufs_target(         -- module 4 targets / gain metadata
  file_id INTEGER PRIMARY KEY REFERENCES file_cache(id) ON DELETE CASCADE,
  integrated_lufs REAL, lra REAL, true_peak_dbtp REAL,
  target_lufs REAL, gain_db REAL, headroom_db REAL, rendered_path TEXT);

CREATE TABLE drift(               -- module 5 metrics
  file_id INTEGER PRIMARY KEY REFERENCES file_cache(id) ON DELETE CASCADE,
  bpm REAL, bpm_detrended REAL, drift_bpm_total REAL,
  wow_cents REAL, flutter_cents REAL, periodic_r2 REAL,
  intentional_shifts INTEGER, phase_error_beats REAL, verdict TEXT);

CREATE TABLE scan_session(id INTEGER PRIMARY KEY, root TEXT,
  started_at INTEGER, finished_at INTEGER, files INTEGER, errors INTEGER);
```

Resumability: `pp_cache_lookup` matches on `path AND content_hash AND size AND
mtime_ns`; any changed field forces a re-scan of that module. `pp_cache_store`
upserts the row and writes one module's JSON column.

## 3. Algorithms, thresholds, guardrails

### Module 1 — Decoder & Metadata Probe (`decode.c`)
ffmpeg `avformat`/`avcodec`/`swresample`; best audio stream; resample to mono
f32 at the **native** rate (beatthis resamples to 22050 separately). Probe
reports sample rate, channels, duration, container/codec, nominal bitrate
(`codecpar->bit_rate` else container), and encoder tag from stream metadata
(`encoder`) with a VBR flag. Whole-file decode via `pp_decode_all`.

### Module 2 — Transcode & Upscale Detector (`detect.c`)
STFT: Hann 4096, hop 1024, magnitude spectrogram.
- **Low-pass shelf**: per-bin mean magnitude; the cutoff minimises the local
  band ratio mean(above)/mean(below) over ±4 bins, with the below band above
  the noise floor. Guardrails: the cutoff must be near a known lossy point
  (14.5–17.5 kHz or 18.5–20 kHz), the transition must be ≥6 dB/oct, and the
  cumulative energy above the cutoff must be ≤15% of total. A clean full-band
  signal has no sharp transition (rejected by the 6 dB rule); a synth low-pass
  that is not near a lossy cutoff is rejected by the proximity rule.
- **MDCT pre-echo**: high-band (>4 kHz) spectral-flux onsets; for onsets above
  3× the median flux, ratio of pre-onset (30 ms) to post-onset high-band
  energy. Flagged when the mean ratio is high and repeats across ≥20% of
  onsets.
- **SNR anomaly**: noise floor = 10th-percentile per-bin magnitude; SNR =
  signal-band (100 Hz–8 kHz) mean above it. A floor above −60 dBFS raises
  suspicion.
- Combined `confidence` weights shelf (0.5×conf) + pre-echo (0.3) + floor
  (0.2); `upscale_suspect` at ≥0.5. Evidence string in `note`.

### Module 3 — Clipping & Rip-Health (`clip.c`)
Measured on the **loudest 80%** of the track (first/last 5% skipped, quietest
10% by 1 s RMS excluded) so quiet intros/outros do not dilute it.
- Clip runs: ≥3 consecutive samples with |x| ≥ 0.98 that are flat (neighbour
  diff < 1e-3) — a flat top, not a steep sine peak.
- True peak: 4× oversampled 12-tap polyphase FIR (unity-DC-normalised), dBTP.
- Crest factor = peak − RMS (dB). DC offset = mean over the loud window.
- Clicks/pops: broadband one-sample discontinuity (|Δx| > 0.5) outside clip
  runs; a pop is a low-level DC step, a click a broadband jump. Vinyl crackle
  (low-level, random) stays under the 0.5 threshold and is not counted.

### Module 4 — LUFS / True-Peak Normalizer (`loudness.c`)
libebur128, modes I + LRA + true peak, mono. Integrated (gated), LRA, true
peak (linear → dBTP), max 3 s short-term tracked during the feed. Non-
destructive gain `gain_db = target − integrated` (default target −14 LUFS)
stored for cyanbox. Optional offline render applies the gain with a headroom
ceiling (default −1 dBTP): if the rendered true peak would exceed the
ceiling, the gain is scaled down so it never pumps. Output is 32-bit float WAV.

### Module 5 — Beat-Grid Wow & Flutter Auditor (`beats.c`)
Beat timestamps from a pluggable `PPBeatsProvider` (cyanbox or stub). From the
IBIs:
- Instantaneous tempo per interval; **Theil-Sen** robust linear detrend gives
  the tempo trend (`drift_bpm_total`) and the residual.
- Periodic modulation: least-squares sinusoid fits over the residual in the
  wow band (0.4–1.2 Hz) and flutter band (4–8 Hz); amplitude converted to
  cents, best R² kept.
- Intentional shifts: step changes in the detrended tempo > 3% sustained over
  ≥2 intervals (separated from periodic modulation by the detrend).
- Phase error: ∫(bpm(t)/bpm₀ − 1)dt over the track, in beats — what a deck
  playing at the median tempo accumulates. Verdict: `drift` if |phase| > 0.5
  beat, else `wow` (>15 c), `flutter` (>10 c), `shifts`, else `stable`.

## 4. Public API (abridged)

```c
/* decode */
int  pp_decode_open(PPDecode **, const char *path);
const PPDecodeInfo *pp_decode_info(const PPDecode *);
int64_t pp_decode_read(PPDecode *, float *out, int64_t nb);
int  pp_decode_all(const char *path, float **mono, int64_t *nb, int *rate);

/* detect / clip / loudness: *_file(path, out) and *_mono(pcm, nb, rate, out) */
int  pp_detect_file(const char *, PPDetectResult *);
int  pp_clip_file(const char *, PPClipResult *);
int  pp_loudness_file(const char *, const PPLoudnessOptions *, PPLoudnessResult *);

/* beats */
const PPBeatsProvider *pp_beats_default_provider(void);
int  pp_beats_grid(const PPBeatsProvider *, const char *, PPBeatGrid *);
int  pp_beats_drift(const PPBeatGrid *, PPDriftResult *);

/* cache */
int  pp_cache_open(PPCache **, const char *path);   /* NULL = default */
int  pp_cache_lookup(PPCache *, const PPFileKey *, char **decode, ... );
int  pp_cache_store(PPCache *, const PPFileKey *, const char *module, const char *json);

/* audit */
int  pp_audit_file(const char *, const PPAuditOptions *, PPCache *, PPAuditReport *);
int  pp_audit_scan(const char *root, PPCache *, const PPAuditOptions *, cb, void *);
```

## 5. Tests

Synthetic media only (no fixtures): sine sweep, clipped WAV, white-noise
128k→FLAC upscale, drifting-BPM metronome, and a directly-built ramping beat
grid. One executable per module under `tests/`, run by `meson test`.