#include "tcl/kt_tcl.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <fstream>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace ktplace::tcl {

namespace {

constexpr int maxDepth = 200;

class DepthGuard {
public:
    explicit DepthGuard(int &counter) : depth(counter) {
        if (depth >= maxDepth) {
            throw Error("too many nested commands (is a script sourcing itself?)");
        }
        ++depth;
    }
    ~DepthGuard() {
        --depth;
    }
    DepthGuard(const DepthGuard &) = delete;
    DepthGuard &operator=(const DepthGuard &) = delete;

private:
    int &depth;
};

bool isHelpFlag(const std::string &word) {
    return word == "-h" || word == "-help" || word == "--help";
}

}  // namespace

std::vector<std::string> getWords(Arguments args) {
    const auto isSameKind = [](char a, char b) {
        return isSpace(a) == isSpace(b);
    };
    std::vector<std::string> words;
    for (const Value &arg : args) {
        if (arg.isList()) {
            for (const Value &item : arg.asList()) {
                words.push_back(item.asString());
            }
            continue;
        }
        const std::string text = arg.asString();
        for (const auto part : text | std::views::chunk_by(isSameKind)) {
            if (!isSpace(part.front())) {
                words.emplace_back(part.begin(), part.end());
            }
        }
    }
    return words;
}

Interpreter::Interpreter() {
    registerBuiltins(*this);
    for (CommandEntry &entry : commands | std::views::values) {
        entry.isBuiltin = true;
    }
}

void Interpreter::registerCommand(CommandSpec spec, Command command) {
    const std::string name = spec.name;
    commands.insert_or_assign(name, CommandEntry{std::move(spec), std::move(command)});
}

std::vector<Value> Interpreter::getCommandNames() const {
    std::vector<Value> names;
    for (const std::string &name : commands | std::views::keys) {
        names.push_back(Value::string(name));
    }
    return names;
}

std::string Interpreter::getHelpText(const std::string &name) const {
    if (!name.empty()) {
        const auto found = commands.find(name);
        if (found == commands.end()) {
            throw Error(std::format("help: no command \"{}\"; try help", name));
        }
        return std::format("{}\n  {}", found->second.spec.usage, found->second.spec.summary);
    }
    std::size_t width = 0;
    for (const CommandEntry &entry : commands | std::views::values) {
        width = entry.isBuiltin ? width : std::max(width, entry.spec.usage.size());
    }
    std::string text = "Commands:";
    std::string builtins;
    for (const auto &[command, entry] : commands) {
        if (entry.isBuiltin) {
            builtins += builtins.empty() ? command : " " + command;
        } else {
            text += std::format("\n  {:<{}}  {}", entry.spec.usage, width, entry.spec.summary);
        }
    }
    return text +
           std::format("\n<command> -h or help <command> shows one command.\nTcl builtins: {}",
                       builtins);
}

void Interpreter::setVariable(const std::string &name, Value value) {
    variables.insert_or_assign(name, std::move(value).getUnbraced());
}

void Interpreter::unsetVariable(const std::string &name) {
    variables.erase(name);
}

const Value &Interpreter::getVariable(const std::string &name) const {
    const auto found = variables.find(name);
    if (found == variables.end()) {
        throw Error(std::format("can't read \"{}\": no such variable", name));
    }
    return found->second;
}

bool Interpreter::hasVariable(const std::string &name) const {
    return variables.contains(name);
}

Value Interpreter::evalFile(const std::string &path) {
    const std::ifstream in(path);
    if (!in) {
        throw Error(std::format("cannot read script \"{}\"", path));
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return eval(buffer.view());
}

Value Interpreter::eval(std::string_view script) {
    return run(Parser(script).parseScript());
}

Value Interpreter::run(const ParsedScript &script) {
    const DepthGuard guard(depth);
    Value result;
    for (const ParsedCommand &command : script) {
        result = run(command);
    }
    return result;
}

Value Interpreter::run(const ParsedCommand &command) {
    std::vector<Value> words;
    words.reserve(command.size());
    for (const ParsedWord &word : command) {
        words.push_back(getValue(word));
    }
    const std::string name = words.front().asString();
    const Arguments arguments = Arguments(words).subspan(1);
    const auto found = commands.find(name);
    if (found == commands.end()) {
        throw Error(std::format("invalid command name \"{}\"", name));
    }
    const CommandEntry &entry = found->second;
    if (!entry.isBuiltin && arguments.size() == 1 && isHelpFlag(arguments.front().asString())) {
        return Value::string(getHelpText(name));
    }
    if (arguments.size() < entry.spec.arity.min || arguments.size() > entry.spec.arity.max) {
        throw Error(std::format("wrong # args: should be \"{}\"", entry.spec.usage));
    }
    try {
        return entry.run(*this, arguments);
    } catch (const std::logic_error &error) {
        throw Error(std::format("{}: {}", name, error.what()));
    }
}

Value Interpreter::getValue(const Part &part) {
    struct Visitor {
        Interpreter &self;
        Value operator()(const std::string &text) const {
            return Value::string(text);
        }
        Value operator()(const Variable &variable) const {
            return self.getVariable(variable.name);
        }
        Value operator()(const ParsedScript &script) const {
            return self.run(script);
        }
    };
    return std::visit(Visitor{*this}, part);
}

Value Interpreter::getValue(const ParsedWord &word) {
    if (word.isBraced) {
        return Value::braced(std::get<std::string>(word.parts.front()));
    }
    if (word.parts.size() == 1) {
        return getValue(word.parts.front());
    }
    std::string text;
    for (const Part &part : word.parts) {
        text += getValue(part).asString();
    }
    return Value::string(std::move(text));
}

}  // namespace ktplace::tcl
