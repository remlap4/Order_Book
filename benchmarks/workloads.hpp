#pragma once

#include "order_book/types.hpp"

#include <array>
#include <string_view>

namespace order_book::benchmark {

enum class Kind { passive, cancel, replace, aggressive, sweep, mixed };
inline constexpr std::array kinds{Kind::passive, Kind::cancel, Kind::replace,
                                  Kind::aggressive, Kind::sweep, Kind::mixed};
std::string_view name(Kind kind);

struct Outcomes {
    std::size_t adds = 0, cancels = 0, replaces = 0;
    std::size_t fills = 0;
    Quantity traded_quantity = 0;
    std::size_t min_live = 0, max_live = 0, final_live = 0;
};

// Owning, pre-generated inputs. Setup is separate so every future measured run
// can rebuild a fresh book outside its timed region. Expectations are derived
// from construction, never obtained by running the engine under measurement.
struct Workload {
    Kind kind;
    std::uint64_t seed;
    std::vector<Command> setup;
    std::vector<Command> commands;
    Outcomes expected;
};

// Multiples of 20 in [20, 10000]; defaults used by the report are 1000 and 10000.
// The bound caps allocations and guarantees capacity/ID/quantity arithmetic.
Workload generate(Kind kind, std::size_t initial_size, std::uint64_t seed);

} // namespace order_book::benchmark
