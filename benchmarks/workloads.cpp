#include "workloads.hpp"

#include <algorithm>
#include <numeric>
#include <random>
#include <stdexcept>

namespace order_book::benchmark {
std::string_view name(Kind kind) {
    switch (kind) {
    case Kind::passive: return "passive";
    case Kind::cancel: return "cancel";
    case Kind::replace: return "replace";
    case Kind::aggressive: return "aggressive";
    case Kind::sweep: return "sweep";
    case Kind::mixed: return "mixed";
    }
    throw std::invalid_argument("Unknown workload kind");
}

Workload generate(Kind kind, std::size_t n, std::uint64_t seed) {
    (void)name(kind);
    if (n < 20 || n > 10000 || n % 20 != 0)
        throw std::invalid_argument("Initial size must be a multiple of 20 in [20, 10000]");
    Workload w{kind, seed, {}, {}, {}};
    w.setup.reserve(n);
    // Equal occupancy at ten prices per side; the wide spread isolates temporary
    // matching liquidity from background orders. IDs are unique across both sides.
    for (std::size_t i = 0; i < n; ++i) {
        const bool buy = i % 2 == 0;
        const auto offset = static_cast<Price>((i / 2) % 10);
        w.setup.emplace_back(Add{static_cast<OrderId>(i + 1), buy ? Side::buy : Side::sell,
                                 (buy ? 900 : 1100) + offset, 10});
    }
    std::mt19937_64 rng(seed);
    std::vector<std::size_t> indices(n);
    std::iota(indices.begin(), indices.end(), 0);
    // Explicit Fisher-Yates and modulo mapping avoid library-specific shuffle
    // distributions. Tiny modulo bias is acceptable for a synthetic workload.
    for (auto i = n; i > 1; --i) std::swap(indices[i - 1], indices[rng() % i]);
    w.expected.min_live = n;
    w.expected.max_live = n;
    w.expected.final_live = n;
    auto next_id = static_cast<OrderId>(n + 1);
    const auto matching_cycle = [&](std::size_t levels) {
        const bool buy_maker = (rng() % 2) == 0;
        // Replenishment is an explicit part of the command stream and mix.
        // Each cycle returns exactly to the background book, preventing drainage.
        for (std::size_t j = 0; j < levels; ++j) {
            const auto offset = static_cast<Price>(j);
            w.commands.emplace_back(Add{next_id++, buy_maker ? Side::buy : Side::sell,
                                       buy_maker ? 1000 - offset : 1000 + offset, 10});
        }
        w.commands.emplace_back(Add{next_id++, buy_maker ? Side::sell : Side::buy,
                                   buy_maker ? 998 : 1002, 10 * levels});
        w.expected.adds += levels + 1;
        w.expected.fills += levels;
        w.expected.traded_quantity += 10 * levels;
        w.expected.max_live = std::max(w.expected.max_live, n + levels);
    };
    for (const auto index : indices) {
        auto order = std::get<Add>(w.setup[index]);
        switch (kind) {
        case Kind::passive:
            order.id = next_id++;
            w.commands.emplace_back(order);
            ++w.expected.adds;
            break;
        case Kind::cancel:
            w.commands.emplace_back(Cancel{order.id});
            ++w.expected.cancels;
            break;
        case Kind::replace:
            w.commands.emplace_back(Replace{order.id, order.price, 10});
            ++w.expected.replaces;
            break;
        case Kind::aggressive: matching_cycle(1); break;
        case Kind::sweep: matching_cycle(3); break;
        case Kind::mixed:
            // Cancel/re-add reuses a live slot and ID; unchanged replace exercises
            // priority reset. Alternate one-maker and three-level matching cycles.
            w.commands.emplace_back(Cancel{order.id});
            w.commands.emplace_back(order);
            w.commands.emplace_back(Replace{order.id, order.price, 10});
            ++w.expected.cancels;
            ++w.expected.adds;
            ++w.expected.replaces;
            w.expected.min_live = n - 1;
            matching_cycle(index % 2 == 0 ? 1 : 3);
            break;
        }
    }
    if (kind == Kind::passive) w.expected.max_live = w.expected.final_live = 2 * n;
    if (kind == Kind::cancel) w.expected.min_live = w.expected.final_live = 0;
    return w;
}
} // namespace order_book::benchmark
