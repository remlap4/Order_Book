#include "harness.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
template<class F> void rejects(F action) {
    bool rejected = false;
    try { action(); } catch (const std::exception&) { rejected = true; }
    require(rejected, "Expected invalid input/outcome rejection");
}
}
int main() {
    using namespace order_book::benchmark;
    try {
        const auto d = summarize({5, 1, 4, 2, 3});
        require(d.count == 5 && d.minimum == 1 && d.p50 == 3
                && d.p95 == 5 && d.p99 == 5 && d.maximum == 5, "Nearest-rank quantiles");
        std::vector<double> hundred;
        for (int i = 100; i > 0; --i) hundred.push_back(i);
        const auto h = summarize(hundred);
        require(h.p50 == 50 && h.p95 == 95 && h.p99 == 99, "Exact percentile ranks");
        require(summarize({0}).maximum == 0, "Zero-resolution samples are valid");
        rejects([] { (void)summarize({}); });
        rejects([] { (void)summarize({-1}); });
        rejects([] { (void)summarize({std::numeric_limits<double>::infinity()}); });
        rejects([] { (void)summarize({std::numeric_limits<double>::quiet_NaN()}); });
        require(clock_overhead(100).count == 100, "Clock overhead sample count");
        // Check fresh-book equivalence across both paths and repeated executions,
        // including draining/growing workloads that cannot reuse final book state.
        for (const auto kind : kinds) {
            auto w = generate(kind, 20, 42);
            const auto baseline = execute(w, false);
            for (int repetition = 0; repetition < 5; ++repetition) {
                const auto batch = execute(w, false);
                const auto latency = execute(w, true);
                require(batch.checksum == baseline.checksum && latency.checksum == baseline.checksum,
                        "Fresh-run event/state checksum");
                require(batch.elapsed_ns > 0 && batch.latency[0].empty(), "Separate throughput mode");
                require(latency.latency[0].size() == w.expected.adds
                        && latency.latency[1].size() == w.expected.cancels
                        && latency.latency[2].size() == w.expected.replaces, "Per-operation sample counts");
            }
            ++w.expected.fills;
            rejects([&] { (void)execute(w, false); });
            rejects([&] { (void)execute(w, true); });
        }
        auto invalid = generate(Kind::cancel, 20, 42);
        invalid.commands.front() = order_book::Cancel{999};
        rejects([&] { (void)execute(invalid, false); });
        invalid.commands.clear();
        rejects([&] { (void)execute(invalid, true); });
        std::cout << "Benchmark statistics, reset, sampling and outcome checks pass\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
