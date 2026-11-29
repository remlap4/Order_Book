# Text command format

The `order_book_replay` library provides `order_book::replay::Reader` in
`order_book/replay.hpp`. It reads commands incrementally from a borrowed
`std::istream`; the stream must outlive the reader. A replay CLI and event/depth
text formatting are not yet available.

One command per physical line, with case-sensitive keywords:

```text
ADD <id> BUY|SELL <price> <quantity>
CANCEL <id>
REPLACE <id> <price> <quantity>
```

Separate fields with ASCII spaces or tabs. Leading/trailing spaces, tabs, and
carriage returns are ignored; both LF and CRLF line endings are supported.
The last line need not end in a newline. Blank lines are ignored. `#` begins a
comment anywhere on the line; everything after it is ignored. No quoting,
commas, semicolons, byte-order mark, or additional fields are supported.

Numbers are base-10 ASCII integers with optional leading zeros and no `+` sign.
IDs and quantities accept digits only, from 0 through UINT64_MAX. Prices accept
an optional `-` followed by digits, from INT64_MIN through INT64_MAX. Negative
unsigned inputs (including `-0`), overflow, fractions, and trailing non-digits
are syntax errors. Parsing is independent of the process locale.

Representable fields outside engine limits (such as zero IDs/quantities,
negative prices, or prices/quantities above 10^12) still produce commands.
The engine emits the usual sequenced rejection and processing continues.
Unknown side tokens are syntax errors; only BUY and SELL have text encodings.
IDs are unique only among live orders and may be reused after removal.
Replace keeps the live order's side and ID, sets its new remaining quantity,
and always loses time priority. See the [engine contract](contract.md).

For example, these lines parse successfully; the second command is rejected by
the engine, and the third can still execute:

```text
ADD 1 SELL 100 5
REPLACE 1 100 0 # invalid_quantity; original order remains
ADD 2 BUY 100 2
```

`Reader::next()` skips comments/blank lines and returns an owned `Command`, or
`nullopt` at EOF. It validates the entire line before returning a command, so a
malformed line cannot execute even partially. On syntax error it throws
`ParseError`, whose `line_number()` and `what()` identify the 1-based physical
line, including blank/comment lines. Earlier commands remain applied; there is
no whole-file rollback. The reader permanently stops on error, and subsequent
`next()` calls return `nullopt` without consuming further lines.

A consumer processes each returned command with `OrderBook::process()` and
consumes its returned events before requesting another command. Engine rejection
events do not stop this loop. I/O failures throw `std::ios_base::failure` and stop
the reader, rather than being treated as clean EOF or a partial command.
Allocation failures propagate; input lines are held in memory without a fixed
length cap. Engine exceptions remain terminal as described in its contract.

CTest's `replay_parser` test verifies command fields, numeric boundaries, syntax
errors and line numbers, EOF/stream behavior, and engine rejection continuation
with no execution of a malformed line or any following command.
