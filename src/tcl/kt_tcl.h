#pragma once

#include "tcl/kt_tclParser.h"
#include "tcl/kt_tclValue.h"

#include <cstddef>
#include <functional>
#include <limits>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ktplace::tcl {

class Interpreter;

using Arguments = std::span<const Value>;
using Command = std::function<Value(Interpreter &, Arguments)>;

[[nodiscard]] std::vector<std::string> getWords(Arguments args);

struct Arity {
    static constexpr std::size_t unlimited = std::numeric_limits<std::size_t>::max();

    std::size_t min = 0;
    std::size_t max = 0;
};

struct CommandSpec {
    std::string name;
    std::string usage;
    std::string summary;
    Arity arity;
};

class Interpreter {
public:
    Interpreter();

    Value eval(std::string_view script);
    Value evalFile(const std::string &path);

    void registerCommand(CommandSpec spec, Command command);
    [[nodiscard]] std::vector<Value> getCommandNames() const;
    [[nodiscard]] std::string getHelpText(const std::string &name = {}) const;

    void setVariable(const std::string &name, Value value);
    void unsetVariable(const std::string &name);
    [[nodiscard]] const Value &getVariable(const std::string &name) const;
    [[nodiscard]] bool hasVariable(const std::string &name) const;

    [[nodiscard]] Value getValue(const Part &part);
    [[nodiscard]] Value getValue(const ParsedWord &word);

private:
    struct CommandEntry {
        CommandSpec spec;
        Command run;
        bool isBuiltin = false;
    };

    Value run(const ParsedScript &script);
    Value run(const ParsedCommand &command);

    std::map<std::string, CommandEntry> commands;
    std::map<std::string, Value> variables;
    int depth = 0;
};

void registerBuiltins(Interpreter &interpreter);

}  // namespace ktplace::tcl
