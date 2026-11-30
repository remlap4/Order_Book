#include "reference_book.hpp"
#include "order_book_impl.hpp"

#include <iostream>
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
} // namespace

int main() {
    try {
        contract_examples();
        handwritten_scenarios();
        std::cout << "Reference model scenarios passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
