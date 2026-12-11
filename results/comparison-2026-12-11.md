# Paired replacement comparison — 2026-12-11

Retain same-price replacement storage reuse. The preselected primary metric,
median throughput for replace / 10,000 initial orders / seed 42, improved by
180.6–194.6% across four paired captures (2.81–2.95 times baseline). Every
candidate throughput sample exceeded every baseline sample on that workload:
21.265–25.247 versus 7.919–8.733 million commands/s. This exceeds the 10% target
and observed variation in this session. Pooled replacement p99 was 125 → 42 ns
in all four pairs; clock granularity limits interpretation of that latency ratio.
The decision applies to this synthetic workload, not a general market speedup.

## Identity and conditions

- Baseline: `224203a4100f38b666180ff97ab6c7095d77dc8b`.
- Candidate: `23079eaed9f179cc3eb59433e9d33d5ead583a29`.
- Both sources exported from those revisions into separate directories. The
  engine difference is the same-price replacement path; workloads, harness,
  validation and build settings are identical. No allocation instrumentation
  is linked into the timing executable. Historical captures remain unchanged.
- Apple M2 Pro / Mac14,9 / arm64, 6 performance + 4 efficiency cores, 16 GiB RAM;
  macOS 15.7.9 (24G830). Clang 23.1.5, LLVM revision
  `392dfff97d29b59d77e5cac6d4b6ef2585fe7117`; CMake 4.4.5, Unix Makefiles.
  Apple SDK 15.5 headers, system libc++ 1900.180.0 / libSystem 1351.0.0.
- Release, `-O3 -DNDEBUG -std=c++20`, sanitizers OFF, no LTO/native CPU flags.
  Shared toolchain supplies `-nostdinc++ -isystem <SDK>/usr/include/c++/v1`
  and `-isysroot <SDK>`. Warnings: `-Wall -Wextra -Wpedantic -Wconversion
  -Wsign-conversion -Wshadow`. Benchmark Release definition 1, sanitizers 0.
- AC power, battery 80% charging before and after; AC low power mode 0.
  Thermal/performance warning and CPU power status queries were unavailable;
  no assertion about thermal throttling is possible.
- All builds/tests finished before capture. One-second activity samples bracketed
  the captures: 84.54% / 81.86% aggregate CPU idle; load averages
  4.26/3.56/3.35 before and 4.16/3.56/3.34 after. Background `suggestd`, `maild`
  and Chrome helpers remained active. About 14 GiB RAM used, 2.8 GiB compressed;
  no swap-in/out change in the bracketing samples. No continuous monitoring,
  affinity, frequency lock, selected CPU core, or process isolation.

## Procedure and reproduction

All six [workloads](../docs/benchmark-workloads.md) run at 1,000 and 10,000
initial orders with seed 42. Each invocation has one full warmup per mode and
five fresh-book repetitions of throughput and separate latency sampling. Pair
order is baseline/candidate, candidate/baseline, baseline/candidate,
candidate/baseline. Within each pair, size 1,000 precedes 10,000; each executable
runs all six workloads in the existing harness order. There were 16 invocations,
96 workload groups and 480 measured throughput runs, with no discarded samples.

From a checkout containing both revisions and the installed toolchain:

```sh
mkdir -p build/comparison-baseline-source build/comparison-candidate-source
git archive 224203a4100f38b666180ff97ab6c7095d77dc8b | tar -x -C build/comparison-baseline-source
git archive 23079eaed9f179cc3eb59433e9d33d5ead583a29 | tar -x -C build/comparison-candidate-source
for variant in baseline candidate; do
  cmake -S "build/comparison-${variant}-source" -B "build/comparison-${variant}-release" -DCMAKE_BUILD_TYPE=Release -DORDER_BOOK_SANITIZERS=OFF -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/macos-local-llvm.cmake"
  cmake --build "build/comparison-${variant}-release" --parallel
  ctest --test-dir "build/comparison-${variant}-release" --output-on-failure
done
for pair in 1 2 3 4; do
  case "$pair" in 1|3) variants="baseline candidate" ;; *) variants="candidate baseline" ;; esac
  for size in 1000 10000; do
    for variant in $variants; do
      "./build/comparison-${variant}-release/order_book_benchmark" "$size" 42 5 > "comparison-${pair}-${variant}-${size}.txt"
    done
  done
done
```

