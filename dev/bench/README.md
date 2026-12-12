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

## Limits

- CI runners are shared virtual machines; the spread column shows how
  much the rounds disagree. A change smaller than the spread is noise.
- FFmpeg's and dav1d's hand-written assembly picks AVX2 at run time in both
  builds; the compiler flag only changes compiled C code. That is why the
  difference is expected to be small, and what the benchmark checks.
- The runner's CPU is one data point; the summary names it.
