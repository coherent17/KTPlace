#include "tcl/kt_tclExpr.h"

#include "tcl/kt_tcl.h"
#include "tcl/kt_tclParser.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace::tcl {

namespace {

std::partial_ordering getOrder(const Value &a, const Value &b) {
    if (a.isInt() && b.isInt()) {
        return a.asInt() <=> b.asInt();
    }
    if (a.isNumeric() && b.isNumeric()) {
        return a.asDouble() <=> b.asDouble();
    }
    return a.asString() <=> b.asString();
}

Value getSum(const Value &a, const Value &b) {
    std::int64_t exact = 0;
    return a.isInt() && b.isInt() && !__builtin_add_overflow(a.asInt(), b.asInt(), &exact)
               ? Value::integer(exact)
               : Value::real(a.asDouble() + b.asDouble());
}

Value getDifference(const Value &a, const Value &b) {
    std::int64_t exact = 0;
    return a.isInt() && b.isInt() && !__builtin_sub_overflow(a.asInt(), b.asInt(), &exact)
               ? Value::integer(exact)
               : Value::real(a.asDouble() - b.asDouble());
}

Value getProduct(const Value &a, const Value &b) {
    std::int64_t exact = 0;
    return a.isInt() && b.isInt() && !__builtin_mul_overflow(a.asInt(), b.asInt(), &exact)
               ? Value::integer(exact)
               : Value::real(a.asDouble() * b.asDouble());
}

Value getQuotient(const Value &a, const Value &b) {
    if (b.asDouble() == 0.0) {
        throw Error("expr: divide by zero");
    }
    return Value::real(a.asDouble() / b.asDouble());
}

Value getRemainder(const Value &a, const Value &b) {
    const std::int64_t divisor = b.asInt();
    if (divisor == 0) {
        throw Error("expr: divide by zero");
    }
    if (divisor == -1) {
        return Value::integer(0);
    }
    const std::int64_t rest = a.asInt() % divisor;
    return Value::integer(rest != 0 && (rest < 0) != (divisor < 0) ? rest + divisor : rest);
}

struct Operator {
    std::string_view symbol;
    int precedence;
    Value (*apply)(const Value &, const Value &);
};

constexpr int orPrecedence = 1;
constexpr int andPrecedence = 2;
constexpr std::array operators{
    Operator{"||", orPrecedence,
             [](const Value &a, const Value &b) {
                 return Value::boolean(a.asBool() || b.asBool());
             }},
    Operator{"&&", andPrecedence,
             [](const Value &a, const Value &b) {
                 return Value::boolean(a.asBool() && b.asBool());
             }},
    Operator{"==", 3,
             [](const Value &a, const Value &b) {
                 return Value::boolean(getOrder(a, b) == 0);
             }},
    Operator{"!=", 3,
             [](const Value &a, const Value &b) {
                 return Value::boolean(getOrder(a, b) != 0);
             }},
    Operator{"eq", 3,
             [](const Value &a, const Value &b) {
                 return Value::boolean(a.asString() == b.asString());
             }},
    Operator{"ne", 3,
             [](const Value &a, const Value &b) {
                 return Value::boolean(a.asString() != b.asString());
             }},
    Operator{"<=", 4,
             [](const Value &a, const Value &b) {
                 return Value::boolean(getOrder(a, b) <= 0);
             }},
    Operator{">=", 4,
             [](const Value &a, const Value &b) {
                 return Value::boolean(getOrder(a, b) >= 0);
             }},
    Operator{"<", 4,
             [](const Value &a, const Value &b) {
                 return Value::boolean(getOrder(a, b) < 0);
             }},
    Operator{">", 4,
             [](const Value &a, const Value &b) {
                 return Value::boolean(getOrder(a, b) > 0);
             }},
    Operator{"+", 5, getSum},
    Operator{"-", 5, getDifference},
    Operator{"*", 6, getProduct},
    Operator{"/", 6, getQuotient},
    Operator{"%", 6, getRemainder},
};

using Operands = std::span<const Value>;

struct Function {
    std::string_view name;
    std::size_t minOperands;
    std::size_t maxOperands;
    Value (*apply)(Operands);
};

constexpr std::size_t unlimited = std::numeric_limits<std::size_t>::max();
constexpr std::array functions{
    Function{"abs", 1, 1,
             [](Operands x) {
                 return getOrder(x[0], Value::integer(0)) < 0
                            ? getDifference(Value::integer(0), x[0])
                            : x[0];
             }},
    Function{"int", 1, 1,
             [](Operands x) {
                 return Value::integer(x[0].asInt());
             }},
    Function{"sqrt", 1, 1,
             [](Operands x) {
                 return Value::real(std::sqrt(x[0].asDouble()));
             }},
    Function{"floor", 1, 1,
             [](Operands x) {
                 return Value::real(std::floor(x[0].asDouble()));
             }},
    Function{"ceil", 1, 1,
             [](Operands x) {
                 return Value::real(std::ceil(x[0].asDouble()));
             }},
    Function{"pow", 2, 2,
             [](Operands x) {
                 return Value::real(std::pow(x[0].asDouble(), x[1].asDouble()));
             }},
    Function{"min", 1, unlimited,
             [](Operands x) {
                 return *std::ranges::min_element(x, {}, &Value::asDouble);
             }},
    Function{"max", 1, unlimited,
             [](Operands x) {
                 return *std::ranges::max_element(x, {}, &Value::asDouble);
             }},
};

class ExpressionEvaluator {
public:
    ExpressionEvaluator(Interpreter &owner, std::string_view text)
        : interpreter(owner), input(text) {}