Run the loops with a POSIX shell (`sh` or `bash`). Record host conditions again;
the December 6 battery-powered historical capture is not the comparison control.
Throughput includes event consumption/destruction, while latency times `process()`
with event emission and consumes results afterward. Setup, generation, invariant
scans and I/O remain outside timing. All outcomes and event digests are checked.

## Paired observations

M/s is million commands/s; each median and min–max describes five throughput
runs. Change is `(candidate median / baseline median - 1) * 100`, not a pooled
median across sessions. p99 and maximum are pooled all-command latency in ns
within one invocation. Per-operation p50/p95/p99/max and all repetitions are
preserved in the raw outputs linked below.

| Orders | Workload | Pair | Baseline M/s (min–max) | Candidate M/s (min–max) | Throughput change | p99 ns B → C | Max ns B → C |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1,000 | passive | 1 | 12.520 (12.371–12.598) | 12.333 (12.327–12.455) | -1.5% | 84 → 84 | 5208 → 5417 |
| 1,000 | passive | 2 | 12.416 (12.384–12.526) | 12.487 (12.377–12.539) | +0.6% | 125 → 84 | 4667 → 8167 |
| 1,000 | passive | 3 | 12.390 (12.352–12.526) | 12.467 (11.168–12.500) | +0.6% | 84 → 84 | 5084 → 5000 |
| 1,000 | passive | 4 | 12.403 (12.365–12.422) | 12.455 (12.320–12.487) | +0.4% | 84 → 84 | 5125 → 7958 |
| 1,000 | cancel | 1 | 10.610 (10.453–10.671) | 10.671 (10.549–10.724) | +0.6% | 125 → 125 | 208 → 209 |
| 1,000 | cancel | 2 | 10.652 (10.536–10.676) | 10.710 (10.629–10.748) | +0.5% | 125 → 125 | 167 → 208 |
| 1,000 | cancel | 3 | 10.601 (10.550–10.662) | 10.690 (10.615–10.729) | +0.8% | 125 → 125 | 167 → 208 |
| 1,000 | cancel | 4 | 10.601 (10.476–10.638) | 10.662 (10.615–10.714) | +0.6% | 125 → 125 | 209 → 292 |
| 1,000 | replace | 1 | 8.952 (8.949–8.996) | 27.057 (26.936–27.119) | +202.2% | 125 → 42 | 292 → 167 |
| 1,000 | replace | 2 | 8.721 (8.602–8.972) | 27.180 (27.149–27.211) | +211.7% | 167 → 42 | 250 → 208 |
| 1,000 | replace | 3 | 8.439 (7.997–8.769) | 27.242 (27.180–27.523) | +222.8% | 583 → 42 | 52833 → 167 |
| 1,000 | replace | 4 | 8.962 (8.872–8.969) | 27.554 (27.491–27.618) | +207.5% | 125 → 42 | 250 → 166 |
| 1,000 | aggressive | 1 | 7.448 (7.443–7.654) | 7.468 (7.264–7.675) | +0.3% | 167 → 167 | 333 → 291 |
| 1,000 | aggressive | 2 | 7.252 (7.242–7.455) | 7.479 (7.471–7.689) | +3.1% | 167 → 167 | 250 → 292 |
| 1,000 | aggressive | 3 | 7.691 (7.453–7.724) | 7.488 (7.398–7.700) | -2.6% | 167 → 167 | 291 → 292 |
| 1,000 | aggressive | 4 | 7.254 (7.246–7.455) | 7.478 (7.474–7.685) | +3.1% | 167 → 167 | 292 → 334 |
| 1,000 | sweep | 1 | 5.788 (5.731–5.801) | 5.808 (5.764–5.823) | +0.3% | 375 → 416 | 3791 → 1916 |
| 1,000 | sweep | 2 | 5.644 (5.633–5.660) | 5.682 (5.671–5.687) | +0.7% | 375 → 416 | 542 → 8959 |
| 1,000 | sweep | 3 | 5.565 (5.191–5.741) | 5.842 (5.689–5.842) | +5.0% | 375 → 375 | 1167 → 6541 |
| 1,000 | sweep | 4 | 5.637 (5.626–5.647) | 5.845 (5.834–5.860) | +3.7% | 417 → 375 | 4041 → 4458 |
| 1,000 | mixed | 1 | 7.806 (7.790–7.843) | 8.256 (8.235–8.328) | +5.8% | 375 → 416 | 1875 → 542 |
| 1,000 | mixed | 2 | 7.595 (7.435–7.623) | 8.432 (8.420–8.479) | +11.0% | 375 → 375 | 542 → 500 |
| 1,000 | mixed | 3 | 7.557 (7.481–7.579) | 8.436 (8.414–8.509) | +11.6% | 375 → 375 | 5042 → 9708 |
| 1,000 | mixed | 4 | 7.597 (7.583–7.640) | 8.667 (8.642–8.729) | +14.1% | 375 → 375 | 4250 → 541 |
| 10,000 | passive | 1 | 11.707 (11.487–11.863) | 11.941 (10.947–12.356) | +2.0% | 84 → 125 | 21875 → 68083 |
| 10,000 | passive | 2 | 12.298 (12.002–12.402) | 11.943 (11.666–12.247) | -2.9% | 84 → 84 | 17667 → 17667 |
| 10,000 | passive | 3 | 11.901 (11.710–12.335) | 11.945 (11.516–12.251) | +0.4% | 84 → 84 | 17958 → 16958 |
| 10,000 | passive | 4 | 12.007 (11.769–12.318) | 11.923 (11.706–12.053) | -0.7% | 84 → 84 | 17709 → 21500 |
| 10,000 | cancel | 1 | 9.798 (9.394–9.963) | 9.855 (8.632–9.927) | +0.6% | 125 → 208 | 292 → 11958 |
| 10,000 | cancel | 2 | 10.162 (10.143–10.499) | 10.197 (10.128–10.225) | +0.3% | 125 → 125 | 1792 → 292 |
| 10,000 | cancel | 3 | 10.166 (10.145–10.290) | 10.173 (10.114–10.174) | +0.1% | 125 → 125 | 250 → 4541 |
| 10,000 | cancel | 4 | 10.202 (10.127–10.220) | 10.196 (10.161–10.202) | -0.1% | 125 → 125 | 250 → 1042 |
| 10,000 | replace | 1 | 8.502 (7.919–8.520) | 25.047 (21.265–25.247) | +194.6% | 125 → 42 | 292 → 250 |
| 10,000 | replace | 2 | 8.476 (8.398–8.499) | 24.470 (24.223–24.477) | +188.7% | 125 → 42 | 4417 → 209 |
| 10,000 | replace | 3 | 8.514 (8.471–8.528) | 24.487 (24.452–24.510) | +187.6% | 125 → 42 | 9416 → 209 |
| 10,000 | replace | 4 | 8.716 (8.614–8.733) | 24.460 (24.228–24.480) | +180.6% | 125 → 42 | 1875 → 208 |
| 10,000 | aggressive | 1 | 7.267 (7.226–7.470) | 7.344 (7.161–7.669) | +1.1% | 167 → 167 | 4042 → 18833 |
| 10,000 | aggressive | 2 | 7.270 (7.252–7.461) | 7.667 (6.942–7.694) | +5.5% | 167 → 167 | 1792 → 4834 |
| 10,000 | aggressive | 3 | 7.257 (7.209–7.466) | 7.295 (7.271–7.509) | +0.5% | 167 → 167 | 1834 → 10041 |
| 10,000 | aggressive | 4 | 7.456 (7.428–7.630) | 7.300 (7.298–7.511) | -2.1% | 167 → 167 | 417 → 4125 |
| 10,000 | sweep | 1 | 5.604 (5.580–5.611) | 5.729 (5.477–5.765) | +2.2% | 375 → 417 | 5000 → 9875 |
| 10,000 | sweep | 2 | 5.592 (5.591–5.613) | 5.691 (5.659–5.803) | +1.8% | 375 → 375 | 10125 → 4750 |
| 10,000 | sweep | 3 | 5.603 (5.601–5.611) | 5.640 (5.604–5.785) | +0.7% | 375 → 375 | 10167 → 10125 |
| 10,000 | sweep | 4 | 5.621 (5.597–5.696) | 5.646 (5.621–5.660) | +0.4% | 375 → 375 | 10541 → 5375 |
| 10,000 | mixed | 1 | 7.497 (7.481–7.643) | 8.316 (8.289–8.403) | +10.9% | 375 → 375 | 4833 → 4166 |
| 10,000 | mixed | 2 | 7.490 (7.475–7.524) | 8.400 (8.373–8.540) | +12.2% | 375 → 375 | 9875 → 5291 |
| 10,000 | mixed | 3 | 7.496 (7.466–7.531) | 8.401 (8.385–8.625) | +12.1% | 375 → 375 | 5042 → 4291 |
| 10,000 | mixed | 4 | 7.539 (7.509–7.686) | 8.335 (8.328–8.389) | +10.6% | 375 → 375 | 9833 → 9458 |

