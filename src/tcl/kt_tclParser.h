#pragma once

#include "tcl/kt_tclValue.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ktplace::tcl {

class IncompleteError : public Error {
public:
    using Error::Error;
};

struct ParsedWord;

using ParsedCommand = std::vector<ParsedWord>;
using ParsedScript = std::vector<ParsedCommand>;

struct Variable {
    std::string name;
};

using Part = std::variant<std::string, Variable, ParsedScript>;

struct ParsedWord {
    std::vector<Part> parts;
    bool isBraced = false;
};

class Parser {
public:
    explicit Parser(std::string_view text) : source(text) {}

    [[nodiscard]] ParsedScript parseScript();

    [[nodiscard]] ParsedWord parseBraced();
    [[nodiscard]] ParsedWord parseQuoted();
    [[nodiscard]] Part parseSubstitution();

    [[nodiscard]] bool isAtEnd() const {
        return cursor >= source.size();
    }
    [[nodiscard]] char peek(std::size_t ahead = 0) const {
        return cursor + ahead < source.size() ? source[cursor + ahead] : '\0';
    }
    [[nodiscard]] std::string_view getRest() const {
        return source.substr(cursor);
    }
    void advance(std::size_t count = 1) {
        cursor += count;
    }

private:
    [[nodiscard]] ParsedScript parseCommands(bool isNested);
    [[nodiscard]] ParsedCommand parseCommand(bool isNested);
    [[nodiscard]] ParsedWord parseWord(bool isNested);
    [[nodiscard]] ParsedWord parseParts(auto isEnd);
    [[nodiscard]] bool isContinuation() const;
    void skipContinuation();
    void skipOne();
    void skipBlanks();
    void skipComment();

    std::string_view source;
    std::size_t cursor = 0;
};

[[nodiscard]] bool isNameChar(char c);
[[nodiscard]] bool isCompleteScript(std::string_view script);

}  // namespace ktplace::tcl
