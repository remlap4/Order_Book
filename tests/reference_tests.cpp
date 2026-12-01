#include "reference_book.hpp"
#include "order_book_impl.hpp"

#include <array>
#include <charconv>
#include <iostream>
#include <random>
#include <string_view>
#include <string>
#include <tuple>

namespace order_book::detail {
// Observe owned nodes directly, independently of the engine's aggregate queries.
// The existing friend seam keeps order-level diagnostics out of the public API.
struct OrderBookTestAccess {
    static std::vector<Add> state(const OrderBook& book) {
        std::vector<Add> result;
        const auto& storage = book.impl_->storage;
        for (auto level = storage.bids.rbegin(); level != storage.bids.rend(); ++level)
            for (const auto& order : level->second.orders)
                result.push_back({order.id, Side::buy, level->first, order.quantity});
        for (const auto& [price, level] : storage.asks)
            for (const auto& order : level.orders)
                result.push_back({order.id, Side::sell, price, order.quantity});
        return result;
    }
};
} // namespace order_book::detail

using namespace order_book;
namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
bool equal(const Add& a, const Add& b) {
    return std::tie(a.id, a.side, a.price, a.quantity) == std::tie(b.id, b.side, b.price, b.quantity);
}
bool equal(const Level& a, const Level& b) {
    return std::tie(a.price, a.total_quantity, a.order_count)
        == std::tie(b.price, b.total_quantity, b.order_count);
}
bool equal(const Event& a, const Event& b) {
    if (a.sequence != b.sequence || a.payload.index() != b.payload.index()) return false;
    return std::visit([&](const auto& x) {
        using T = std::decay_t<decltype(x)>;
        const auto& y = std::get<T>(b.payload);
        if constexpr (std::is_same_v<T, Accepted>)
            return x.kind == y.kind && x.id == y.id;
        else if constexpr (std::is_same_v<T, Rejected>)
            return x.kind == y.kind && x.id == y.id && x.reason == y.reason;
        else return std::tie(x.maker_id, x.taker_id, x.price, x.quantity)
            == std::tie(y.maker_id, y.taker_id, y.price, y.quantity);
    }, a.payload);
}
template<class T>
void compare(const std::vector<T>& a, const std::vector<T>& b, const char* message) {
    require(a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
        [](const T& x, const T& y) { return equal(x, y); }), message);
}
void compare_state(const OrderBook& book, const test::ReferenceBook& reference) {
    compare(detail::OrderBookTestAccess::state(book), reference.state(), "per-order state/FIFO mismatch");
    require(book.live_order_count() == reference.state().size(), "live count mismatch");
    for (const auto limit : {std::size_t{0}, std::size_t{1}, max_live_orders}) {
        const auto actual = book.depth(limit);
        const auto expected = reference.depth(limit);
        compare(actual.bids, expected.bids, "bid depth mismatch");
        compare(actual.asks, expected.asks, "ask depth mismatch");
    }
    const auto expected = reference.depth(1);
    const auto check_best = [](const std::optional<Level>& actual, const std::vector<Level>& levels) {
        require(actual.has_value() == !levels.empty(), "best price presence mismatch");
        if (actual) require(equal(*actual, levels.front()), "best level mismatch");
    };
    check_best(book.best_bid(), expected.bids);
    check_best(book.best_ask(), expected.asks);
}
void scenario(const char* name, const std::vector<Command>& commands) {
    OrderBook book;
    test::ReferenceBook reference;
    compare_state(book, reference);
    std::size_t index = 0;
    try {
        for (const auto& command : commands) {
            ++index;
            const auto expected = reference.process(command);
            compare(book.process(command), expected, "event mismatch");
            book.validate_invariants();
            compare_state(book, reference);
        }
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string(name) + " command " + std::to_string(index) + ": " + error.what());
    }
}