## Regressions, noise and decision limits

Mixed throughput improves 10.6–12.2% at 10,000 orders and 5.8–14.1% at 1,000;
its 10,000-order p99 is unchanged at 375 ns. Gains outside replacement are not
uniform. Passive throughput declines 1.5% in the first small-book pair and
2.9%/0.7% in large-book pairs 2/4; aggressive declines 2.6%/2.1% in small-book
pair 3 / large-book pair 4; large-book cancel declines 0.1% in pair 4.
These are observed regressions, with changing signs across pairs; the data do
not establish a consistent causal slowdown or prove zero cost on other paths.

Tail regressions also remain visible: large-book pair 1 passive p99 84 → 125 ns,
cancel 125 → 208 ns and sweep 375 → 417 ns; small-book sweep pairs 1/2 and
mixed pair 1 go from 375 → 416 ns. Maximum latency worsens in multiple rows,
including passive 21,875 → 68,083 ns. Small-book baseline replace pair 3 has
p99 583 ns and max 52,833 ns. Nothing is filtered as an outlier. Short runs,
allocator/cache history, code layout and desktop scheduling may affect these
results. Four pairs in one brief session are not independent-session confidence
intervals. Clock-pair p50 is 0 ns and p99 is 42 ns in every invocation;
roughly 41–42 ns clock steps make nanosecond units different from nanosecond
precision. Overhead is not subtracted.