    Value evaluate() {
        Value result = readBinary(orPrecedence);
        if (!input.isAtEnd()) {
            throw Error(std::format("expr: unexpected '{}'", input.getRest()));
        }
        return result;
    }

private:
    void skipSpace() {
        while (isSpace(input.peek())) {
            input.advance();
        }
    }

    bool consume(std::string_view token) {
        skipSpace();
        if (!input.getRest().starts_with(token) ||
            (isNameChar(token.front()) && isNameChar(input.peek(token.size())))) {
            return false;
        }
        input.advance(token.size());
        return true;
    }

    const Operator *consumeOperator(int minPrecedence) {
        const auto found = std::ranges::find_if(operators, [&](const Operator &op) {
            return op.precedence >= minPrecedence && consume(op.symbol);
        });
        return found == operators.end() ? nullptr : &*found;
    }

    Value readBinary(int minPrecedence) {
        Value left = readUnary();
        while (const Operator *op = consumeOperator(minPrecedence)) {
            const bool decided = isLive && ((op->precedence == orPrecedence && left.asBool()) ||
                                            (op->precedence == andPrecedence && !left.asBool()));
            const bool wasLive = std::exchange(isLive, isLive && !decided);
            const Value right = readBinary(op->precedence + 1);
            isLive = wasLive;
            if (decided) {
                left = Value::boolean(op->precedence == orPrecedence);
            } else if (isLive) {
                left = op->apply(left, right);
            }
        }
        return left;
    }

    Value readUnary() {
        if (consume("!")) {
            const Value operand = readUnary();
            return isLive ? Value::boolean(!operand.asBool()) : Value();
        }
        if (consume("-")) {
            const Value operand = readUnary();
            return isLive ? getDifference(Value::integer(0), operand) : Value();
        }
        if (consume("+")) {
            return readUnary();
        }
        return readPrimary();
    }

    Value readPrimary() {
        skipSpace();
        const char c = input.peek();
        if (input.isAtEnd()) {
            throw Error("expr: unexpected end of expression");
        }
        if (consume("(")) {
            Value inner = readBinary(orPrecedence);
            if (!consume(")")) {
                throw Error("expr: missing ')'");
            }
            return inner;
        }
        if (c == '$' || c == '[') {
            const Part part = input.parseSubstitution();
            return isLive ? interpreter.getValue(part) : Value();
        }
        if (c == '"' || c == '{') {
            const ParsedWord word = c == '"' ? input.parseQuoted() : input.parseBraced();
            return isLive ? interpreter.getValue(word).getUnbraced() : Value();
        }
        if (std::isdigit(static_cast<unsigned char>(c)) != 0 || c == '.') {
            return readNumber();
        }
        if (isNameChar(c)) {
            return readName();
        }
        throw Error(std::format("expr: unexpected '{}'", input.getRest()));
    }

    Value readNumber() {
        std::string text;
        while (isNameChar(input.peek()) || input.peek() == '.' ||
               ((input.peek() == '+' || input.peek() == '-') &&
                (text.back() == 'e' || text.back() == 'E'))) {
            text += input.peek();
            input.advance();
        }
        Value number = Value::string(text);
        if (!number.isNumeric()) {
            throw Error(std::format("expr: \"{}\" is not a number", text));
        }
        return number;
    }

    Value readName() {
        std::string name;
        for (; isNameChar(input.peek()); input.advance()) {
            name += input.peek();
        }
        if (consume("(")) {
            return callFunction(name);
        }
        if (name == "true" || name == "false") {
            return Value::boolean(name == "true");
        }
        return isLive ? interpreter.getVariable(name) : Value();
    }

    Value callFunction(const std::string &name) {
        std::vector<Value> operands;
        if (!consume(")")) {
            do {
                operands.push_back(readBinary(orPrecedence));
            } while (consume(","));
            if (!consume(")")) {
                throw Error(std::format("expr: missing ')' after the arguments of {}", name));
            }
        }
        const auto *const found = std::ranges::find(functions, name, &Function::name);
        if (found == functions.end()) {
            throw Error(std::format("expr: unknown function \"{}\"", name));
        }
        if (operands.size() < found->minOperands || operands.size() > found->maxOperands) {
            throw Error(std::format("expr: wrong number of arguments for {}", name));
        }
        return isLive ? found->apply(operands) : Value();
    }

    Interpreter &interpreter;
    Parser input;
    bool isLive = true;
};

}  // namespace

Value evaluateExpression(Interpreter &interpreter, std::string_view text) {
    return ExpressionEvaluator(interpreter, text).evaluate();
}

}  // namespace ktplace::tcl