// Anchor the oracle to literal contract outcomes, so agreement alone cannot
// bless a shared interpretation error in FIFO, replacement, or event ordering.
void contract_examples() {
    test::ReferenceBook reference;
    compare(reference.process(Add{1, Side::sell, 100, 5}),
            std::vector<Event>{{1, Accepted{CommandKind::add, 1}}}, "literal first ack");
    compare(reference.process(Add{2, Side::sell, 100, 4}),
            std::vector<Event>{{2, Accepted{CommandKind::add, 2}}}, "literal second ack");
    compare(reference.process(Add{3, Side::buy, 101, 7}), std::vector<Event>{
        {3, Accepted{CommandKind::add, 3}}, {4, Trade{1, 3, 100, 5}},
        {5, Trade{2, 3, 100, 2}}}, "literal matching events");
    compare(reference.state(), std::vector<Add>{{2, Side::sell, 100, 2}}, "literal matching state");

    test::ReferenceBook replacement;
    (void)replacement.process(Add{10, Side::buy, 99, 5});
    (void)replacement.process(Add{11, Side::buy, 99, 5});
    compare(replacement.process(Replace{10, 99, 3}),
            std::vector<Event>{{3, Accepted{CommandKind::replace, 10}}}, "literal replace ack");
    compare(replacement.process(Replace{11, 99, 0}),
            std::vector<Event>{{4, Rejected{CommandKind::replace, 11, RejectReason::invalid_quantity}}},
            "literal rejection");
    compare(replacement.process(Add{12, Side::sell, 99, 6}), std::vector<Event>{
        {5, Accepted{CommandKind::add, 12}}, {6, Trade{11, 12, 99, 5}},
        {7, Trade{10, 12, 99, 1}}}, "literal replacement priority");
    compare(replacement.state(), std::vector<Add>{{10, Side::buy, 99, 2}}, "literal replacement state");
}

void handwritten_scenarios() {
    // Reflect prices around 100 to exercise both sides with the same lifecycle.
    // IDs and insertion prices deliberately disagree with matching priority.
    for (const auto side : {Side::buy, Side::sell}) {
        const auto other = side == Side::buy ? Side::sell : Side::buy;
        const auto price = [side](Price p) { return side == Side::sell ? p : 200 - p; };
        scenario("sweep/partial/residual/reuse", {
            Add{90, side, price(103), 4}, Add{20, side, price(101), 3},
            Add{10, side, price(101), 5}, Add{30, side, price(102), 2},
            Add{40, other, price(101), 4}, Add{41, other, price(102), 8},
            Cancel{41}, Add{20, other, price(104), 4},
            Add{90, side, price(105), 1}, Cancel{90}, Cancel{90}});
        scenario("cancel positions and replacement priority", {
            Add{9, side, price(100), 3}, Add{2, side, price(100), 4},
            Add{7, side, price(100), 5}, Add{6, side, price(100), 2},
            Cancel{2}, Cancel{6}, Replace{9, price(100), 3},
            Replace{7, price(100), 2}, Replace{9, price(100), 0},
            Add{11, other, price(100), 4}, Cancel{7},
            Add{2, side, price(101), 2}, Replace{2, price(100), 6}, Cancel{2}});
        scenario("crossing replacement", {
            Add{1, side, price(101), 2}, Add{2, side, price(102), 3},
            Add{3, side, price(103), 4}, Add{4, other, price(99), 1},
            Replace{4, price(102), 4}, Add{4, other, price(99), 1},
            Replace{4, price(105), 6}, Cancel{4},
            Add{6, side, price(103), 5}, Add{5, other, price(100), 1},
            Replace{5, price(105), 5}, Cancel{5}});
    }
    const auto invalid_side = static_cast<Side>(255);
    scenario("validation precedence and boundaries", {
        Add{1, Side::buy, 1, max_quantity}, Add{2, Side::sell, max_price, max_quantity},
        Add{0, invalid_side, 0, 0}, Add{1, invalid_side, 0, 0},
        Add{1, Side::buy, 0, 0}, Add{1, Side::buy, 1, 0}, Add{1, Side::buy, 1, 1},
        Add{3, Side::buy, std::numeric_limits<Price>::min(), 1},
        Add{3, Side::buy, std::numeric_limits<Price>::max(), 1},
        Add{3, Side::buy, 1, std::numeric_limits<Quantity>::max()},
        Replace{0, 0, 0}, Replace{99, 0, 0}, Replace{99, 1, 0}, Replace{99, 1, 1},
        Replace{1, max_price + 1, 1}, Replace{1, 1, max_quantity + 1},
        Cancel{0}, Cancel{99}, Cancel{1}, Cancel{1},
        Add{std::numeric_limits<OrderId>::max(), Side::buy, max_price, max_quantity},
        Add{2, Side::buy, 1, 1}, Cancel{2}});
    scenario("empty", {});
}
// Use the standardized engine directly: modulo mapping is intentionally simple
// and reproducible across standard libraries (no distribution implementation).
// A small ID pool bounds oracle cost and naturally exercises reuse/duplicates.
Command generate(std::mt19937_64& random, const test::ReferenceBook& reference,
                 std::size_t index) {
    const auto pick = [&](std::uint64_t bound) { return random() % bound; };
    const auto state = reference.state();
    const Add* live = state.empty() ? nullptr : &state[static_cast<std::size_t>(pick(state.size()))];
    OrderId id = 1 + pick(256);
    const auto operation = pick(100);
    if (live && pick(100) < (operation < 55 ? 15U : 80U)) id = live->id;
    const auto side = pick(2) == 0 ? Side::buy : Side::sell;
    Price price = 95 + static_cast<Price>(pick(11));
    Quantity quantity = 1 + pick(30);
    // Alternate accumulation and crossing phases to maintain queues as well as
    // exercise sweeps, rather than allowing every small order to immediately fill.
    if ((index / 250) % 2 == 0) {
        price = side == Side::buy ? 95 + static_cast<Price>(pick(5))
                                  : 101 + static_cast<Price>(pick(5));
    } else if (pick(5) == 0) {
        price = side == Side::buy ? 110 : 90;
        quantity = 200;
    }
    if (operation >= 75 && live && id == live->id && pick(4) == 0) {
        price = live->price;
        quantity = pick(2) == 0 ? live->quantity : std::max(Quantity{1}, live->quantity / 2);
    }
    auto submitted_side = side;
    // Include representable invalid fields, combined errors, and valid extremes.
    // Capacity and sequence exhaustion require separate dedicated boundary tests.
    switch (pick(40)) {
    case 0: id = 0; break;
    case 1: submitted_side = static_cast<Side>(255); break;
    case 2: price = 0; break;
    case 3: price = -1; break;
    case 4: price = max_price + 1; break;
    case 5: quantity = 0; break;
    case 6: quantity = max_quantity + 1; break;
    case 7: quantity = std::numeric_limits<Quantity>::max(); break;
    case 8: price = std::numeric_limits<Price>::min(); break;
    case 9: price = std::numeric_limits<Price>::max(); break;
    case 10: id = std::numeric_limits<OrderId>::max(); break;
    case 11: price = max_price; quantity = max_quantity; break;
    case 12: id = 0; price = 0; quantity = 0; break;
    default: break;
    }
    if (operation < 55) return Add{id, submitted_side, price, quantity};
    if (operation < 75) return Cancel{id};
    return Replace{id, price, quantity};
}

