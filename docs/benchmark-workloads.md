# Deterministic benchmark workloads

`order_book_workload_report` prints construction metadata and expected outcomes
for six synthetic workloads at 1,000 and 10,000 initial live orders, seed 42:

```sh
./build/local-llvm/order_book_workload_report
```

This executable does not time operations. Release measurements are available in
the [baseline capture](../results/baseline-2026-12-06.md). The reusable `benchmark::generate(kind, initial_size, seed)` API
returns owned setup and workload command vectors, ready for separate setup and
execution. Setup must run once on a fresh book before each workload execution;
its events are not included in reported workload counts. Generation, setup,
reporting, and correctness scans belong outside timed regions.

## Construction and expected outcomes

Setup inserts IDs 1 through N with quantity 10, alternating buy and sell. Each
side has ten equally populated levels: buys at 900–909 ticks and sells at
1100–1109 ticks. The initial book therefore has 20 levels and quantity 10N.
No setup command trades or rejects. The API accepts multiples of 20 from 20
through 10,000 and rejects other sizes or unknown workload kinds before building
the stream. The small supported sizes enable inexpensive reference checks.

A seeded `std::mt19937_64` and explicit Fisher–Yates permutation determine the
visit order of the N initial IDs. Raw generator values map by modulo; this is
repeatable across standard libraries, with slight modulo bias. Matching cycles
also use generator bits to choose maker side. Prices and quantities follow the
fixed construction below; this is not an empirical market distribution.

| Workload | Workload commands | Expected fills / traded quantity | Live-order range; final count |
| --- | --- | --- | --- |
| passive | N adds at the shuffled initial orders' prices/sides, fresh IDs | 0 / 0 | N–2N; 2N |
| cancel | N cancels in shuffled ID order | 0 / 0 | 0–N; 0 |
| replace | N unchanged price/quantity replacements in shuffled ID order | 0 / 0 | N; N |
| aggressive | N cycles: one maker add, one fully crossing taker add | N / 10N | N–(N+1); N |
| sweep | N cycles: three maker adds at distinct levels, one sweeping taker add | 3N / 30N | N–(N+3); N |
| mixed | Per shuffled ID: cancel, re-add, unchanged replace, matching cycle; N/2 cycles of each matching type | 2N / 20N | (N−1)–(N+3); N |

A one-maker cycle adds quantity 10 at 1000. A three-maker cycle adds quantity 10
at 1000, 999, 998 for buys or 1000, 1001, 1002 for sells. The opposite taker has
limit 998 for sells or 1002 for buys and quantity 10 or 30 respectively. All
makers fill completely at their resting prices; takers never rest. Background
liquidity remains untouched. Matching IDs are fresh, monotonically increasing;
the mixed cancel/re-add deliberately reuses the removed ID.

Aggressive commands are 2N adds, sweep commands are 4N adds. Mixed commands are
4N adds, N cancels, and N replaces (6N total); these counts include replenishment.
All workload commands are accepted, none rejected. Event count is command count
plus fill count. Occupancy is sampled at command boundaries including the initial
state. Only passive grows and cancel drains; neither is labeled steady state.
The other workloads preserve final depth, though replace and mixed change FIFO
order. Passive doubles every initial level's quantity and count; cancel empties
the book. Mixed maintains bounded occupancy by replenishing within each cycle.

The report includes seed, initial size and level count, command count, exact
operation mix, expected accept/reject/event/fill counts, traded quantity, and
minimum/maximum/final live count. Counts define proportions without rounding.
The vectors contain N setup commands plus the workload command count above;
byte size depends on the compiler's `Command` representation. Event-vector
allocation and emission remain part of normal `OrderBook::process()` behavior.

## Verification and limitations

`benchmark_workloads` runs through CTest. It checks repeatable command fields,
seed variation, input bounds, initial depth, event sequencing, operation mix,
fills, quantity, occupancy extrema, final depth, and storage invariants. All six
workloads run at both planned sizes. Small versions run with seeds 0, 42, and
UINT64_MAX, comparing every event and depth against the independent reference
model and checking invariants after every command.

These controlled workloads isolate common paths, including successful
cancellation, replacement priority reset, full matching and replenishment.
They do not model realistic arrival distributions, partial executions, rejected
traffic, or crossing replacements; those semantics have separate correctness
tests. The baseline capture records the environment and observed variation.


## Timing harness

Build an optimized executable without sanitizers (local LLVM installation as
specified in the [build instructions](instructions.md)):

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release -DORDER_BOOK_SANITIZERS=OFF -DCMAKE_TOOLCHAIN_FILE=cmake/macos-local-llvm.cmake
cmake --build build/release --parallel
./build/release/order_book_benchmark
./build/release/order_book_benchmark 1000 42 5
```

With no arguments, all six workloads run at both 1,000 and 10,000 initial orders,
seed 42, five measured repetitions per mode. Optional positional arguments select
initial size, unsigned 64-bit seed, and repetitions (5–100). Size must be a
multiple of 20 in [20,10000]. Each workload is generated once. One full warmup
per mode precedes measurements. Every warmup and measured pass constructs a
fresh book and replays identical setup outside timing, resetting sequence and
FIFO state. Modes alternate throughput then latency in each repetition.

Throughput uses one `steady_clock` pair around the entire command stream. It
includes engine dispatch, allocation/emission of owned events, all-field event
digest/counters, live-count queries, and event-vector destruction. It excludes
book construction/setup/destruction, generation, parsing, formatting, I/O, and
invariant scans. Thus this is throughput with a synchronous checking consumer;
consumer cost is not subtracted or described as engine-only throughput.

Latency uses a separate pass with a clock pair around each `process()` call.
Every command is sampled, including replenishment. Event allocation/emission is
included; digest/counters, sample storage, live queries and event destruction
occur after the ending timestamp. Sample vectors reserve space before execution.
These activities can still affect the next command's cache/allocator state.
Latency is grouped by add/cancel/replace (output operation 0/1/2); aggressive
and sweep add samples include passive replenishment as well as takers. Pooled
all-operation samples reflect the command mix, not fills as separate operations.

The header reports Release and sanitizer build flags. A 10,000-sample empty
clock-pair distribution reports observed timing overhead in ns. It is not
subtracted: timer resolution, scheduling, instrumentation and consumer work make
subtraction misleading. Zero elapsed latency samples are retained. Nanosecond
units do not imply nanosecond precision. Debug/sanitizer output is suitable for
functional verification only, and no hard real-time guarantees are implied.

Each workload reports seed, size, initial levels, mix, command-vector payload
bytes (excluding vector overhead), and repetition counts. Each run reports elapsed
ns, commands/s, acceptance/rejection/events/fills, traded quantity, actual
minimum/maximum/final occupancy and an event/state checksum. Checks compare
outcomes with construction expectations and checksums across modes/repetitions;
setup and final invariants are checked outside timing. Failures exit nonzero.
These checks complement the independent workload/reference tests; a checksum
alone is not proof of correct matching. Allocation failures propagate to a
nonzero exit. Output errors also cause failure.

Distributions report sample count, min, p50, p95, p99 and max. Quantiles use
nearest rank: sort N observations and select index ceil(q*N)-1, without
interpolation. Throughput variation is the distribution of per-run commands/s.
Latency distributions are printed per operation per run and pooled across all
measured runs, with a pooled all-operation summary. Warmup samples are excluded.
No latency threshold is asserted in tests: host noise is not a correctness defect.
For performance comparisons retain every repetition and record revision, compiler,
flags, OS, hardware, power mode, and background activity alongside the output.
