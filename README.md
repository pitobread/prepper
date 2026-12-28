# prepper

Audio forensics, loudness and beat-drift auditing for Linux, modeled after
[cyanbox](https://github.com/pitobread/cyanbox). Built as `libprepper` for a
future cyanbox merge — no UI, no Rekordbox/ANLZ coupling.

Five modules: decoder & metadata probe (ffmpeg), transcode/upscale detector
(STFT shelves, pre-echo, SNR), clipping & rip-health analyzer, LUFS/true-peak
normalizer (libebur128, EBU R128 / BS.1770), and beat-grid wow/flutter
auditor (pluggable provider: cyanbox or standalone stub). Results cached in
SQLite, resumable on content hash + size + mtime.

## Build

```
meson setup build
ninja -C build
meson test -C build
```

With the cyanbox beat backend:

```
meson setup build -Dbeats-backend=cyanbox -Dcyanbox-path=../cyanbox
```

## CLI

```
prepper audit <file|dir>...   full audit (decode+detect+clip+lufs+beats)
prepper scan <dir>            batch scan a library root into the cache
prepper lufs <file>           integrated loudness / true peak
prepper beats <file>          beat grid + drift report
prepper db                    cache location
  --target-lufs <lu>  --headroom <db>  --db <path>  --no-cache
```

See `docs/ARCHITECTURE.md` for the layout, SQLite schema, algorithms,
thresholds and false-positive guardrails.