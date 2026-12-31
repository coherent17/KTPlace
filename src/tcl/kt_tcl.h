#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ktplace::tcl {

class Value {
public:
    enum class Kind { Int, Double, Bool, List, String };

    Value() = default;

    [[nodiscard]] static Value integer(std::int64_t value);
    [[nodiscard]] static Value real(double value);
    [[nodiscard]] static Value boolean(bool value);
    [[nodiscard]] static Value list(std::vector<Value> items);
    [[nodiscard]] static Value string(std::string text);

    [[nodiscard]] Kind getKind() const noexcept {
        return kindOf;
    }
    [[nodiscard]] bool isInt() const noexcept {
        return kindOf == Kind::Int;
    }
    [[nodiscard]] bool isDouble() const noexcept {
        return kindOf == Kind::Double;
    }
    [[nodiscard]] bool isList() const noexcept {
        return kindOf == Kind::List;
    }

    [[nodiscard]] std::int64_t asInt() const noexcept;
    [[nodiscard]] double asDouble() const noexcept;
    [[nodiscard]] bool asBool() const noexcept;
    [[nodiscard]] const std::vector<Value> &asList() const noexcept;
    [[nodiscard]] std::string asString() const;

private:
    Kind kindOf = Kind::String;
    std::int64_t intValue = 0;
    double doubleValue = 0.0;
    bool boolValue = false;
    std::vector<Value> listValue;
    std::string stringValue;
};

class Error {
public:
    explicit Error(std::string text) : message(std::move(text)) {}

    [[nodiscard]] const std::string &what() const noexcept {
        return message;
    }

private:
    std::string message;
};

struct Word {
    std::string text;
    bool literal = false;
};

using Arguments = std::vector<Word>;

class Interpreter;

using Command = std::function<int(Interpreter &, const Arguments &, Value &)>;

struct CommandHelp {
    std::string name;
    std::string usage;
    std::string summary;
};

class Interpreter {
public:
    Interpreter();

    [[nodiscard]] Value eval(const std::string &script, int depth = 0);
    [[nodiscard]] Value evalFile(const std::string &path);

    void registerCommand(CommandHelp help, Command command);
    [[nodiscard]] std::string getHelpText(const std::string &name = {}) const;
    [[nodiscard]] const std::map<std::string, Command> &getCommands() const noexcept;

    void setVariable(const std::string &name, Value value);
    void unsetVariable(const std::string &name);
    [[nodiscard]] Value getVariable(const std::string &name) const;
    [[nodiscard]] bool hasVariable(const std::string &name) const noexcept;

    [[nodiscard]] std::string substitute(const std::string &text, int depth = 0);

    [[nodiscard]] std::vector<Value> splitList(const std::string &text) const;

private:
    void installBuiltins();
    [[nodiscard]] Value run(const Arguments &args, int depth);
    [[nodiscard]] std::size_t matchBracket(const std::string &script, std::size_t open) const;
    [[nodiscard]] std::vector<std::string> parseListNames(const std::string &text) const;

    std::map<std::string, Command> commandTable;
    std::map<std::string, CommandHelp> helpTable;
    std::set<std::string> builtinNames;
    std::map<std::string, Value> variableTable;
    std::string currentCommand;
};

[[nodiscard]] bool isGlobMatch(const std::string &pattern, const std::string &text);

[[nodiscard]] bool isIntegerLiteral(const std::string &text);
[[nodiscard]] bool isDoubleLiteral(const std::string &text);

[[nodiscard]] Value parseLiteral(const std::string &text);

}  // namespace ktplace::tcl
