#include "workloads.hpp"

#include <iostream>

int main() {
    using namespace order_book::benchmark;
    // This is a construction report, not a timing harness or measured result.
    for (const auto n : {1000U, 10000U}) {
        for (const auto kind : kinds) {
            const auto w = generate(kind, n, 42);
            const auto& e = w.expected;
            std::cout << "workload=" << name(kind) << " seed=" << w.seed
                      << " initial_live=" << w.setup.size() << " initial_levels=20"
                      << " commands=" << w.commands.size()
                      << " adds=" << e.adds << " cancels=" << e.cancels
                      << " replaces=" << e.replaces
                      << " expected_accepted=" << w.commands.size()
                      << " expected_rejected=0 expected_fills=" << e.fills
                      << " expected_traded_quantity=" << e.traded_quantity
                      << " expected_events=" << w.commands.size() + e.fills
                      << " expected_min_live=" << e.min_live
                      << " expected_max_live=" << e.max_live
                      << " expected_final_live=" << e.final_live << '\n';
        }
    }
    return std::cout ? 0 : 1;
}
