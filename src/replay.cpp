#include "order_book/replay.hpp"

#include <array>
#include <charconv>
#include <limits>
#include <string_view>

namespace order_book::replay {
namespace {
bool whitespace(char value) {
    return value == ' ' || value == '\t' || value == '\r';
}

// from_chars is locale independent and never converts a negative token into an
// unsigned value. Requiring full consumption excludes suffixes and decimal dots.
template<class T>
T number(std::string_view token, std::size_t line, const char* field) {
    T value{};
    const auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), value);
    if (error != std::errc{} || end != token.data() + token.size()) {
        throw ParseError(line, std::string("invalid or out-of-range ") + field);
    }
    return value;
}

std::optional<Command> parse(std::string_view line, std::size_t line_number) {
    line = line.substr(0, line.find('#'));
    // Fixed token storage bounds metadata allocation and detects excess fields
    // before any command can escape the parser. Views never outlive this call.
    std::array<std::string_view, 5> tokens{};
    std::size_t count = 0;
    while (!line.empty()) {
        if (whitespace(line.front())) {
            line.remove_prefix(1);
            continue;
        }
        if (count == tokens.size()) throw ParseError(line_number, "too many fields");
        const auto end = line.find_first_of(" \t\r");
        tokens[count++] = line.substr(0, end);
        line.remove_prefix(end == std::string_view::npos ? line.size() : end);
    }
    if (count == 0) return std::nullopt;
    const auto op = tokens[0];
    const std::size_t expected = op == "ADD" ? 5 : op == "CANCEL" ? 2 : op == "REPLACE" ? 4 : 0;
    if (expected == 0) throw ParseError(line_number, "unknown command");
    if (count != expected) throw ParseError(line_number, "wrong field count");
    const auto id = number<OrderId>(tokens[1], line_number, "ID");
    if (op == "CANCEL") return Cancel{id};
    if (op == "REPLACE") {
        return Replace{id, number<Price>(tokens[2], line_number, "price"),
                       number<Quantity>(tokens[3], line_number, "quantity")};
    }
    if (tokens[2] != "BUY" && tokens[2] != "SELL") {
        throw ParseError(line_number, "side must be BUY or SELL");
    }
    return Add{id, tokens[2] == "BUY" ? Side::buy : Side::sell,
               number<Price>(tokens[3], line_number, "price"),
               number<Quantity>(tokens[4], line_number, "quantity")};
}
} // namespace

ParseError::ParseError(std::size_t line, const std::string& reason)
    : std::runtime_error("line " + std::to_string(line) + ": " + reason), line_(line) {}

std::optional<Command> Reader::next() {
    if (stopped_) return std::nullopt;
    try {
        std::string line;
        for (;;) {
            // Handle exception-enabled streams as well as ordinary streams. A
            // final unterminated line is valid; a partial line after I/O failure
            // must never be submitted as a command.
            try {
                std::getline(input_, line);
            } catch (const std::ios_base::failure&) {
                if (input_.bad() || !input_.eof()) throw;
            }
            if (input_.bad() || (input_.fail() && !input_.eof())) {
                throw std::ios_base::failure("replay input read failed");
            }
            if (input_.fail()) {
                stopped_ = true;
                return std::nullopt;
            }
            if (line_ == std::numeric_limits<std::size_t>::max()) {
                throw std::overflow_error("replay line number exhausted");
            }
            ++line_;
            if (auto command = parse(line, line_)) return command;
        }
    } catch (...) {
        // A caller cannot catch an error and accidentally resume past bad input.
        stopped_ = true;
        throw;
    }
}
} // namespace order_book::replay
