# libmpv build benchmark

The Windows package ships two builds of libmpv from the same mpv version:
`libmpv-2.dll` built for x86-64-v3 (AVX2) and `libmpv-fallback.dll` built for
baseline x86-64. At start-up the app loads the first on CPUs with AVX2 and the
second otherwise (`src/main.cpp`). Together they are about 96 MB of the ZIP.
This benchmark measures what the AVX2 build gains, to decide whether one
build would do.

## What it measures

`mpvbench` (`mpvbench.c`) loads a given libmpv at run time, plays a file with
no video or audio output as fast as it can (`vo=null`, `ao=null`, untimed,
no frame dropping, `hwdec=no`), and reports the wall time and the process's
CPU time from loading the file to its end. `run-bench.ps1` runs every
scenario with both builds, several rounds in alternating order, and prints
the median change of the AVX2 build against the baseline build, with the
spread over the rounds.

Software decoding is what the CPU build affects. The app's default is
hardware decoding ("copy"), where the GPU decodes and the CPU mostly copies
frames, so these numbers apply when the GPU cannot decode a codec (AV1 on
older GPUs, some HEVC 10-bit), when hardware decoding is turned off, and on
machines without a usable GPU decoder. Rendering runs on the GPU and is not
measured.

Scenarios (files from `make-media.sh`: ffmpeg's test pattern with moving
grain, at bitrates like real releases):

| Scenario | File |
| --- | --- |
| H.264 1080p, all threads and 1 thread | 30 s, 20 Mbit/s |
| HEVC 10-bit 1080p, all threads and 1 thread | 30 s, 12 Mbit/s |
| HEVC 10-bit 2160p | 15 s, 40 Mbit/s |
| AV1 10-bit 1080p | 30 s, about 8 Mbit/s |
| VP9 1080p | 30 s, about 8 Mbit/s |
| E-AC-3 5.1 downmixed to stereo and resampled to 44.1 kHz | 10 min, 640 kbit/s |

## Running it

In CI: run the `bench-libmpv` workflow (Actions → bench-libmpv → Run
workflow). It also runs on branch pushes that change this folder or the
workflow. The results are in the run's summary and in the `bench-results`
artifact (`results.csv` has every run).

Locally on Windows: make the files with `make-media.sh` (any system with
ffmpeg), build `mpvbench.c` (`cl /O2 mpvbench.c`), unpack both
`mpv-dev-*.7z` archives, then:

```powershell
./run-bench.ps1 -Bench ./mpvbench.exe -Media media -Primary <v3>/libmpv-2.dll -Fallback <x86_64>/libmpv-2.dll
```

`mpvbench.c` also builds on Linux (`gcc -O2 mpvbench.c -ldl`) for trying
it against a Linux libmpv.

## Results (2026-12-12)

mpv `20261108-git-55d3feb45c` (the version the package ships). Change =
x86-64-v3 build against the baseline build, median of the per-round ratios,
lowest and highest round in brackets; negative is better for x86-64-v3.

Run [49025859787](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/49025859787):
Intel Xeon Platinum 8370C (Ice Lake), 2 cores / 4 threads, 5 rounds.

| Scenario | Wall x86-64-v3 (ms) | Wall x86-64 (ms) | Wall change | CPU x86-64-v3 (ms) | CPU x86-64 (ms) | CPU change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| H.264 1080p | 4,611 | 4,664 | -0.3% (-2.0 to +1.9) | 16,312 | 16,281 | +0.2% (-1.7 to +2.7) |
| H.264 1080p, 1 thread | 11,245 | 11,333 | -0.5% (-1.3 to +1.2) | 11,328 | 11,328 | -0.6% (-1.5 to +1.7) |
| HEVC 10-bit 1080p | 6,169 | 6,350 | -2.9% (-3.3 to -1.1) | 18,688 | 18,984 | -1.8% (-2.8 to +0.7) |
| HEVC 10-bit 1080p, 1 thread | 14,428 | 14,731 | -2.8% (-9.8 to +4.0) | 14,438 | 14,766 | -3.2% (-8.6 to +4.3) |
| HEVC 10-bit 2160p | 7,756 | 9,278 | -1.2% (-16.4 to +26.4) | 25,781 | 26,453 | -1.2% (-3.6 to +1.4) |
| AV1 10-bit 1080p | 4,074 | 4,024 | +1.0% (-1.2 to +2.3) | 9,062 | 9,234 | -1.0% (-3.4 to +2.7) |
| VP9 1080p | 2,792 | 2,804 | +0.3% (-1.3 to +0.9) | 6,984 | 6,953 | +3.2% (-3.1 to +4.3) |
| E-AC-3 5.1 to stereo 44.1 kHz | 1,868 | 1,891 | +0.3% (-4.2 to +0.8) | 2,312 | 2,250 | +7.2% (-4.0 to +11.1) |

