#include "workloads.hpp"
#include "order_book/order_book.hpp"
#include "reference_book.hpp"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {
using namespace order_book;
using namespace order_book::benchmark;

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

// Canonical field encoding compares full inputs without relying on struct padding.
std::string encode(const std::vector<Command>& commands) {
    std::ostringstream out;
    for (const auto& command : commands) {
        out << command.index() << ':';
        std::visit([&](const auto& c) {
            out << c.id;
            if constexpr (requires { c.side; }) out << ',' << static_cast<int>(c.side);
            if constexpr (requires { c.price; }) out << ',' << c.price << ',' << c.quantity;
        }, command);
        out << ';';
    }
    return out.str();
}

bool same(const Event& a, const Event& b) {
    if (a.sequence != b.sequence || a.payload.index() != b.payload.index()) return false;
    return std::visit([&](const auto& x) {
        using T = std::decay_t<decltype(x)>;
        const auto& y = std::get<T>(b.payload);
        if constexpr (std::is_same_v<T, Trade>)
            return x.maker_id == y.maker_id && x.taker_id == y.taker_id
                && x.price == y.price && x.quantity == y.quantity;
        else if constexpr (std::is_same_v<T, Rejected>)
            return x.kind == y.kind && x.id == y.id && x.reason == y.reason;
        else return x.kind == y.kind && x.id == y.id;
    }, a.payload);
}

void check_depth(const DepthSnapshot& a, const DepthSnapshot& b, Quantity factor = 1) {
    const auto side = [&](const auto& x, const auto& y) {
        require(x.size() == y.size(), "Depth level count");
        for (std::size_t i = 0; i < x.size(); ++i)
            require(x[i].price == y[i].price
                    && x[i].total_quantity == y[i].total_quantity * factor
                    && x[i].order_count == y[i].order_count * factor, "Depth contents");
    };
    side(a.bids, b.bids);
    side(a.asks, b.asks);
}

void verify(Kind kind, std::size_t n, std::uint64_t seed, bool use_reference) {
    const auto w = generate(kind, n, seed);
    const auto repeated = generate(kind, n, seed);
    require(encode(w.setup) == encode(repeated.setup)
            && encode(w.commands) == encode(repeated.commands), "Deterministic generation");
    require(encode(w.commands) != encode(generate(kind, n, seed + 1).commands),
            "Seed affects workload");
    OrderBook book;
    order_book::test::ReferenceBook reference;
    Sequence sequence = 1;
    const auto apply = [&](const Command& c) {
        const auto events = book.process(c);
        require(!events.empty() && std::holds_alternative<Accepted>(events.front().payload),
                "Every generated command must be accepted");
        for (const auto& event : events) {
            require(event.sequence == sequence++, "Contiguous event sequence");
            require(!std::holds_alternative<Rejected>(event.payload), "Unexpected rejection");
        }
        if (use_reference) {
            const auto expected = reference.process(c);
            require(events.size() == expected.size(), "Reference event count");
            for (std::size_t i = 0; i < events.size(); ++i)
                require(same(events[i], expected[i]), "Reference event fields");
            check_depth(book.depth(100), reference.depth(100));
            book.validate_invariants();
        }
        return events;
    };
    for (const auto& c : w.setup) require(apply(c).size() == 1, "Setup must be passive");
    book.validate_invariants();
    const auto initial = book.depth(100);
    require(initial.bids.size() == 10 && initial.asks.size() == 10, "Setup levels");
    require(book.live_order_count() == n, "Setup size");
    Outcomes actual{};
    actual.min_live = actual.max_live = n;
    for (const auto& c : w.commands) {
        if (std::holds_alternative<Add>(c)) ++actual.adds;
        if (std::holds_alternative<Cancel>(c)) ++actual.cancels;
        if (std::holds_alternative<Replace>(c)) ++actual.replaces;
        for (const auto& event : apply(c)) {
            if (const auto* trade = std::get_if<Trade>(&event.payload)) {
                ++actual.fills;
                actual.traded_quantity += trade->quantity;
            }
        }
        actual.min_live = std::min(actual.min_live, book.live_order_count());
        actual.max_live = std::max(actual.max_live, book.live_order_count());
    }
    actual.final_live = book.live_order_count();
    const auto& e = w.expected;
    require(actual.adds == e.adds && actual.cancels == e.cancels
            && actual.replaces == e.replaces, "Operation mix");
    require(actual.fills == e.fills && actual.traded_quantity == e.traded_quantity,
            "Expected executions");
    require(actual.min_live == e.min_live && actual.max_live == e.max_live
            && actual.final_live == e.final_live, "Occupancy range");
    require(sequence - 1 == n + w.commands.size() + e.fills, "Expected event count");
    book.validate_invariants();
    if (kind == Kind::cancel) check_depth(book.depth(100), {});
    else check_depth(book.depth(100), initial, kind == Kind::passive ? 2 : 1);
}
} // namespace

int main() {
    try {
        for (const auto kind : kinds) {
            for (const auto seed : {0ULL, 42ULL, 18446744073709551615ULL})
                verify(kind, 20, seed, true);
            // Full planned sizes check outcomes without quadratic oracle scans.
            for (const auto n : {1000U, 10000U}) verify(kind, n, 42, false);
        }
        for (const auto n : {0U, 19U, 21U, 10020U}) {
            bool rejected = false;
            try { (void)generate(Kind::passive, n, 42); }
            catch (const std::invalid_argument&) { rejected = true; }
            require(rejected, "Invalid size must fail before generation");
        }
        bool rejected = false;
        try { (void)generate(static_cast<Kind>(99), 20, 42); }
        catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "Invalid kind");
        std::cout << "Workload determinism, reference comparisons and expected outcomes pass\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
