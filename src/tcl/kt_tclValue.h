#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ktplace::tcl {

class Error : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Value {
public:
    enum class Kind { Int, Double, Bool, List, String };

    Value() = default;

    [[nodiscard]] static Value integer(std::int64_t value);
    [[nodiscard]] static Value real(double value);
    [[nodiscard]] static Value boolean(bool value);
    [[nodiscard]] static Value list(std::vector<Value> items);
    [[nodiscard]] static Value string(std::string text);
    [[nodiscard]] static Value braced(std::string text);

    [[nodiscard]] Kind getKind() const;
    [[nodiscard]] bool isInt() const {
        return getKind() == Kind::Int;
    }
    [[nodiscard]] bool isDouble() const {
        return getKind() == Kind::Double;
    }
    [[nodiscard]] bool isList() const {
        return getKind() == Kind::List;
    }
    [[nodiscard]] bool isNumeric() const;

    [[nodiscard]] std::int64_t asInt() const;
    [[nodiscard]] double asDouble() const;
    [[nodiscard]] bool asBool() const;
    [[nodiscard]] std::vector<Value> asList() const;
    [[nodiscard]] std::string asString() const;

    [[nodiscard]] Value getUnbraced() &&;

private:
    using List = std::vector<Value>;
    using Data = std::variant<std::string, std::int64_t, double, bool, List>;

    explicit Value(Data content) : data(std::move(content)) {}

    Data data;
    bool isBraced = false;
};

[[nodiscard]] bool isSpace(char c);
[[nodiscard]] char getEscaped(char c);
[[nodiscard]] std::string getLowerCase(std::string_view text);

}  // namespace ktplace::tcl
