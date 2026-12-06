#include "harness.hpp"
#include "order_book/order_book.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <type_traits>

namespace order_book::benchmark {
namespace {
using Clock = std::chrono::steady_clock;
static_assert(Clock::is_steady);
double nanoseconds(Clock::duration elapsed) {
    return std::chrono::duration<double, std::nano>(elapsed).count();
}
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
// Unsigned modular mixing intentionally wraps: this is a result digest, not an
// engine counter. Every payload field and sequence contributes to observable output.
void mix(std::uint64_t& digest, std::uint64_t value) {
    digest ^= value + 0x9e3779b97f4a7c15ULL + (digest << 6) + (digest >> 2);
}
void consume(Run& run, const std::vector<Event>& events, std::size_t live) {
    run.events += events.size();
    for (const auto& event : events) {
        mix(run.checksum, event.sequence);
        mix(run.checksum, event.payload.index());
        std::visit([&](const auto& payload) {
            using T = std::decay_t<decltype(payload)>;
            if constexpr (std::is_same_v<T, Trade>) {
                ++run.fills;
                run.traded_quantity += payload.quantity;
                mix(run.checksum, payload.maker_id);
                mix(run.checksum, payload.taker_id);
                mix(run.checksum, static_cast<std::uint64_t>(payload.price));
                mix(run.checksum, payload.quantity);
            } else {
                mix(run.checksum, payload.id);
                mix(run.checksum, static_cast<std::uint64_t>(payload.kind));
                if constexpr (std::is_same_v<T, Accepted>) ++run.accepted;
                else {
                    ++run.rejected;
                    mix(run.checksum, static_cast<std::uint64_t>(payload.reason));
                }
            }
        }, event.payload);
    }
    run.min_live = std::min(run.min_live, live);
    run.max_live = std::max(run.max_live, live);
    mix(run.checksum, live);
}
} // namespace

Distribution summarize(std::vector<double> samples) {
    if (samples.empty()) throw std::invalid_argument("Empty timing samples");
    for (const auto sample : samples)
        if (!std::isfinite(sample) || sample < 0)
            throw std::invalid_argument("Invalid timing sample");
    std::sort(samples.begin(), samples.end());
    const auto rank = [&](double q) {
        return samples[static_cast<std::size_t>(std::ceil(q * static_cast<double>(samples.size()))) - 1];
    };
    return {samples.size(), samples.front(), rank(.50), rank(.95), rank(.99), samples.back()};
}

Run execute(const Workload& w, bool sample_latency) {
    require(!w.commands.empty(), "Empty benchmark workload");
    OrderBook book;
    for (const auto& command : w.setup) {
        const auto events = book.process(command);
        require(events.size() == 1 && std::holds_alternative<Accepted>(events[0].payload),
                "Benchmark setup must accept without trading");
    }
    book.validate_invariants();
    require(book.live_order_count() == w.setup.size(), "Benchmark setup occupancy mismatch");
    Run run;
    run.min_live = run.max_live = book.live_order_count();
    if (sample_latency) {
        std::array<std::size_t, 3> counts{};
        for (const auto& command : w.commands) ++counts[command.index()];
        for (std::size_t i = 0; i < counts.size(); ++i) run.latency[i].reserve(counts[i]);
        for (const auto& command : w.commands) {
            const auto start = Clock::now();
            const auto events = book.process(command);
            const auto end = Clock::now();
            run.latency[command.index()].push_back(nanoseconds(end - start));
            consume(run, events, book.live_order_count());
        }
    } else {
        // One clock pair for the entire stream. Include event consumption and
        // destruction as a synchronous consumer would; no I/O or setup is timed.
        const auto start = Clock::now();
        for (const auto& command : w.commands) {
            const auto events = book.process(command);
            consume(run, events, book.live_order_count());
        }
        run.elapsed_ns = nanoseconds(Clock::now() - start);
        require(run.elapsed_ns > 0, "Clock did not advance during throughput run");
    }
    run.final_live = book.live_order_count();
    book.validate_invariants();
    const auto& e = w.expected;
    require(run.accepted == w.commands.size() && run.rejected == 0
            && run.events == w.commands.size() + e.fills && run.fills == e.fills
            && run.traded_quantity == e.traded_quantity && run.min_live == e.min_live
            && run.max_live == e.max_live && run.final_live == e.final_live,
            "Benchmark outcomes differ from construction expectations");
    return run;
}

Distribution clock_overhead(std::size_t samples) {
    std::vector<double> elapsed;
    elapsed.reserve(samples);
    for (std::size_t i = 0; i < samples; ++i) {
        const auto start = Clock::now();
        const auto end = Clock::now();
        elapsed.push_back(nanoseconds(end - start));
    }
    return summarize(std::move(elapsed));
}
} // namespace order_book::benchmark
