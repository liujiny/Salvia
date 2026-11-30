# Merge of danibiker main

The fork baseline was `b19109ed1`. Upstream was `bd7a0567a`. The merge retains both parent histories.

The frontend follows upstream's split state manager, CJK menu support, 50 Hz selection and frame scheduling. It retains per-game option restoration, the Xbox indexed framebuffer path and the CV1000 replay and pause diagnostics. SDL keeps the existing texture ring and CV1000 GPU lifetime hooks. CPU writers use the ring's lock discipline, while the frontend keeps upstream's frame scheduling. Refresh changes use the same GPU-safe reset path as a VSync change.

The CV1000 blitter and SH-3 timer-wait code come from the hardware-tested fork. The release driver build guards the diagnostic PC array and its writes consistently. The upstream Raiden II driver and its Seibu sound state implementation are used together. The fork's older Raiden II backport is available through the first merge parent. The upstream PGM renderer retains the post-load tilemap invalidation.

The state manager uses the FBNeo stream callback to preserve fixed memory use for large states. It validates the compressed state before restoration and writes a complete temporary file before replacement. File-path overrides support the existing fixed-frame replay and save capture.

Validation commands from the repository root

- `python3 libretro/FBNeo/tests/frontend_state/run.py` passed the 151 MiB stream, gzip validation, failure, fallback and shutdown cases.
- `python3 libretro/FBNeo/tests/epic12_staging_columns/run.py` passed 512 randomized pixel and guard comparisons.
- `python3 libretro/FBNeo/tests/ymz770_sequencer/run.py` passed all five sequencer tests.

The existing 14,000-frame result in `cv1k-sh3-music-20261129.md` identifies the pre-merge executable. The merge has no new Xbox 360 replay measurements.
