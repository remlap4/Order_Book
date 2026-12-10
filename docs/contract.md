# Engine contract

This document specifies the implemented behavior. Limit adds with symmetric matching,
partial fills, field/duplicate/capacity rejection, event sequencing, and read-only
queries, cancellation, and replacement are implemented. Replacement tests cover
unchanged/size-reduced priority reset, price changes, immediate matching, and
rejected replacements preserving quantities and FIFO. Matching tests
cover FIFO and partial/full fills on both sides, multi-level sweeps, limit-price
stopping, exhausted-level cleanup, and residual quantity and FIFO placement.

Storage uses ascending price maps (bids traversed in reverse), FIFO lists per
level, and an unordered ID index holding side, price, and stable list iterators.
Map insertions and ID-index rehashing preserve list iterators. Removal erases
the ID entry before its list node and then any empty level.
Insertion costs O(log P) plus expected O(1) ID indexing; best-price queries are
O(1), and depth copies O(min(n, bid levels) + min(n, ask levels)) entries.
Matching visits each filled maker once, with expected O(1) ID erasure and
amortized O(1) iterator-based level erasure, plus insertion for any remainder.
Cancellation uses expected O(1) ID lookup, O(log P) price-level lookup, and
O(1) FIFO unlink, followed by amortized O(1) empty-level erasure. It removes
only the current remaining quantity and preserves all surviving FIFO positions.
Same-price replacement uses expected O(1) ID lookup, O(log P) level lookup,
and O(1) FIFO splice to the tail. It retains the list node and ID entry, updates
the aggregate, and cannot cross an uncrossed resting book. Price-changing
replacement adds cancellation cost to the matching/insertion path, unlinking
the original before matching and appending any residual. Both paths allocate
the acknowledgement before mutation and unconditionally reset FIFO priority.
Aggregate quantity cannot exceed 10^18 under the enforced count/quantity limits.
Internal storage tests inspect list handles; execution tests verify FIFO through
emitted trades, including a partially filled maker retaining its position.

## Commands and limits

All orders are single-instrument GTC limits. `Add{id, side, price, quantity}`,
`Cancel{id}`, and `Replace{id, price, quantity}` form the `Command` variant.
Replace supplies a new remaining quantity, keeps side and ID, and always resets
FIFO priority. It may immediately trade. Cancel removes the entire remainder.
IDs may be reused after an order leaves the book.

## Edge semantics

| Situation | Result |
| --- | --- |
| Incoming limit equals the opposite best price | Matches; an equal-price bid and ask cannot remain resting together. |
| Maker is partially filled | Its remaining quantity stays at the same FIFO position. |
| Replace after a partial fill | Quantity is the new remainder, not a delta or a new lifetime total. For example, replacing a remainder of 2 with 3 makes 3 available to match or rest. |
| Replace with identical fields or a smaller size | Still loses priority; it rejoins behind surviving orders at that price. |
| Replace with zero quantity | Rejected as `invalid_quantity`; use cancel to remove the order. |
| Reuse a live ID on the other side | Rejected as `duplicate_id`; uniqueness spans both sides. |
| Reuse an ID after cancellation or full execution | Allowed, including an incoming order that fully executed without resting. No historical ID registry exists. |
| Cancel or replace a fully filled order | Rejected as `unknown_id`, unless that ID has since been reused for a live order. |
| Multiple invalid fields | The validation precedence below selects one rejection; no matching occurs. |

Order IDs do not identify participants. There are no accounts or self-trade
prevention rules. Replacement priority is a simulator policy, not a claim about
all venues' amendment rules.

| Value | Accepted range |
| --- | --- |
| ID (`uint64_t`) | 1 through UINT64_MAX; unique among live orders |
| Price (`int64_t`) | 1 through 10^12 integer ticks |
| Submitted remaining quantity (`uint64_t`) | 1 through 10^12 |
| Side | `Side::buy` or `Side::sell` |
| Live orders | At most 1,000,000 |
| Aggregate resting quantity | At most 10^18, derived from the two limits above |