The large, consistent gain on the preselected workload supports retaining the
bounded special case despite these limitations. The tradeoff is an additional
same-price mutation path whose aggregate update and FIFO splice must preserve
validation, priority and iterator lifetimes. Price-changing replacement continues
through the original matching path. No API or contract change is needed.

## Verification and raw captures

All 12 CTest cases passed for both `local-llvm` and `local-llvm-sanitize`, and
for each fresh Release revision. No compiler warnings or ASan/UBSan findings.
An output audit verified all 96 groups and 480 throughput runs, recomputed
throughput rates and medians, checked ordered quantiles and pooled sample counts,
and compared outcomes, occupancy and checksums across every pair and variant.
The unchanged harness also checks invariants and digest equality between modes.

The manifest below records UTC start/end times and SHA-256 identities. Each raw
file preserves every reported repetition, operation distribution and clock sample
summary; it contains no individual latency samples.

| Capture | Start UTC | End UTC | SHA-256 |
| --- | --- | --- | --- |
| [comparison-2026-12-11-1-baseline-1000.txt](comparison-2026-12-11-1-baseline-1000.txt) | 2026-12-11T15:55:44.398021+00:00 | 2026-12-11T15:55:44.438150+00:00 | `038376b645e29e6329b093e44fb1364de3e786af0335afd78845d6c028fd9e2d` |
| [comparison-2026-12-11-1-candidate-1000.txt](comparison-2026-12-11-1-candidate-1000.txt) | 2026-12-11T15:55:44.438481+00:00 | 2026-12-11T15:55:44.477107+00:00 | `91595b6dd8a11113e78af71f54c0c3b7855f8c5cfad248144e750a73da2d7255` |
| [comparison-2026-12-11-1-baseline-10000.txt](comparison-2026-12-11-1-baseline-10000.txt) | 2026-12-11T15:55:44.477465+00:00 | 2026-12-11T15:55:44.872394+00:00 | `70d17feba54c5a267c18a517c1cb99264eaebb511e0446bda047691c2f57de80` |
| [comparison-2026-12-11-1-candidate-10000.txt](comparison-2026-12-11-1-candidate-10000.txt) | 2026-12-11T15:55:44.872867+00:00 | 2026-12-11T15:55:45.251506+00:00 | `73375df90d951354459825a39c894e6e8c5a41fd0308076f8dd49cb17226d69f` |
| [comparison-2026-12-11-2-candidate-1000.txt](comparison-2026-12-11-2-candidate-1000.txt) | 2026-12-11T15:55:45.252020+00:00 | 2026-12-11T15:55:45.291275+00:00 | `4ada9320f21ceb6581de1b812ea828f55def26642049ee5b7d45e3ed52bcafb4` |
| [comparison-2026-12-11-2-baseline-1000.txt](comparison-2026-12-11-2-baseline-1000.txt) | 2026-12-11T15:55:45.291607+00:00 | 2026-12-11T15:55:45.332281+00:00 | `441760a96b82736357fa0762ba7aa80e04b1b101ad0de709a32ed0ef96418d38` |
| [comparison-2026-12-11-2-candidate-10000.txt](comparison-2026-12-11-2-candidate-10000.txt) | 2026-12-11T15:55:45.332577+00:00 | 2026-12-11T15:55:45.703397+00:00 | `1e4630d3a2997cedcb822f51f9e0bd12e28c5187f3c46aaa9ebd63a908f62d07` |
| [comparison-2026-12-11-2-baseline-10000.txt](comparison-2026-12-11-2-baseline-10000.txt) | 2026-12-11T15:55:45.703772+00:00 | 2026-12-11T15:55:46.095376+00:00 | `90f34c2d666e01c8d60bca55bc9a5d0a8ba67350ce5973f3c5192b09d7d61830` |
| [comparison-2026-12-11-3-baseline-1000.txt](comparison-2026-12-11-3-baseline-1000.txt) | 2026-12-11T15:55:46.095748+00:00 | 2026-12-11T15:55:46.136606+00:00 | `60575911f485b577b4891cf4f285a35a4eada9b7fa99dab0df564c09a366f493` |
| [comparison-2026-12-11-3-candidate-1000.txt](comparison-2026-12-11-3-candidate-1000.txt) | 2026-12-11T15:55:46.136944+00:00 | 2026-12-11T15:55:46.175319+00:00 | `8525814ab37d7b3ae424ccfdfcf4180d730b1d0a386f85b44830d2b5d6c50dcd` |
| [comparison-2026-12-11-3-baseline-10000.txt](comparison-2026-12-11-3-baseline-10000.txt) | 2026-12-11T15:55:46.175633+00:00 | 2026-12-11T15:55:46.568366+00:00 | `21e93086fcd1fdbb4225a34bded99081aa69e1e9210dfeeeeea483ea631d8800` |
| [comparison-2026-12-11-3-candidate-10000.txt](comparison-2026-12-11-3-candidate-10000.txt) | 2026-12-11T15:55:46.568712+00:00 | 2026-12-11T15:55:46.941125+00:00 | `1c378be732d91008b7ac5964fde6ca6201ddb157d845fcaebafc9acca9feaf59` |
| [comparison-2026-12-11-4-candidate-1000.txt](comparison-2026-12-11-4-candidate-1000.txt) | 2026-12-11T15:55:46.941510+00:00 | 2026-12-11T15:55:46.979661+00:00 | `5c9bc8bdf3cf38e31fd1a54e8f5e9d544d920edafd5abeb5845dc9a05ee3be3b` |
| [comparison-2026-12-11-4-baseline-1000.txt](comparison-2026-12-11-4-baseline-1000.txt) | 2026-12-11T15:55:46.979950+00:00 | 2026-12-11T15:55:47.020532+00:00 | `51817c2a0b968a91c80e963c863a85e9d702158ca010b91130da3648f96f542a` |
| [comparison-2026-12-11-4-candidate-10000.txt](comparison-2026-12-11-4-candidate-10000.txt) | 2026-12-11T15:55:47.020795+00:00 | 2026-12-11T15:55:47.394405+00:00 | `94d27e0b90c6d88496a771ed0b7e310131f52c290d9fa58e4da0776f2adfed3d` |
| [comparison-2026-12-11-4-baseline-10000.txt](comparison-2026-12-11-4-baseline-10000.txt) | 2026-12-11T15:55:47.394742+00:00 | 2026-12-11T15:55:47.784236+00:00 | `b9636d3964165e180c98af1d6ec1f7fda188a45308c2c8c65b4317a7f1526c61` |

Executable SHA-256 identities:

- baseline: `c72e9ec4a16891f441c80823447895b97f52fd08c2ade1d461992bd1ddb65bcf`.
- candidate: `97e45e035a87eca75426ef6c5d15d9068ff19a9dd4673e99a324047948728435`.
