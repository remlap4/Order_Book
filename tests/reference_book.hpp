#pragma once

#include "order_book/types.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace order_book::test {

// Test oracle: a single owning vector in arrival order, with no index, price
// levels, cached totals, or production validation/matching helpers. Erasing an
// order preserves survivors' priority; replacement appends a fresh arrival.
class ReferenceBook {
public:
    [[nodiscard]] std::vector<Event> process(const Command& command) {
        if (next_sequence_ > std::numeric_limits<Sequence>::max()
                                 - static_cast<Sequence>(max_live_orders) - 1) {
            throw std::overflow_error("Reference event sequence exhausted");
        }
        return std::visit([&](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            constexpr auto kind = std::is_same_v<T, Add> ? CommandKind::add
                : std::is_same_v<T, Cancel> ? CommandKind::cancel : CommandKind::replace;
            std::optional<RejectReason> error;
            if (value.id == 0) error = RejectReason::invalid_id;
            if constexpr (std::is_same_v<T, Add>) {
                if (!error && value.side != Side::buy && value.side != Side::sell)
                    error = RejectReason::invalid_side;
            }
            if constexpr (!std::is_same_v<T, Cancel>) {
                if (!error && (value.price <= 0 || value.price > max_price))
                    error = RejectReason::invalid_price;
                if (!error && (value.quantity == 0 || value.quantity > max_quantity))
                    error = RejectReason::invalid_quantity;
            }
            auto found = std::find_if(orders_.begin(), orders_.end(),
                [&](const Add& order) { return order.id == value.id; });
            if constexpr (std::is_same_v<T, Add>) {
                if (!error && found != orders_.end()) error = RejectReason::duplicate_id;
                if (!error && orders_.size() >= max_live_orders)
                    error = RejectReason::capacity_exceeded;
            } else {
                if (!error && found == orders_.end()) error = RejectReason::unknown_id;
            }
            if (error) return std::vector<Event>{{next_sequence_++, Rejected{kind, value.id, *error}}};

            std::vector<Event> events{{next_sequence_++, Accepted{kind, value.id}}};
            if constexpr (std::is_same_v<T, Cancel>) {
                orders_.erase(found);
            } else {
                Add incoming{};
                if constexpr (std::is_same_v<T, Add>) incoming = value;
                else {
                    incoming = {value.id, found->side, value.price, value.quantity};
                    orders_.erase(found);
                }
                // Each fill scans every order for the best eligible price.
                // Strict price improvement keeps the earliest equal-price maker.
                while (incoming.quantity != 0) {
                    auto maker = orders_.end();
                    for (auto it = orders_.begin(); it != orders_.end(); ++it) {
                        if (it->side == incoming.side) continue;
                        const bool buy = incoming.side == Side::buy;
                        if (buy ? it->price > incoming.price : it->price < incoming.price) continue;
                        if (maker == orders_.end()
                            || (buy ? it->price < maker->price : it->price > maker->price)) maker = it;
                    }
                    if (maker == orders_.end()) break;
                    const auto filled = std::min(incoming.quantity, maker->quantity);
                    events.push_back({next_sequence_++, Trade{maker->id, incoming.id, maker->price, filled}});
                    incoming.quantity -= filled;
                    maker->quantity -= filled;
                    if (maker->quantity == 0) orders_.erase(maker);
                }
                if (incoming.quantity != 0) orders_.push_back(incoming);
            }
            return events;
        }, command);
    }

    // Canonical owned state: bids best-to-worst, then asks best-to-worst, FIFO
    // within each level. Stable sorting retains arrival order without timestamps.
    [[nodiscard]] std::vector<Add> state() const {
        auto result = orders_;
        std::stable_sort(result.begin(), result.end(), [](const Add& a, const Add& b) {
            if (a.side != b.side) return a.side == Side::buy;
            return a.side == Side::buy ? a.price > b.price : a.price < b.price;
        });
        return result;
    }

    [[nodiscard]] DepthSnapshot depth(std::size_t limit) const {
        DepthSnapshot result;
        for (const auto& order : state()) {
            auto& levels = order.side == Side::buy ? result.bids : result.asks;
            if (!levels.empty() && levels.back().price == order.price) {
                levels.back().total_quantity += order.quantity;
                ++levels.back().order_count;
            } else {
                levels.push_back({order.price, order.quantity, 1});
            }
        }
        if (result.bids.size() > limit) result.bids.resize(limit);
        if (result.asks.size() > limit) result.asks.resize(limit);
        return result;
    }

private:
    std::vector<Add> orders_;
    Sequence next_sequence_ = 1;
};

} // namespace order_book::test