// C++ initializers preserve invalid enum values that the text replay grammar
// deliberately cannot express. The prefix can be pasted into scenario().
void print_command(std::ostream& output, const Command& command) {
    std::visit([&](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, Add>)
            output << "Add{" << value.id << "ULL, static_cast<Side>("
                   << static_cast<unsigned>(value.side) << "), ";
        else if constexpr (std::is_same_v<T, Replace>) output << "Replace{" << value.id << "ULL, ";
        else output << "Cancel{" << value.id << "ULL";
        if constexpr (!std::is_same_v<T, Cancel>) {
            // The magnitude of INT64_MIN is not a signed decimal C++ literal.
            if (value.price == std::numeric_limits<Price>::min())
                output << "std::numeric_limits<Price>::min()";
            else output << value.price << "LL";
            output << ", " << value.quantity << "ULL";
        }
        output << "},\n";
    }, command);
}

void randomized(std::uint64_t seed) {
    std::mt19937_64 random(seed);
    OrderBook book;
    test::ReferenceBook reference;
    std::vector<Command> prefix;
    constexpr std::size_t count = 5000;
    prefix.reserve(count);
    try {
        compare_state(book, reference);
        for (std::size_t i = 0; i < count; ++i) {
            prefix.push_back(generate(random, reference, i));
            const auto expected = reference.process(prefix.back());
            compare(book.process(prefix.back()), expected, "event mismatch");
            book.validate_invariants();
            compare_state(book, reference);
        }
    } catch (const std::exception& error) {
        // Every earlier prefix passed all checks. This is the shortest failing
        // prefix of this stream, not a globally minimized command subsequence.
        std::cerr << "Differential seed=" << seed << " command=" << prefix.size()
                  << ": " << error.what() << "\n"
                  << "Reproduce: order_book_reference_tests --randomized " << seed
                  << "\nShortest checked failing prefix (C++ Command initializers):\n";
        for (const auto& command : prefix) print_command(std::cerr, command);
        throw;
    }
    std::cout << "Differential seed=" << seed << ": " << count << " commands passed\n";
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc > 1) {
            require(std::string_view(argv[1]) == "--randomized" && argc <= 3,
                    "Usage: order_book_reference_tests [--randomized [seed]]");
            if (argc == 3) {
                const std::string_view text(argv[2]);
                std::uint64_t seed = 0;
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), seed);
                require(parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size(),
                        "Seed must be an unsigned decimal integer");
                randomized(seed);
            } else {
                for (const auto seed : std::array<std::uint64_t, 8>{0, 1, 7, 42, 2026, 65537,
                         0xdeadbeefULL, std::numeric_limits<std::uint64_t>::max()}) randomized(seed);
            }
            return 0;
        }
        contract_examples();
        handwritten_scenarios();
        std::cout << "Reference model scenarios passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
