#include "tcl/kt_tclParser.h"

#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace ktplace::tcl {

namespace {

void appendText(ParsedWord &word, std::string_view text) {
    if (word.parts.empty() || !std::holds_alternative<std::string>(word.parts.back())) {
        word.parts.emplace_back(std::string());
    }
    std::get<std::string>(word.parts.back()) += text;
}

}  // namespace

bool isNameChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

bool isCompleteScript(std::string_view script) {
    if (script.ends_with("\\\n")) {
        return false;
    }
    try {
        (void)Parser(script).parseScript();
    } catch (const IncompleteError &) {
        return false;
    } catch (const Error &) {
        return true;
    }
    return true;
}

ParsedScript Parser::parseScript() {
    return parseCommands(false);
}

ParsedScript Parser::parseCommands(bool isNested) {
    ParsedScript script;
    for (;;) {
        while (!isAtEnd() && (isSpace(peek()) || peek() == ';' || isContinuation())) {
            skipOne();
        }
        if (isNested && peek() == ']') {
            advance();
            return script;
        }
        if (isAtEnd()) {
            if (isNested) {
                throw IncompleteError("missing close-bracket");
            }
            return script;
        }
        if (peek() == '#') {
            skipComment();
        } else {
            script.push_back(parseCommand(isNested));
        }
    }
}

ParsedCommand Parser::parseCommand(bool isNested) {
    ParsedCommand words;
    for (;;) {
        skipBlanks();
        if (isAtEnd() || peek() == '\n' || peek() == ';' || (isNested && peek() == ']')) {
            return words;
        }
        words.push_back(parseWord(isNested));
    }
}

ParsedWord Parser::parseWord(bool isNested) {
    const auto isWordEnd = [this, isNested] {
        return isAtEnd() || isSpace(peek()) || peek() == ';' || (isNested && peek() == ']') ||
               isContinuation();
    };
    const char first = peek();
    if (first != '{' && first != '"') {
        return parseParts(isWordEnd);
    }
    ParsedWord word = first == '{' ? parseBraced() : parseQuoted();
    if (!isWordEnd()) {
        throw Error(first == '{' ? "extra characters after close-brace"
                                 : "extra characters after close-quote");
    }
    return word;
}

ParsedWord Parser::parseParts(auto isEnd) {
    ParsedWord word;
    while (!isEnd()) {
        if (peek() == '$' || peek() == '[' || peek() == '\\') {
            Part part = parseSubstitution();
            if (const auto *text = std::get_if<std::string>(&part)) {
                appendText(word, *text);
            } else {
                word.parts.push_back(std::move(part));
            }
        } else {
            appendText(word, getRest().substr(0, 1));
            advance();
        }
    }
    return word;
}

ParsedWord Parser::parseBraced() {
    advance();
    std::string text;
    for (int depth = 1; !isAtEnd();) {
        if (isContinuation()) {
            skipContinuation();
            text += ' ';
            continue;
        }
        depth += peek() == '{' ? 1 : peek() == '}' ? -1 : 0;
        const std::size_t length = peek() == '\\' ? 2 : 1;
        if (depth > 0) {
            text += getRest().substr(0, length);
        }
        advance(length);
        if (depth == 0) {
            return {.parts = {std::move(text)}, .isBraced = true};
        }
    }
    throw IncompleteError("missing close-brace");
}

ParsedWord Parser::parseQuoted() {
    advance();
    ParsedWord word = parseParts([this] {
        if (isAtEnd()) {
            throw IncompleteError("missing close-quote");
        }
        return peek() == '"';
    });
    advance();
    return word;
}

Part Parser::parseSubstitution() {
    const char kind = peek();
    if (isContinuation()) {
        skipContinuation();
        return " ";
    }
    advance();
    if (kind == '\\') {
        if (isAtEnd()) {
            return "\\";
        }
        const char escaped = getEscaped(peek());
        advance();
        return std::string(1, escaped);
    }
    if (kind == '[') {
        return parseCommands(true);
    }
    if (peek() == '{') {
        const std::size_t close = source.find('}', cursor);
        if (close == std::string_view::npos) {
            throw IncompleteError("missing close-brace for variable name");
        }
        std::string name(source.substr(cursor + 1, close - cursor - 1));
        cursor = close + 1;
        return Variable{std::move(name)};
    }
    const std::size_t begin = cursor;
    while (isNameChar(peek()) || getRest().starts_with("::")) {
        advance(peek() == ':' ? 2 : 1);
    }
    if (cursor == begin) {
        return "$";
    }
    return Variable{std::string(source.substr(begin, cursor - begin))};
}

bool Parser::isContinuation() const {
    if (peek() != '\\') {
        return false;
    }
    const std::string_view rest = getRest();
    const std::size_t next = rest.find_first_not_of(" \t\r", 1);
    return next != std::string_view::npos && rest[next] == '\n';
}

void Parser::skipContinuation() {
    cursor = source.find('\n', cursor) + 1;
    while (peek() == ' ' || peek() == '\t') {
        advance();
    }
}

void Parser::skipOne() {
    if (isContinuation()) {
        skipContinuation();
    } else {
        advance();
    }
}

void Parser::skipBlanks() {
    while (isContinuation() || peek() == ' ' || peek() == '\t' || peek() == '\r') {
        skipOne();
    }
}

void Parser::skipComment() {
    while (!isAtEnd() && peek() != '\n') {
        skipOne();
    }
}

}  // namespace ktplace::tcl
