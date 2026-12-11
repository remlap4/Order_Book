# Allocation profile and proposed experiment

The measured bottleneck selected for investigation is storage allocation churn
on same-price replacement: an unchanged order incurs three allocations and three
deallocations even though occupancy and price levels remain constant. Two of
those allocation pairs rebuild storage that could retain its existing ownership.
This identifies avoidable work; it does **not** establish that allocation dominates
CPU time or that removing it will improve throughput by a particular amount.

## Measurement

[Raw counts](../results/allocation-profile-2026-12-07.txt) were captured on
2026-12-07 from engine/workload revision
`f19e1043e87a50034381b3b35364c2a557aa5158`, with only the new diagnostic target
and documentation added. Engine and timing harness sources are unchanged.
Host: Apple M2 Pro, arm64, macOS 15.7.9 (24G830); Clang 23.1.5, CMake 4.4.5,
Apple SDK headers/system libc++. Fresh Release build with `-O3 -DNDEBUG`,
C++20, no LTO, and sanitizers off, using the same toolchain as the
[baseline](../results/baseline-2026-12-06.md).

The standalone `order_book_allocation_profile` replaces ordinary global C++
`new`/`delete` with counted malloc/free calls. Counters are enabled only around
each `process()` call, event inspection and event-vector destruction. Inspection
uses scalars and allocates nothing. Generation, initial-book setup, invariant
scans, output and final book destruction are excluded. Consequently cancellations
can free nodes allocated before counting began; passive workloads retain nodes
after counting ends. Bytes are cumulative requested sizes, not retained memory,
allocator usable sizes or peak RSS. C allocation, over-aligned allocation and
allocator-internal bookkeeping are excluded; current engine containers use
ordinary alignment. The tool is single-threaded, changes allocator entry points,
and throws on allocation failure; it is not a production allocator or timing tool.

All six existing workloads run at both sizes with seed 42. Checks verify accepted
commands, fills, traded quantity, occupancy bounds/final count and final storage
invariants. The regular differential suite separately checks exact event/state
semantics. Two Release invocations produced identical counts; the sanitizer
invocation also matched. Sanitizers validate the diagnostic but are not used for
performance conclusions.

| Workload | Commands at 10,000 initial orders | Allocations | Requested bytes | Deallocations |
| --- | ---: | ---: | ---: | ---: |
| passive | 10,000 | 30,001 | 1,485,736 | 10,001 |
| cancel | 10,000 | 10,000 | 480,000 | 30,020 |
| replace | 10,000 | 30,000 | 1,280,000 | 30,000 |
| aggressive | 20,000 | 60,000 | 3,440,000 | 60,000 |
| sweep | 40,000 | 150,000 | 9,360,000 | 150,000 |
| mixed | 60,000 | 175,000 | 9,440,000 | 175,000 |

The 1,000-order replacement row likewise has exactly 3 allocations and 128
requested bytes per command. Source inspection explains the count: `process()`
allocates its acknowledgement vector, then `BookStorage::erase()` destroys the
ID-index node and FIFO node, and `insert()` recreates both. This workload changes
neither price nor quantity and never empties a level; no new price-level node or
hash growth is needed. The 48-byte acknowledgement allocation also appears as
the sole allocation in cancellation. The remaining 80 requested bytes per
replacement are storage churn, not evidence of an 80/128 share of execution time.

## Preselected optimization hypothesis

For a validated replacement whose price equals its existing price, retain the
ID-index entry and list node, update remaining quantity and the level aggregate,
and splice the node to the back of its current FIFO. Same-price replacement
cannot newly cross the uncrossed resting book. Keep the existing path for price
changes and crossing replacements. A singleton or already-last node must also
work, and unchanged fields or quantity reduction must still lose time priority.
Allocate the acknowledgement and finish all rejection/sequence checks before
mutation, preserving the public failure contract.

Hypothesis: avoiding two allocation/deallocation pairs and repeated index work
will improve median throughput by at least 10% on **replace, 10,000 initial
orders, seed 42**, measured by the unchanged `order_book_benchmark` throughput
mode. Expected allocation diagnostic outcome on this workload is one allocation
per command instead of three. The candidate now implements this storage reuse path; the [paired comparison](../results/comparison-2026-12-11.md) now records
throughput, latency, regressions and the decision to retain it.

Compare uninstrumented baseline and candidate Release executables with identical
compiler, flags, workloads, power mode and background conditions. Use one warmup
per mode and at least five fresh-book repetitions; repeat paired baseline/candidate
captures to assess desktop noise. Preserve every run and compare median commands/s
as the primary metric, with pooled p99 latency secondary. Report all six workloads
at both sizes, especially mixed traffic, rather than selecting another metric
if the primary result disappoints. The historical replacement median is 8.378 M
commands/s with a 7.311–8.753 M range, so a fresh comparable baseline is necessary.
Retain the clearer baseline if gains do not exceed observed noise; disclose any
regressions and added special-case complexity. All correctness and sanitizer
gates must pass before comparing performance.

## Reproduce and verify

With the toolchain installed as in the [build instructions](instructions.md):

```sh
cmake -S . -B build/profile-release -DCMAKE_BUILD_TYPE=Release -DORDER_BOOK_SANITIZERS=OFF -DCMAKE_TOOLCHAIN_FILE=cmake/macos-local-llvm.cmake
cmake --build build/profile-release --parallel
./build/profile-release/order_book_allocation_profile > /tmp/allocation-profile.txt
./build/profile-release/order_book_allocation_profile > /tmp/allocation-profile-repeat.txt
cmp /tmp/allocation-profile.txt /tmp/allocation-profile-repeat.txt
ctest --preset local-llvm
ctest --preset local-llvm-sanitize
```

Both configured/built presets passed all 12 CTest cases, including the allocation
diagnostic, with no compiler warnings or ASan/UBSan findings. SHA-256 identities:

- Raw result: `ca31c49a0a191c0d1c59cca2e17fa4baefd323661957ffa21b9a52d23360d8d0`
- Release diagnostic: `d77f34a7784d10bfe1ebf93d3b4946d8214f14ae251f6b6a5174206a2651f438`

## Candidate implementation and comparison identity

The candidate reuses the existing FIFO node and ID entry for validated same-price
replacements, after acknowledgement allocation. Quantity changes update the
aggregate before a same-list splice to the tail. Singleton and already-tail
orders are valid splice cases; price changes retain the original matching path.
Tests cover both sides, every queue position, unchanged/decreased/increased
quantity up to the per-order maximum, event sequencing and subsequent cleanup.
The existing rejection, capacity, differential and sanitizer suites also apply.

The unoptimized source is preserved at revision
`224203a4100f38b666180ff97ab6c7095d77dc8b`. Use that revision in a separate source
and build directory for a fresh baseline comparison; do not rely on a previously
built executable whose sources may have changed. Workloads, timing harness and
compiler settings are unchanged. Historical result files remain untouched.
The preselected metric and paired measurement procedure above still apply;
allocation reduction alone is not a throughput or latency result.
