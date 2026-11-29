#include "order_book/order_book.hpp"
#include "order_book/replay.hpp"

#include <fstream>
#include <iostream>
#include <locale>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace {
using namespace order_book;

const char* name(CommandKind kind) {
    switch (kind) {
    case CommandKind::add: return "ADD";
    case CommandKind::cancel: return "CANCEL";
    case CommandKind::replace: return "REPLACE";
    }
    throw std::logic_error("unknown command kind");
}

const char* name(RejectReason reason) {
    switch (reason) {
    case RejectReason::invalid_id: return "invalid_id";
    case RejectReason::invalid_side: return "invalid_side";
    case RejectReason::invalid_price: return "invalid_price";
    case RejectReason::invalid_quantity: return "invalid_quantity";
    case RejectReason::duplicate_id: return "duplicate_id";
    case RejectReason::unknown_id: return "unknown_id";
    case RejectReason::capacity_exceeded: return "capacity_exceeded";
    }
    throw std::logic_error("unknown rejection reason");
}

void write_event(const Event& event) {
    std::cout << event.sequence << ' ';
    std::visit([](const auto& payload) {
        using T = std::decay_t<decltype(payload)>;
        if constexpr (std::is_same_v<T, Accepted>) {
            std::cout << "ACCEPTED " << name(payload.kind) << ' ' << payload.id;
        } else if constexpr (std::is_same_v<T, Rejected>) {
            std::cout << "REJECTED " << name(payload.kind) << ' ' << payload.id
                      << ' ' << name(payload.reason);
        } else {
            std::cout << "TRADE " << payload.maker_id << ' ' << payload.taker_id
                      << ' ' << payload.price << ' ' << payload.quantity;
        }
    }, event.payload);
    std::cout << '\n';
}

void write_side(const char* side, const std::vector<Level>& levels) {
    if (levels.empty()) std::cout << side << " EMPTY\n";
    for (const auto& level : levels) {
        std::cout << side << ' ' << level.price << ' ' << level.total_quantity
                  << ' ' << level.order_count << '\n';
    }
}

void run_replay(std::istream& input) {
    // Each invocation owns a fresh book and sequence. Consume owned event batches
    // before reading another command; a parser/engine/output exception is terminal.
    OrderBook book;
    replay::Reader reader(input);
    while (const auto command = reader.next()) {
        for (const auto& event : book.process(*command)) write_event(event);
    }
    // The live-order bound also bounds the number of levels. Emit all final
    // levels in canonical price order, without exposing internal FIFO handles.
    const auto snapshot = book.depth(max_live_orders);
    std::cout << "FINAL " << book.live_order_count() << '\n';
    write_side("BID", snapshot.bids);
    write_side("ASK", snapshot.asks);
}
} // namespace

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "usage: order_book_replay_cli <file|->\n";
        return 2;
    }
    try {
        // Decimal output is independent of the environment's locale. Detect
        // buffered write failures before reporting success to a shell pipeline.
        std::cout.imbue(std::locale::classic());
        std::cout.exceptions(std::ios::badbit | std::ios::failbit);
        if (std::string_view(argv[1]) == "-") {
            run_replay(std::cin);
        } else {
            std::ifstream input(argv[1]);
            if (!input) throw std::runtime_error("cannot open input file");
            run_replay(input);
        }
        std::cout.flush();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
