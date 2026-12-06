#include "harness.hpp"

#include <charconv>
#include <iostream>
#include <locale>
#include <stdexcept>
#include <string_view>

namespace {
using namespace order_book::benchmark;
std::uint64_t number(std::string_view text) {
    std::uint64_t value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size())
        throw std::invalid_argument("Arguments must be unsigned decimal integers");
    return value;
}
void distribution(std::string_view metric, const Distribution& d) {
    std::cout << " metric=" << metric << " samples=" << d.count << " min=" << d.minimum
              << " p50=" << d.p50 << " p95=" << d.p95 << " p99=" << d.p99
              << " max=" << d.maximum << '\n';
}
void benchmark(std::size_t size, std::uint64_t seed, std::size_t repetitions) {
    for (const auto kind : kinds) {
        const auto w = generate(kind, size, seed);
        const auto warmup = execute(w, false);
        const auto latency_warmup = execute(w, true);
        if (warmup.checksum != latency_warmup.checksum)
            throw std::runtime_error("Warmup result mismatch");
        const auto& e = w.expected;
        std::cout << "workload=" << name(kind) << " seed=" << seed << " initial_live=" << size
                  << " initial_levels=20 commands=" << w.commands.size()
                  << " command_bytes=" << (w.setup.size() + w.commands.size()) * sizeof(order_book::Command)
                  << " adds=" << e.adds << " cancels=" << e.cancels << " replaces=" << e.replaces
                  << " warmup_per_mode=1 repetitions_per_mode=" << repetitions << '\n';
        std::vector<double> throughput;
        std::array<std::vector<double>, 3> pooled;
        for (std::size_t repetition = 0; repetition < repetitions; ++repetition) {
            const auto batch = execute(w, false);
            const auto latency = execute(w, true);
            if (batch.checksum != warmup.checksum || latency.checksum != warmup.checksum)
                throw std::runtime_error("Repeated run result mismatch");
            const auto rate = static_cast<double>(w.commands.size()) * 1e9 / batch.elapsed_ns;
            throughput.push_back(rate);
            std::cout << "run=" << repetition + 1 << " elapsed_ns=" << batch.elapsed_ns
                      << " commands_per_second=" << rate << " accepted=" << batch.accepted
                      << " rejected=" << batch.rejected << " events=" << batch.events
                      << " fills=" << batch.fills << " traded_quantity=" << batch.traded_quantity
                      << " min_live=" << batch.min_live << " max_live=" << batch.max_live
                      << " final_live=" << batch.final_live << " checksum=" << batch.checksum << '\n';
            for (std::size_t i = 0; i < pooled.size(); ++i) {
                if (latency.latency[i].empty()) continue;
                std::cout << "run=" << repetition + 1 << " operation=" << i;
                distribution("latency_ns", summarize(latency.latency[i]));
                pooled[i].insert(pooled[i].end(), latency.latency[i].begin(), latency.latency[i].end());
            }
        }
        distribution("commands_per_second", summarize(throughput));
        std::vector<double> all;
        for (std::size_t i = 0; i < pooled.size(); ++i) {
            if (pooled[i].empty()) continue;
            std::cout << "pooled operation=" << i;
            distribution("latency_ns", summarize(pooled[i]));
            all.insert(all.end(), pooled[i].begin(), pooled[i].end());
        }
        std::cout << "pooled operation=all";
        distribution("latency_ns", summarize(std::move(all)));
    }
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 1 && argc != 4) {
            std::cerr << "Usage: order_book_benchmark [INITIAL_SIZE SEED REPETITIONS]\n";
            return 2;
        }
        const auto size = argc == 4 ? number(argv[1]) : 1000;
        const auto seed = argc == 4 ? number(argv[2]) : 42;
        const auto repetitions = argc == 4 ? number(argv[3]) : 5;
        if (size < 20 || size > 10000 || size % 20 != 0 || repetitions < 5 || repetitions > 100)
            throw std::invalid_argument("Size: multiple of 20 in [20,10000]; repetitions: [5,100]");
        std::cout.imbue(std::locale::classic());
        std::cout.precision(10);
        std::cout << "clock=steady_clock quantiles=nearest_rank operation_0=add operation_1=cancel operation_2=replace"
                  << " release_build=" << ORDER_BOOK_BENCHMARK_RELEASE
                  << " sanitizers=" << ORDER_BOOK_BENCHMARK_SANITIZERS << '\n';
        distribution("clock_pair_ns", clock_overhead());
        benchmark(static_cast<std::size_t>(size), seed, static_cast<std::size_t>(repetitions));
        if (argc == 1) benchmark(10000, seed, static_cast<std::size_t>(repetitions));
        std::cout.flush();
        return std::cout ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
