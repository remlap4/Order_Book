# Performance of same-price replacement

**Keep storage reuse for same-price replacements.** With 10,000 live orders
and seed 42, median throughput improved **180.6–194.6%** across four
[paired comparisons](../results/comparison-2026-12-11.md#paired-observations).
Even the slowest candidate run (21.265 million commands/s) exceeded the fastest
baseline run (8.733 million). The [preselected target](allocation-profile.md#preselected-optimization-hypothesis)
was a 10% increase. The mixed workload gained 10.6–12.2% at that size, with
unchanged p99 latency. Both workloads use unchanged prices and quantities for
every replacement. Price changes still go through matching.

## What the engine saves

The [original profile](allocation-profile.md) identified repeated work at
constant occupancy. The baseline removed the order from the ID index and FIFO,
then rebuilt both nodes at the same price. The [current path](../src/order_book.cpp)
validates the command and allocates the acknowledgement first. Because the
resting book is uncrossed, retaining the limit cannot trigger a trade. The
engine adjusts the level total and remaining quantity, then splices the order
to the FIFO tail. The index iterator stays valid. Even an unchanged order
loses priority, as required by the [contract](contract.md#edge-semantics).

The [baseline counts](../results/allocation-profile-2026-12-07.txt) and
[candidate counts](../results/allocation-profile-2026-12-12.txt) show the
same savings per replacement at both sizes. The table shows totals at 10,000 initial orders.

| Stream | Commands | Allocations before → after | Requested bytes before → after |
| --- | ---: | ---: | ---: |
| Replace | 10,000 | 30,000 → 10,000 | 1,280,000 → 480,000 |
| Mixed | 60,000 | 175,000 → 155,000 | 9,440,000 → 8,640,000 |

Each stream contains 10,000 replacements and avoids 20,000 deallocations too.
The other four streams have identical allocation counts across versions.
One 48-byte allocation per unchanged replacement remains for the owned event
vector on this build. The diagnostic counts ordinary C++ allocations through
event destruction, excluding setup and book teardown. Requested bytes measure
cumulative traffic. They cannot tell us peak memory or how much time went to
allocation versus repeated lookups and node construction.

The [storage layout](../src/book_storage.hpp) still costs O(N + P) space for
N orders and P levels. Both replacement paths start with expected O(1) ID
lookup and O(log P) level lookup. A single-node splice costs O(1). Reuse
removes reinsertion work without improving the asymptotic bound. The cost is
a separate branch that must preserve aggregate totals and FIFO ordering.
Price changes still unlink the original, visit each filled maker, emit one
trade per fill and insert any residual. A sweep therefore scales with fills
even when it counts as one command.

## How the comparison was measured

The [historical baseline](../results/baseline-2026-12-06.md) ran on battery.
For the comparison, both revisions ran on AC in the same session on an M2 Pro
with macOS 15.7.9 and Clang 23.1.5, Release `-O3 -DNDEBUG`, sanitizers off.
The [reproduction procedure](../results/comparison-2026-12-11.md#procedure-and-reproduction)
builds baseline `224203a` and candidate `23079ea` separately. Run
`order_book_allocation_profile` in each Release build directory to reproduce
the counts above. The timing executables exclude allocation instrumentation.

The revision running first alternated across four pairs. Both ran the same
[six generated streams](benchmark-workloads.md#construction-and-expected-outcomes)
at each size, starting with ten levels per side. Each mode used one warmup
and five measured repetitions on fresh books. Setup, generation, I/O and
invariant scans were outside timing. The [harness](../benchmarks/harness.cpp)
times a whole batch including event consumption and destruction for throughput.
Separate latency runs time individual `process()` calls including event emission,
then consume the events. Percentiles use nearest rank on pooled samples within
each invocation. Outcome counts and event checksums agree across revisions.

## Results and limits

Each range spans the four changes in median commands/s, calculated within
each pair as `100 × (candidate / baseline − 1)`. The [full observations](../results/comparison-2026-12-11.md#paired-observations)
include per-pair variation, p99, maxima and links to every raw capture.

| Workload | 1,000 initial orders | 10,000 initial orders |
| --- | ---: | ---: |
| Passive | −1.5% to +0.6% | −2.9% to +2.0% |
| Cancel | +0.5% to +0.8% | −0.1% to +0.6% |
| Replace | +202.2% to +222.8% | +180.6% to +194.6% |
| Aggressive | −2.6% to +3.1% | −2.1% to +5.5% |
| Sweep | +0.3% to +5.0% | +0.4% to +2.2% |
| Mixed | +5.8% to +14.1% | +10.6% to +12.2% |

At 10,000 orders, replacement p99 fell from 125 to 42 ns in every pair.
Back-to-back [clock reads](../results/comparison-2026-12-11-1-candidate-10000.txt)
also had a p99 of 42 ns. That granularity makes a precise latency ratio
unreliable. Mixed p99 stayed at 375 ns despite faster batches. In the first
large-book pair, passive p99 rose from 84 to 125 ns and its maximum rose
from 21,875 to 68,083 ns. Cancel and sweep p99 also worsened in that pair.

Passive, cancel and aggressive throughput changes varied in sign at 10,000
orders. [Background activity and unrestricted scheduling](../results/comparison-2026-12-11.md#identity-and-conditions)
limit attribution of small differences and outliers. These ranges describe
one desktop session with one seed and a fixed price distribution. They provide
neither confidence intervals across machines nor production latency bounds.
