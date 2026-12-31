#include "tcl/kt_tclValue.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace ktplace::tcl {

namespace {

constexpr std::string_view listSpecials = " \t\n\r;\"{}[]$\\";
constexpr double integerLimit = 9.2e18;

template <typename Number>
std::optional<Number> parseAll(std::string_view text) {
    Number value{};
    const char *end = text.data() + text.size();
    const auto [stop, error] = std::from_chars(text.data(), end, value);
    return error == std::errc{} && stop == end ? std::optional(value) : std::nullopt;
}

using Scalar = std::variant<std::monostate, std::int64_t, double, bool>;

Scalar parseScalar(std::string_view text) {
    if (text == "true" || text == "false") {
        return text == "true";
    }
    if (text.starts_with('+')) {
        text.remove_prefix(1);
    }
    const std::size_t first = text.starts_with('-') ? 1 : 0;
    if (first >= text.size() ||
        (std::isdigit(static_cast<unsigned char>(text[first])) == 0 && text[first] != '.')) {
        return {};
    }
    if (const auto integer = parseAll<std::int64_t>(text)) {
        return *integer;
    }
    if (const auto real = parseAll<double>(text)) {
        return *real;
    }
    return {};
}

template <typename Number>
Number getNumber(const Scalar &scalar, const std::string &text) {
    return std::visit(
        [&text](const auto &held) -> Number {
            using Held = std::decay_t<decltype(held)>;
            if constexpr (std::is_same_v<Held, std::monostate>) {
                throw Error(std::format("expected a number but got \"{}\"", text));
            } else {
                if constexpr (std::is_same_v<Held, double> && std::is_integral_v<Number>) {
                    if (!(std::abs(held) < integerLimit)) {
                        throw Error(std::format("{} is too large for an integer", held));
                    }
                }
                return static_cast<Number>(held);
            }
        },
        scalar);
}

bool isBalanced(std::string_view text) {
    int depth = 0;
    for (const char c : text) {
        depth += c == '{' ? 1 : c == '}' ? -1 : 0;
        if (depth < 0) {
            return false;
        }
    }
    return depth == 0;
}

std::string getListElement(const std::string &text) {
    if (!text.empty() && text.find_first_of(listSpecials) == std::string::npos) {
        return text;
    }
    if (isBalanced(text) && !text.contains('\\')) {
        return "{" + text + "}";
    }
    std::string out;
    for (const char c : text) {
        if (c == '\n') {
            out += "\\n";
            continue;
        }
        if (listSpecials.contains(c)) {
            out += '\\';
        }
        out += c;
    }
    return out;
}

class ListReader {
public:
    explicit ListReader(std::string_view text) : source(text) {}

    std::vector<Value> read() {
        std::vector<Value> items;
        while (skipSpace()) {
            const char c = source[cursor];
            items.push_back(Value::string(c == '{'   ? readBraced()
                                          : c == '"' ? readQuoted()
                                                     : readBare()));
        }
        return items;
    }

private:
    bool skipSpace() {
        while (cursor < source.size() && isSpace(source[cursor])) {
            ++cursor;
        }
        return cursor < source.size();
    }

    std::string readBraced() {
        const std::size_t begin = ++cursor;
        for (int depth = 1; cursor < source.size(); ++cursor) {
            depth += source[cursor] == '{' ? 1 : source[cursor] == '}' ? -1 : 0;
            if (depth == 0) {
                return std::string(source.substr(begin, cursor++ - begin));
            }
        }
        throw Error("unmatched open brace in list");
    }

    std::string readQuoted() {
        ++cursor;
        std::string item = readUntil([](char c) {
            return c == '"';
        });
        if (cursor == source.size()) {
            throw Error("unmatched open quote in list");
        }
        ++cursor;
        return item;
    }

    std::string readBare() {
        return readUntil(isSpace);
    }