Run [49027541967](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/49027541967):
AMD EPYC 9V45 (Zen 5), 2 cores / 4 threads, 7 rounds.

| Scenario | Wall x86-64-v3 (ms) | Wall x86-64 (ms) | Wall change | CPU x86-64-v3 (ms) | CPU x86-64 (ms) | CPU change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| H.264 1080p | 3,301 | 3,390 | -2.2% (-17.3 to +1.7) | 11,609 | 11,859 | -2.2% (-4.0 to +0.1) |
| H.264 1080p, 1 thread | 8,846 | 9,037 | -2.5% (-4.1 to -1.2) | 8,906 | 9,016 | -2.4% (-4.8 to -0.7) |
| HEVC 10-bit 1080p | 3,917 | 3,933 | -0.1% (-2.3 to +0.8) | 11,469 | 11,312 | +0.8% (-0.8 to +5.6) |
| HEVC 10-bit 1080p, 1 thread | 9,287 | 9,536 | -2.5% (-6.1 to +3.4) | 9,328 | 9,594 | -2.8% (-5.5 to +2.8) |
| HEVC 10-bit 2160p | 4,293 | 4,276 | +0.8% (-0.7 to +1.2) | 15,531 | 15,531 | +0.7% (-1.8 to +2.5) |
| AV1 10-bit 1080p | 2,406 | 2,378 | +0.0% (-3.8 to +2.0) | 5,438 | 5,531 | +0.3% (-3.4 to +3.6) |
| VP9 1080p | 2,233 | 2,189 | +1.7% (-0.8 to +5.9) | 4,781 | 4,656 | +2.7% (-4.1 to +7.2) |
| E-AC-3 5.1 to stereo 44.1 kHz | 1,459 | 1,431 | +0.7% (-1.8 to +13.5) | 1,812 | 1,719 | +3.5% (-5.2 to +8.3) |

Every video run decoded the whole file with no dropped frames.

**Reading.** The AVX2 build is at most about 2–3% faster, and only in some
scenarios: HEVC 10-bit 1080p on the Intel runner, and single-threaded H.264
and HEVC on the AMD runner. Everything else is within the spread, in either
direction. That fits how the libraries work: the decoding loops pick AVX2 at
run time in both builds. Two rows have wide wall-time spreads, and CPU time
is the better measure there: on the Intel runner, HEVC 2160p wall times
grew from about 7 s to 9-12 s from round 3 on for both builds while CPU time
stayed at 25-27 s (the virtual machine got slower; this also makes that
row's two wall medians, 7,756 and 9,278 ms, look further apart than the
paired change of -1.2%); on the AMD runner, H.264 1080p had one slow round
for the baseline build (3,991 ms against about 3,300).

**Decision.** The owner chose to keep both builds (2026-12-12). The
baseline build alone would have saved about 47 MB of the ZIP and 124.5 MB
of disk (`libmpv-2.dll`; `libmpv-fallback.dll` is 121.6 MB); the AVX2 build stays for its small gain in software
decoding.

## Limits

- CI runners are shared virtual machines; the spread column shows how
  much the rounds disagree. A change smaller than the spread is noise.
- FFmpeg's and dav1d's hand-written assembly picks AVX2 at run time in both
  builds; the compiler flag only changes compiled C code. That is why the
  difference is expected to be small, and what the benchmark checks.
- The runner's CPU is one data point; the summary names it.
