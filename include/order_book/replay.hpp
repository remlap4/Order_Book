#pragma once

#include "order_book/types.hpp"

#include <istream>
#include <stdexcept>
#include <string>

namespace order_book::replay {

class ParseError : public std::runtime_error {
public:
    ParseError(std::size_t line, const std::string& reason);
    [[nodiscard]] std::size_t line_number() const noexcept { return line_; }
private:
    std::size_t line_;
};

// Borrows the stream, which must outlive this reader. Reads and validates a whole
// physical line before returning an owned command. Blank/comment lines are skipped.
// Syntax errors include a 1-based line number and permanently stop this reader;
// EOF returns nullopt. Stream failures throw ios_base::failure and also stop it.
// Engine validation is deliberately separate: representable zero/out-of-policy
// fields are returned to the caller for normal sequenced engine rejection.
class Reader {
public:
    explicit Reader(std::istream& input) : input_(input) {}
    [[nodiscard]] std::optional<Command> next();
private:
    std::istream& input_;
    std::size_t line_ = 0;
    bool stopped_ = false;
};

} // namespace order_book::replay