    std::string readUntil(auto isEnd) {
        std::string item;
        for (; cursor < source.size() && !isEnd(source[cursor]); ++cursor) {
            const bool escaped = source[cursor] == '\\' && cursor + 1 < source.size();
            item += escaped ? getEscaped(source[++cursor]) : source[cursor];
        }
        return item;
    }

    std::string_view source;
    std::size_t cursor = 0;
};

}  // namespace

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

char getEscaped(char c) {
    switch (c) {
        case 'n':
            return '\n';
        case 't':
            return '\t';
        case 'r':
            return '\r';
        default:
            return c;
    }
}

std::string getLowerCase(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

Value Value::integer(std::int64_t value) {
    return Value(Data(value));
}

Value Value::real(double value) {
    return Value(Data(value));
}

Value Value::boolean(bool value) {
    return Value(Data(value));
}

Value Value::list(std::vector<Value> items) {
    return Value(Data(std::move(items)));
}

Value Value::string(std::string text) {
    return Value(Data(std::move(text)));
}

Value Value::braced(std::string text) {
    Value value = string(std::move(text));
    value.isBraced = true;
    return value;
}

Value Value::getUnbraced() && {
    isBraced = false;
    return std::move(*this);
}

Value::Kind Value::getKind() const {
    struct Visitor {
        bool isBraced;
        Kind operator()(const std::string &text) const {
            const Scalar scalar = isBraced ? Scalar{} : parseScalar(text);
            return std::holds_alternative<std::int64_t>(scalar) ? Kind::Int
                   : std::holds_alternative<double>(scalar)     ? Kind::Double
                   : std::holds_alternative<bool>(scalar)       ? Kind::Bool
                                                                : Kind::String;
        }
        Kind operator()(std::int64_t) const {
            return Kind::Int;
        }
        Kind operator()(double) const {
            return Kind::Double;
        }
        Kind operator()(bool) const {
            return Kind::Bool;
        }
        Kind operator()(const List &) const {
            return Kind::List;
        }
    };
    return std::visit(Visitor{isBraced}, data);
}

bool Value::isNumeric() const {
    const Kind kind = getKind();
    return kind != Kind::String && kind != Kind::List;
}

std::int64_t Value::asInt() const {
    if (const auto *integer = std::get_if<std::int64_t>(&data)) {
        return *integer;
    }
    const std::string text = asString();
    return getNumber<std::int64_t>(parseScalar(text), text);
}

double Value::asDouble() const {
    if (const auto *real = std::get_if<double>(&data)) {
        return *real;
    }
    const std::string text = asString();
    return getNumber<double>(parseScalar(text), text);
}

bool Value::asBool() const {
    const std::string text = getLowerCase(asString());
    if (text == "yes" || text == "on" || text == "true") {
        return true;
    }
    if (text == "no" || text == "off" || text == "false") {
        return false;
    }
    const Scalar scalar = parseScalar(text);
    if (std::holds_alternative<std::monostate>(scalar)) {
        throw Error(std::format("expected on or off, true or false, or a number but got \"{}\"",
                                asString()));
    }
    return getNumber<double>(scalar, text) != 0.0;
}

std::vector<Value> Value::asList() const {
    if (const auto *items = std::get_if<List>(&data)) {
        return *items;
    }
    return ListReader(asString()).read();
}

std::string Value::asString() const {
    struct Visitor {
        std::string operator()(const std::string &text) const {
            return text;
        }
        std::string operator()(std::int64_t value) const {
            return std::to_string(value);
        }
        std::string operator()(double value) const {
            return std::format("{}", value);
        }
        std::string operator()(bool value) const {
            return value ? "1" : "0";
        }
        std::string operator()(const List &items) const {
            std::string out;
            for (const Value &item : items) {
                out += out.empty() ? "" : " ";
                out += getListElement(item.asString());
            }
            return out;
        }
    };
    return std::visit(Visitor{}, data);
}

}  // namespace ktplace::tcl
