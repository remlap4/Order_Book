#include "order_book/replay.hpp"
#include "order_book/order_book.hpp"

#include <iostream>
#include <limits>
#include <sstream>
#include <string>

using namespace order_book;

namespace {
int failures = 0;
void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

void valid_input(bool exceptions) {
    std::istringstream input("# header\r\n\n\t ADD 001 BUY 100 5 # note\r\n"
                             "ADD 2 SELL 101 6\nREPLACE 1 99 3\nCANCEL 2");
    if (exceptions) input.exceptions(std::ios::failbit | std::ios::badbit | std::ios::eofbit);
    replay::Reader reader(input);
    auto command = reader.next();
    const auto buy = std::get<Add>(*command);
    check(buy.id == 1 && buy.side == Side::buy && buy.price == 100 && buy.quantity == 5,
          "buy fields and whitespace/comments");
    command = reader.next();
    const auto sell = std::get<Add>(*command);
    check(sell.id == 2 && sell.side == Side::sell && sell.price == 101 && sell.quantity == 6,
          "sell fields");
    command = reader.next();
    const auto replace = std::get<Replace>(*command);
    check(replace.id == 1 && replace.price == 99 && replace.quantity == 3, "replace fields");
    command = reader.next();
    check(std::get<Cancel>(*command).id == 2, "unterminated final line");
    check(!reader.next() && !reader.next(), "EOF is stable");
}
} // namespace

int main() {
    valid_input(false);
    valid_input(true);
    for (const auto* text : {"", "\n \t\r\n# comment", "CANCEL 1\n"}) {
        std::istringstream input(text);
        replay::Reader reader(input);
        while (reader.next()) {}
        check(!reader.next(), "empty or trailing lines end normally");
    }
    // These are representable values, even when engine policy rejects them.
    std::istringstream extremes("ADD 18446744073709551615 BUY -9223372036854775808 18446744073709551615\n"
                               "REPLACE 0 9223372036854775807 0\nCANCEL 0\n");
    replay::Reader bounds(extremes);
    const auto add = std::get<Add>(*bounds.next());
    check(add.id == std::numeric_limits<OrderId>::max()
          && add.price == std::numeric_limits<Price>::min()
          && add.quantity == std::numeric_limits<Quantity>::max(), "integer extremes preserved");
    const auto replace = std::get<Replace>(*bounds.next());
    check(replace.id == 0 && replace.price == std::numeric_limits<Price>::max()
          && replace.quantity == 0, "zero and maximum signed value preserved");
    check(std::get<Cancel>(*bounds.next()).id == 0, "zero ID is engine validation");

    for (const std::string malformed : {
            "ADD", "ADD 1 BUY 100", "ADD 1 BUY 100 1 extra", "CANCEL", "CANCEL 1 2",
            "REPLACE 1 100", "REPLACE 1 100 1 extra", "UNKNOWN 1", "cancel 1",
            "ADD 1 buy 100 1", "ADD 1 OTHER 100 1", "CANCEL -1", "CANCEL -0",
            "CANCEL +1", "CANCEL 18446744073709551616", "CANCEL 1x", "CANCEL 0x10",
            "ADD 1 BUY 9223372036854775808 1", "ADD 1 BUY -9223372036854775809 1",
            "ADD 1 BUY +100 1", "ADD 1 BUY 1.5 1", "ADD 1 BUY 1 -1",
            "ADD 1 BUY 1 +1", "ADD 1 BUY 1 18446744073709551616",
            "REPLACE 1 1 1e3", "CANCEL 1;", "CANCEL 1\v", "CANCEL 1\f"}) {
        std::istringstream input("# header\n\n" + malformed + "\nCANCEL 99\n");
        replay::Reader reader(input);
        bool caught = false;
        try { (void)reader.next(); }
        catch (const replay::ParseError& error) {
            caught = true;
            check(error.line_number() == 3 && std::string(error.what()).starts_with("line 3:"),
                  "syntax error identifies physical line");
        }
        check(caught, malformed.c_str());
        check(!reader.next(), "reader cannot resume after syntax error");
        std::string remaining;
        std::getline(input, remaining);
        check(remaining == "CANCEL 99", "parser does not consume subsequent line");
    }
    std::string nul = "CANCEL 1";
    nul.push_back('\0');
    std::istringstream binary(nul);
    replay::Reader binary_reader(binary);
    try { (void)binary_reader.next(); check(false, "embedded NUL rejected"); }
    catch (const replay::ParseError&) {}

    // Minimal consumer integration proves the parser/engine boundary without
    // coupling file parsing to matching or prescribing an event output format.
    std::istringstream stream("ADD 1 SELL 100 5\nADD 1 BUY 100 2\nCANCEL 99\n"
                              "REPLACE 1 100 0\nADD 2 BUY 100 2\n"
                              "ADD 3 BUY 100 3 extra\nCANCEL 1\n");
    replay::Reader reader(stream);
    OrderBook book;
    std::vector<Event> events;
    try {
        while (const auto command = reader.next()) {
            auto emitted = book.process(*command);
            events.insert(events.end(), emitted.begin(), emitted.end());
            book.validate_invariants();
        }
        check(false, "malformed command stops consumer");
    } catch (const replay::ParseError& error) {
        check(error.line_number() == 6, "consumer error line");
    }
    check(events.size() == 6, "rejections emitted and later valid command executes");
    if (events.size() == 6) {
        check(std::get<Rejected>(events[1].payload).reason == RejectReason::duplicate_id,
              "duplicate rejection");
        check(std::get<Rejected>(events[2].payload).reason == RejectReason::unknown_id,
              "unknown rejection");
        check(std::get<Rejected>(events[3].payload).reason == RejectReason::invalid_quantity,
              "field rejection");
        const auto trade = std::get<Trade>(events[5].payload);
        check(trade.maker_id == 1 && trade.taker_id == 2 && trade.price == 100 && trade.quantity == 2,
              "matching continues after rejections");
        for (std::size_t i = 0; i < events.size(); ++i) check(events[i].sequence == i + 1, "event sequence");
    }
    check(book.live_order_count() == 1 && book.best_ask()->total_quantity == 3,
          "malformed line and subsequent cancel never execute");
    check(!reader.next(), "failed consumer stays stopped");
    book.validate_invariants();

    for (bool exceptions : {false, true}) {
        std::istringstream broken("CANCEL 1");
        broken.setstate(std::ios::badbit);
        if (exceptions) {
            try { broken.exceptions(std::ios::badbit); } catch (const std::ios_base::failure&) {}
        }
        replay::Reader failed(broken);
        try { (void)failed.next(); check(false, "I/O failure is not EOF"); }
        catch (const std::ios_base::failure&) {}
        check(!failed.next(), "I/O failure stops reader");
    }
    return failures == 0 ? 0 : 1;
}
