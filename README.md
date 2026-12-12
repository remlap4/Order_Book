# Order Book

A C++20 limit order book and matching engine focused on correctness,
predictable behavior, and measurable performance.

The project explores the core mechanics of exchange-style order matching:
price-time priority, order lifecycle management, and efficient in-memory
storage. Storage reuse was evaluated against a tested baseline
using reproducible workloads.

## Scope

- Single-instrument, single-threaded matching engine
- Limit orders with price-time priority
- Order cancellation and replacement
- Partial fills and matching across price levels
- Deterministic replay and correctness testing
- Latency and throughput benchmarks

Networking, live trading, and a graphical interface are outside the core scope.

## Current Progress

Implemented:

- Input validation and duplicate-order rejection
- Buy/sell matching with maker-price execution and partial fills
- FIFO storage within ordered price levels
- Cancellation by ID with remaining-quantity and empty-level cleanup
- Replacement with prevalidation, priority reset, and immediate matching
- Order-ID lookup, best bid/ask, and depth snapshots
- Explicit read-only storage invariant validation
- Streaming text-command parser with line-numbered syntax errors
- File/stdin replay CLI with deterministic events and final depth

Tests cover matching and multi-level sweeps on both sides, exact trade ordering,
limit-price stopping, full-fill cleanup, residual resting and FIFO priority,
quantity conservation, cancellation at every queue position, empty-book queries,
replacement priority/crossing behavior, non-mutating rejections, ID reuse, and
storage lifetime. Boundary tests exercise extreme integer inputs, the million-order
capacity and 10^18 aggregate limit, and event-sequence exhaustion. Engine tests
check invariants at command boundaries (once after bulk capacity setup);
deliberate storage inconsistencies test the checker itself.

Parser tests cover numeric syntax, line-numbered errors, stopping before malformed
commands, and continued processing after engine rejections.
CLI tests compare repeated file/stdin replays against checked-in expected output
and verify empty input, malformed input, missing files, and usage errors.
A test-only reference model uses an arrival-ordered vector and full scans, with
independent validation and matching. Hand-written scenarios compare exact events,
per-order quantities and FIFO state, depth, best prices, and live counts after
each command. Seeded differential tests check another 40,000 commands across
eight fixed seeds, including invalid fields, duplicates, ID reuse, cancellation,
replacement, and alternating passive/crossing phases. Every command checks
exact events, canonical state, queries, and storage invariants.
Deterministic benchmark workloads and initial-book setup are implemented, with
expected-outcome reports at 1,000 and 10,000 live orders. The timing harness
provides warmup, repeated fresh-book throughput runs, separate per-command
latency sampling, checked outcomes, clock overhead, and nearest-rank quantiles.
Release baseline results at both sizes, with all repetitions and host limitations,
are recorded in the [baseline capture](results/baseline-2026-12-06.md).
An [allocation profile](docs/allocation-profile.md) records replacement storage
churn and a preselected optimization hypothesis. The [paired comparison](results/comparison-2026-12-11.md)
supports retaining same-price storage reuse: replacement throughput at 10,000
orders improved 180.6–194.6% across four pairs, with noise and regressions on
other workloads disclosed. These are synthetic desktop measurements.

## Design

The baseline uses ordered price maps, FIFO lists at each price level, and
a hash index for order lookup. Prices and quantities use integer types,
and one thread owns all mutable book state. Normal and sanitizer builds
verify the implementation.

Lists own resting orders; the ID index holds stable list iterators. Insertions
and index rehashing preserve these handles. Removal erases the handle before
destroying its order and any empty level. `validate_invariants()` checks that
prices are uncrossed, levels are nonempty, quantities and totals are valid, and
each order has exactly one matching ID handle. This explicit diagnostic scan
stays outside the normal matching path. See the contract for complexity and
failure behavior.

Replacement sets a new remaining quantity and always loses FIFO priority,
even when fields are unchanged. Same-price replacements reuse storage and splice
to the FIFO tail; price changes use the matching path. Rejected commands preserve the book but consume
an event sequence number. IDs are unique across both sides only while live and
can be reused after removal. See [edge semantics](docs/contract.md#edge-semantics)
for partial fills, zero-size replacement, and identity rules.

## Documentation

- [Build and run instructions](docs/instructions.md)
- [Engine contract](docs/contract.md)
- [Performance report and allocation tradeoffs](docs/performance.md)
- [Benchmark workloads, timing methodology, and commands](docs/benchmark-workloads.md)
- [Text command format and parser API](docs/replay-format.md)

## Replay a sample

After building with the `local-llvm` preset (see the build instructions):

```sh
./build/local-llvm/order_book_replay_cli data/replay.txt
./build/local-llvm/order_book_replay_cli data/replay.txt > /tmp/order-book-replay.txt
diff -u data/replay.expected.txt /tmp/order-book-replay.txt
```

The sample shows FIFO partial fills, replacement priority loss, and continued
processing after a rejection. Its final book has four live orders: bids at 99
(quantity 2) and 98 (quantity 6), asks at 100 (quantity 1) and 102 (quantity 4).
See the [replay format](docs/replay-format.md) for output fields and error behavior.

## Reproduce differential tests

CTest includes `randomized_differential` (eight seeds, 5,000 commands each).
Run a single unsigned decimal seed directly with either build:

```sh
./build/local-llvm/order_book_reference_tests --randomized 42
./build/local-llvm-sanitize/order_book_reference_tests --randomized 42
```

A failure prints the seed, command index, failed check, and the input prefix
ending at the first failing command. The prefix uses C++ `Command` initializers
that can be passed to the test's `scenario()` helper, preserving invalid side
values that the text replay parser cannot represent. It is the shortest failing
prefix of that generated stream, not a minimized subsequence. Sanitizer process
termination may prevent these exception-based diagnostics from being printed.
