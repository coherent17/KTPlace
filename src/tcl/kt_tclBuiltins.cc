#include "tcl/kt_tcl.h"
#include "tcl/kt_tclExpr.h"
#include "util/kt_glob.h"
#include "util/kt_log.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace ktplace::tcl {

namespace {

constexpr int maxLoopPasses = 1000000;

std::string getJoined(Arguments words) {
    std::string text;
    for (const Value &word : words) {
        text += text.empty() ? "" : " ";
        text += word.asString();
    }
    return text;
}

bool isTrue(Interpreter &interpreter, const Value &condition) {
    return evaluateExpression(interpreter, condition.asString()).asBool();
}

Value getCount(std::size_t count) {
    return Value::integer(static_cast<std::int64_t>(count));
}

Value getPosition(std::size_t at) {
    return at == std::string::npos ? Value::integer(-1) : getCount(at);
}

Value runShellCommand(const std::string &command) {
    FILE *pipe = popen((command + " 2>&1").c_str(), "r");
    if (pipe == nullptr) {
        throw Error(std::format("exec: cannot run \"{}\"", command));
    }
    std::string output;
    std::array<char, 4096> chunk{};
    while (const std::size_t got = std::fread(chunk.data(), 1, chunk.size(), pipe)) {
        output.append(chunk.data(), got);
    }
    const int status = pclose(pipe);
    output.erase(output.find_last_not_of('\n') + 1);
    if (status != 0) {
        throw Error(output.empty() ? std::format("exec: \"{}\" failed", command) : output);
    }
    return Value::string(std::move(output));
}

Value runIf(Interpreter &self, Arguments args) {
    std::size_t next = 0;
    const auto take = [&](std::string_view what) -> const Value & {
        if (next == args.size()) {
            throw Error(std::format("if: missing {}", what));
        }
        return args[next++];
    };
    const auto accept = [&](std::string_view keyword) {
        const bool found = next < args.size() && args[next].asString() == keyword;
        next += found ? 1 : 0;
        return found;
    };
    do {
        const bool chosen = isTrue(self, take("condition"));
        accept("then");
        const Value &body = take("body");
        if (chosen) {
            return self.eval(body.asString());
        }
    } while (accept("elseif"));
    if (accept("else")) {
        return self.eval(take("else body").asString());
    }
    if (next < args.size()) {
        throw Error("if: expected 'elseif' or 'else'");
    }
    return {};
}

Value runWhile(Interpreter &self, Arguments args) {
    for (int pass = 0; pass < maxLoopPasses; ++pass) {
        if (!isTrue(self, args[0])) {
            return {};
        }
        self.eval(args[1].asString());
    }
    throw Error("while: did not terminate");
}

Value runForeach(Interpreter &self, Arguments args) {
    const std::vector<Value> names = args[0].asList();
    const std::vector<Value> items = args[1].asList();
    if (names.empty()) {
        throw Error("foreach: expected a variable name");
    }
    for (std::size_t first = 0; first < items.size(); first += names.size()) {
        for (std::size_t n = 0; n < names.size(); ++n) {
            self.setVariable(names[n].asString(),
                             first + n < items.size() ? items[first + n] : Value());
        }
        self.eval(args[2].asString());
    }
    return {};
}

struct StringOperation {
    std::string_view name;
    std::size_t operands;
    Value (*apply)(const std::string &, const std::string &);
};

constexpr std::array stringOperations{
    StringOperation{"length", 1,
                    [](const std::string &text, const std::string &) {
                        return getCount(text.size());
                    }},
    StringOperation{"tolower", 1,
                    [](const std::string &text, const std::string &) {
                        return Value::string(getLowerCase(text));
                    }},
    StringOperation{"toupper", 1,
                    [](const std::string &text, const std::string &) {
                        std::string upper = text;
                        std::ranges::transform(upper, upper.begin(), [](unsigned char c) {
                            return static_cast<char>(std::toupper(c));
                        });
                        return Value::string(std::move(upper));
                    }},
    StringOperation{"trim", 1,
                    [](const std::string &text, const std::string &) {
                        const std::size_t first = text.find_first_not_of(" \t\r\n");
                        const std::size_t last = text.find_last_not_of(" \t\r\n");
                        return Value::string(
                            first == std::string::npos ? "" : text.substr(first, last - first + 1));
                    }},
    StringOperation{"equal", 2,
                    [](const std::string &a, const std::string &b) {
                        return Value::boolean(a == b);
                    }},
    StringOperation{"match", 2,
                    [](const std::string &pattern, const std::string &text) {
                        return Value::boolean(isGlobMatch(pattern, text));
                    }},
    StringOperation{"first", 2,
                    [](const std::string &needle, const std::string &text) {
                        return getPosition(text.find(needle));
                    }},
    StringOperation{"last", 2,
                    [](const std::string &needle, const std::string &text) {
                        return getPosition(text.rfind(needle));
                    }},
};

Value runString(Interpreter &, Arguments args) {
    const std::string name = args[0].asString();
    const auto *const found = std::ranges::find(stringOperations, name, &StringOperation::name);
    if (found == stringOperations.end()) {
        throw Error(std::format("string: unknown subcommand \"{}\"", name));
    }
    if (args.size() != found->operands + 1) {
        throw Error(std::format("string {}: expected {} argument(s)", name, found->operands));
    }
    return found->apply(args[1].asString(), args.size() > 2 ? args[2].asString() : "");
}

Value runInfo(Interpreter &self, Arguments args) {
    const std::string name = args[0].asString();
    if (name == "exists" && args.size() == 2) {
        return Value::boolean(self.hasVariable(args[1].asString()));
    }
    if (name == "commands" && args.size() == 1) {
        return Value::list(self.getCommandNames());
    }
    throw Error("info: expected \"info exists <var>\" or \"info commands\"");
}

Value changeDirectory(Interpreter &, Arguments args) {
    const char *home = std::getenv("HOME");
    const std::string dir =
        args.empty() ? std::string(home != nullptr ? home : "") : args[0].asString();
    std::error_code failure;
    std::filesystem::current_path(dir, failure);
    if (failure) {
        throw Error(std::format("cd: {}: {}", dir, failure.message()));
    }
    return Value::string(std::filesystem::current_path().string());
}

void registerVariableCommands(Interpreter &interpreter) {
    interpreter.registerCommand({.name = "set",
                                 .usage = "set <var> [value]",
                                 .summary = "read a variable, or set it",
                                 .arity = {.min = 1, .max = 2}},
                                [](Interpreter &self, Arguments args) {
                                    const std::string name = args[0].asString();
                                    if (args.size() == 2) {
                                        self.setVariable(name, args[1]);
                                    }
                                    return self.getVariable(name);
                                });
    interpreter.registerCommand({.name = "unset",
                                 .usage = "unset <var> ...",
                                 .summary = "remove variables",
                                 .arity = {.min = 1, .max = Arity::unlimited}},
                                [](Interpreter &self, Arguments args) {
                                    for (const Value &name : args) {
                                        self.unsetVariable(name.asString());
                                    }
                                    return Value();
                                });
    interpreter.registerCommand({.name = "incr",
                                 .usage = "incr <var> [amount]",
                                 .summary = "add to an integer variable",
                                 .arity = {.min = 1, .max = 2}},
                                [](Interpreter &self, Arguments args) {
                                    const std::string name = args[0].asString();
                                    const std::int64_t step =
                                        args.size() == 2 ? args[1].asInt() : 1;
                                    const std::int64_t current =
                                        self.hasVariable(name) ? self.getVariable(name).asInt() : 0;
                                    self.setVariable(name, Value::integer(current + step));
                                    return self.getVariable(name);
                                });
    interpreter.registerCommand({.name = "expr",
                                 .usage = "expr <expression>",
                                 .summary = "evaluate an arithmetic or logical expression",
                                 .arity = {.min = 1, .max = Arity::unlimited}},
                                [](Interpreter &self, Arguments args) {
                                    return evaluateExpression(self, getJoined(args));
                                });
    interpreter.registerCommand({.name = "info",
                                 .usage = "info exists <var> | info commands",
                                 .summary = "ask about variables and commands",
                                 .arity = {.min = 1, .max = 2}},
                                runInfo);
}

void registerControlCommands(Interpreter &interpreter) {
    interpreter.registerCommand({.name = "if",
                                 .usage = "if <cond> <body> [elseif <cond> <body>] [else <body>]",
                                 .summary = "run a body when a condition holds",
                                 .arity = {.min = 2, .max = Arity::unlimited}},
                                runIf);
    interpreter.registerCommand({.name = "while",
                                 .usage = "while <cond> <body>",
                                 .summary = "repeat a body while a condition holds",
                                 .arity = {.min = 2, .max = 2}},
                                runWhile);
    interpreter.registerCommand({.name = "foreach",
                                 .usage = "foreach <var> <list> <body>",
                                 .summary = "run a body for each list element",
                                 .arity = {.min = 3, .max = 3}},
                                runForeach);
    interpreter.registerCommand({.name = "error",
                                 .usage = "error <message>",
                                 .summary = "raise an error",
                                 .arity = {.min = 1, .max = 1}},
                                [](Interpreter &, Arguments args) -> Value {
                                    throw Error(args[0].asString());
                                });
    interpreter.registerCommand({.name = "source",
                                 .usage = "source <file>",
                                 .summary = "run a Tcl script",
                                 .arity = {.min = 1, .max = 1}},
                                [](Interpreter &self, Arguments args) {
                                    return self.evalFile(args[0].asString());
                                });
}

void registerDataCommands(Interpreter &interpreter) {
    interpreter.registerCommand({.name = "list",
                                 .usage = "list <value> ...",
                                 .summary = "build a list",
                                 .arity = {.min = 0, .max = Arity::unlimited}},
                                [](Interpreter &, Arguments args) {
                                    return Value::list({args.begin(), args.end()});
                                });
    interpreter.registerCommand({.name = "lindex",
                                 .usage = "lindex <list> <index>",
                                 .summary = "one element of a list",
                                 .arity = {.min = 2, .max = 2}},
                                [](Interpreter &, Arguments args) {
                                    const std::vector<Value> items = args[0].asList();
                                    const std::int64_t index = args[1].asInt();
                                    return index >= 0 && std::cmp_less(index, items.size())
                                               ? items[static_cast<std::size_t>(index)]
                                               : Value();
                                });
    interpreter.registerCommand({.name = "llength",
                                 .usage = "llength <list>",
                                 .summary = "the number of elements in a list",
                                 .arity = {.min = 1, .max = 1}},
                                [](Interpreter &, Arguments args) {
                                    return getCount(args[0].asList().size());
                                });
    interpreter.registerCommand({.name = "lappend",
                                 .usage = "lappend <var> <value> ...",
                                 .summary = "append to a list variable",
                                 .arity = {.min = 1, .max = Arity::unlimited}},
                                [](Interpreter &self, Arguments args) {
                                    const std::string name = args[0].asString();
                                    std::vector<Value> items;
                                    if (self.hasVariable(name)) {
                                        items = self.getVariable(name).asList();
                                    }
                                    items.insert(items.end(), args.begin() + 1, args.end());
                                    self.setVariable(name, Value::list(std::move(items)));
                                    return self.getVariable(name);
                                });
    interpreter.registerCommand({.name = "string",
                                 .usage = "string <subcommand> ...",
                                 .summary = "string length, equal, match, toupper, ...",
                                 .arity = {.min = 2, .max = 3}},
                                runString);
}

void registerSystemCommands(Interpreter &interpreter) {
    interpreter.registerCommand(
        {.name = "puts",
         .usage = "puts [stderr] <text>",
         .summary = "print to the log",
         .arity = {.min = 1, .max = 2}},
        [](Interpreter &, Arguments args) {
            const bool isError = args.size() == 2 && args[0].asString() == "stderr";
            ktlog.echo("{}{}", isError ? "stderr: " : "", args.back().asString());
            return Value();
        });
    interpreter.registerCommand({.name = "help",
                                 .usage = "help [command]",
                                 .summary = "list the commands, or show one command's usage",
                                 .arity = {.min = 0, .max = 1}},
                                [](Interpreter &self, Arguments args) {
                                    return Value::string(self.getHelpText(getJoined(args)));
                                });
    interpreter.registerCommand({.name = "exec",
                                 .usage = "exec <command> [arg ...]",
                                 .summary = "run a shell command and return its output",
                                 .arity = {.min = 1, .max = Arity::unlimited}},
                                [](Interpreter &, Arguments args) {
                                    return runShellCommand(getJoined(args));
                                });
    interpreter.registerCommand({.name = "ls",
                                 .usage = "ls [option ...] [path ...]",
                                 .summary = "list files, as the system ls does",
                                 .arity = {.min = 0, .max = Arity::unlimited}},
                                [](Interpreter &, Arguments args) {
                                    return runShellCommand("ls " + getJoined(args));
                                });
    interpreter.registerCommand(
        {.name = "pwd", .usage = "pwd", .summary = "the current directory", .arity = {}},
        [](Interpreter &, Arguments) {
            return Value::string(std::filesystem::current_path().string());
        });
    interpreter.registerCommand({.name = "cd",
                                 .usage = "cd [dir]",
                                 .summary = "change the current directory (default: home)",
                                 .arity = {.min = 0, .max = 1}},
                                changeDirectory);
}

}  // namespace

void registerBuiltins(Interpreter &interpreter) {
    registerVariableCommands(interpreter);
    registerControlCommands(interpreter);
    registerDataCommands(interpreter);
    registerSystemCommands(interpreter);
}

}  // namespace ktplace::tcl