Every add checks capacity BEFORE matching. At full capacity, even an add that
could fully execute is rejected. A replace does not require another live slot.
These conservative limits simplify prevalidation; they are project policy.
The [text parser](replay-format.md) rejects negative/overflowing unsigned inputs
before conversion. Invalid syntax is a line-numbered parser error, not an engine
command, and stops processing before that line executes. Representable fields
outside engine limits produce normal rejections; processing continues.
The `order_book_replay_cli` executable connects this parser to a fresh engine,
emitting deterministic events and final depth as specified in the
[replay output format](replay-format.md#cli-and-output).

## Validation and failure behavior

Field errors take precedence: invalid ID, invalid side (add only), invalid price,
then invalid quantity. After fields pass, add checks duplicate ID then capacity;
cancel/replace checks whether the ID exists. All logical rejections preserve
orders, quantities, and FIFO priority. They still consume one event sequence.
`validate_fields()` is stateless: success does not guarantee engine acceptance.

Rejection codes are `invalid_id`, `invalid_side`, `invalid_price`,
`invalid_quantity`, `duplicate_id`, `unknown_id`, and `capacity_exceeded`.
Replace must finish validation before removing the original order. A valid
replace behaves as cancel followed by add, with one replace acknowledgement.

Sequence starts at 1 and covers ALL events. Before processing each command, the
engine requires room for `max_live_orders + 1` events (one acknowledgement
plus at most one fill per resting order). If insufficient sequence space remains,
throw `std::overflow_error` before mutation instead of wrapping; no event is
emitted. This conservative check also applies to invalid commands. A new book
starts a new sequence; queries consume none. Precisely, a command may start when
`next_sequence <= UINT64_MAX - (max_live_orders + 1)`; the final sequence value
is left unused so incrementing the counter remains safe. Exhaustion tests seed
this counter through an internal fixture; the public API cannot reset it.

Allocation failures propagate as `std::bad_alloc`, not business rejections. The
baseline does not promise rollback after allocation failure: stop the run and
destroy the book rather than continue processing. Query allocation failures do
not mutate the book. No performance or no-allocation guarantee exists yet.

## Matching and events

Buys match the lowest ask while limit >= ask; sells match the highest bid while
limit <= bid. Match FIFO at each price and execute at the resting maker's price.
Emit one `Trade` per maker fill, remove exhausted makers and empty levels, and
rest any incoming remainder at the back of its price level.

`process()` returns an owned vector of sequenced events in this exact order:

1. Valid command: one `Accepted{kind, id}`.
2. Add or replace: zero or more `Trade{maker_id, taker_id, price, quantity}` events
   in matching order. Cancel emits only its acknowledgement.
3. Invalid command: one `Rejected{kind, id, reason}` and nothing else.

There are no separate resting, removal, or completion events. Accepted means
the command was accepted; it does not mean the order remains live. Trade payloads
give executed quantity; snapshots give remaining depth. A successful call returns
after all its state changes. Events contain no wall-clock timestamps.

## Queries and ownership

`best_bid()` / `best_ask()` return `optional<Level>` (empty for an empty side).
`depth(n)` returns up to n levels PER side, bids descending and asks ascending;
zero yields two empty lists. `Level` contains price, aggregate remaining quantity,
and order count. `live_order_count()` returns the total across both sides.
Query results and event vectors own their data and survive subsequent commands.
One thread owns the noncopyable, nonmovable book; calls are not synchronized.
An implementation pointer keeps future container choices out of the public API.

`validate_invariants()` is an explicit read-only diagnostic, returning normally
for consistent storage and throwing `std::logic_error` on a detected violation.
It checks strictly uncrossed best prices, nonempty levels, price/ID/quantity
bounds, the live-order limit, exact aggregate quantities, and a one-to-one
correspondence between owned orders and ID handles (including side, price, and
list position). It consumes no event sequence numbers. The scan costs expected
O(N + P) time with O(1) auxiliary space for N live orders and P price levels;
it is not automatically run by `process()`.

Boundary tests exercise the actual million-order capacity and 10^18 aggregate,
including duplicate/field precedence, rejection before crossing, replacement at
capacity, and admission after freeing a slot. Extreme integer inputs and ID reuse
are tested through the engine, with subsequent trades verifying FIFO preservation.
Compile-time checks keep the count/quantity aggregate bound representable.

Engine tests call the checker at command boundaries (once after bulk capacity
setup to avoid a quadratic scan), and storage tests
deliberately break individual invariants to verify detection. Iterator lifetime
and container integrity remain prerequisites for traversal and comparison;
this is a logical consistency check, not recovery from arbitrary memory
corruption. ASan/UBSan runs complement it with memory/undefined-behavior checks.
FIFO arrival semantics are verified separately through exact trade sequences.

## Independent reference verification

The test-only `tests/reference_book.hpp` model owns a flat arrival-ordered vector.
It scans for IDs and the best eligible maker on every fill, retaining the first
maker on price ties. It independently validates commands and rebuilds depth from
orders instead of sharing engine validation, storage, or matching helpers.
This deliberately slow oracle is intended for small correctness workloads.

The `reference_model` CTest compares hand-written add, sweep, partial-fill,
cancel, replace, rejection, numeric-boundary, and ID-reuse scenarios on both sides.
After each command it checks every event field and sequence, canonical individual
orders (side, price, FIFO position, ID, remaining quantity), full and bounded
depth, best levels, live count, and engine invariants. Literal worked-example
outcomes also anchor the model independently. The `randomized_differential` CTest
runs 5,000 commands for each of eight fixed seeds with the same per-command
checks. A bounded ID pool encourages reuse and duplicates; live-order targeting
exercises cancellation and replacement, including unchanged/reduced quantities.
Alternating passive and crossing phases build FIFO queues and sweep liquidity.
Invalid fields and numeric extremes are mixed into the streams. The generator
uses `std::mt19937_64` with explicit modulo mapping for repeatability across
standard libraries; it is a correctness workload, not a market model.

Failures report the seed and shortest checked failing prefix as C++ command
initializers (including invalid enum values), with a single-seed rerun command.
Every shorter prefix has passed; no claim of subsequence minimization is made.
Capacity and sequence-exhaustion boundary coverage remains in the dedicated
engine tests rather than these small reference workloads.

## Worked examples (specification, not executable replay syntax)

Each example starts with an empty book and sequence 1. Abbreviated `A`, `T`, and
`R` below mean Accepted, Trade, and Rejected; prices are ticks.

Matching, FIFO, partial fill, and resting maker price:

```text
Add{1, sell, 100, 5} -> 1 A{add, 1}
Add{2, sell, 100, 4} -> 2 A{add, 2}
Add{3, buy, 101, 7} -> 3 A{add, 3}
                       4 T{maker=1, taker=3, price=100, quantity=5}
                       5 T{maker=2, taker=3, price=100, quantity=2}
Final: bids empty; asks [(100, quantity=2, orders=1)]; live ID 2.
```

Replacement loses priority, even for a size reduction; rejection preserves state:

```text
Add{10, buy, 99, 5} -> 1 A{add, 10}
Add{11, buy, 99, 5} -> 2 A{add, 11}
Replace{10, 99, 3}  -> 3 A{replace, 10}  # queue now 11, 10
Replace{11, 99, 0}  -> 4 R{replace, 11, invalid_quantity}
Add{12, sell, 99, 6}-> 5 A{add, 12}
                      6 T{maker=11, taker=12, price=99, quantity=5}
                      7 T{maker=10, taker=12, price=99, quantity=1}
Final: bids [(99, quantity=2, orders=1)]; asks empty; live ID 10.
```

A crossing replacement trades at the opposite resting order's price:

```text
Add{20, sell, 105, 2} -> 1 A{add, 20}
Add{21, buy, 100, 3}  -> 2 A{add, 21}
Replace{21, 106, 3}   -> 3 A{replace, 21}
                        4 T{maker=20, taker=21, price=105, quantity=2}
Cancel{21}           -> 5 A{cancel, 21}
Cancel{21}           -> 6 R{cancel, 21, unknown_id}
Final: both sides empty.
```

The reference tests anchor the first two examples to literal event and state
expectations. Engine and reference scenarios also cover crossing replacement
and repeated cancellation. The executable replay sample and its exact expected
output are linked in the [replay format](replay-format.md#cli-and-output).
