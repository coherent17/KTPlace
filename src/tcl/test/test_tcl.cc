// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_tcl
#define BOOST_TEST_DYN_LINK

#include "kt_tclCmd.h"

#include "globalPlacer/simpl/simpl_options.h"
#include "tcl/kt_tcl.h"
#include "util/kt_configMgr.h"

#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <random>
#include <string>
#include <string_view>
#include <vector>

using namespace ktplace;
using namespace ktplace::tcl;

namespace ktplace::tcl {
std::ostream &operator<<(std::ostream &out, const Value &value) {
    return out << value.asString();
}
}  // namespace ktplace::tcl

namespace {

class ScriptFile {
public:
    explicit ScriptFile(std::string body) {
        path = std::filesystem::temp_directory_path() /
               ("ktplace_tcl_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)) + ".tcl");
        std::ofstream out(path);
        out << body;
    }

    ~ScriptFile() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }

    ScriptFile(const ScriptFile &) = delete;
    ScriptFile &operator=(const ScriptFile &) = delete;

    [[nodiscard]] std::string getStr() const {
        return path.string();
    }

private:
    std::filesystem::path path;
};

}  // namespace

BOOST_AUTO_TEST_CASE(a_bare_number_word_is_typed_by_its_spelling) {
    Interpreter interp;
    BOOST_TEST(interp.eval("set a 1").isInt());
    BOOST_TEST(interp.eval("set b 1.5").isDouble());
    BOOST_TEST(interp.eval("set c 1e-3").isDouble());
    BOOST_TEST(interp.eval("set d simpl").isList() == false);
    BOOST_TEST(interp.eval("set d simpl").asString() == "simpl");
    BOOST_TEST(interp.eval("set e {2}").asString() == "2");
}

BOOST_AUTO_TEST_CASE(braced_words_are_not_substituted) {
    Interpreter interp;
    (void)interp.eval("set name simpl");
    BOOST_TEST(interp.eval("set a $name").asString() == "simpl");
    BOOST_TEST(interp.eval("set b {$name}").asString() == "$name");
    BOOST_TEST(interp.eval("set c \"$name\"").asString() == "simpl");
}

BOOST_AUTO_TEST_CASE(command_substitution_composes) {
    Interpreter interp;
    const Value out = interp.eval("set total [expr {2 + 3 * 4}]");
    BOOST_TEST(out.asInt() == 14);
    (void)interp.eval("set x [list a b]");
    BOOST_TEST(interp.eval("llength $x").asInt() == 2);
    BOOST_TEST(interp.eval("lindex $x 0").asString() == "a");
    BOOST_TEST(interp.eval("set y [lindex [list a b] 1]").asString() == "b");
}

BOOST_AUTO_TEST_CASE(expr_handles_the_operators_a_config_needs) {
    Interpreter interp;
    BOOST_TEST(interp.eval("expr {3 > 2}").asBool());
    BOOST_TEST(interp.eval("expr {1 && 0}").asBool() == false);
    BOOST_TEST(interp.eval("expr {!(1 == 2)}").asBool());
    BOOST_TEST(interp.eval("expr {7 % 3}").asInt() == 1);
    BOOST_TEST(interp.eval("expr {abs(-2.5)}").asDouble() == 2.5);
    BOOST_TEST(interp.eval("expr {max(1, 9, 4)}").asDouble() == 9);
    BOOST_TEST(interp.eval("expr {1 + 2}").isInt());
    BOOST_TEST(interp.eval("expr {1 / 2}").isDouble());
    BOOST_TEST(interp.eval("expr {1 / 2}").asDouble() == 0.5);
}

BOOST_AUTO_TEST_CASE(if_and_while_run_a_body) {
    Interpreter interp;
    (void)interp.eval("set n 0\nif {$n == 0} { set n 5 } else { set n 9 }");
    BOOST_TEST(interp.getVariable("n").asInt() == 5);
    (void)interp.eval("set i 0\nwhile {$i < 4} { incr i 2 }");
    BOOST_TEST(interp.getVariable("i").asInt() == 4);
}

BOOST_AUTO_TEST_CASE(foreach_walks_a_list) {
    Interpreter interp;
    (void)interp.eval("set total 0\nforeach x {1 2 3 4} { incr total $x }");
    BOOST_TEST(interp.getVariable("total").asInt() == 10);
    (void)interp.eval("set joined {}\nforeach {k v} {a 1 b 2} { lappend joined $k$v }");
    BOOST_TEST(interp.getVariable("joined").asString() == "a1 b2");
}

BOOST_AUTO_TEST_CASE(a_multiline_script_is_separated_by_newlines) {
    Interpreter interp;
    (void)interp.eval("set a 1\nset b 2 ; set c 3\n");
    BOOST_TEST(interp.getVariable("a").asInt() == 1);
    BOOST_TEST(interp.getVariable("c").asInt() == 3);
}

BOOST_AUTO_TEST_CASE(comments_and_continuations_do_not_become_commands) {
    Interpreter interp;
    (void)interp.eval("# leading comment\nset a 1\n# final");
    BOOST_TEST(interp.getVariable("a").asInt() == 1);
    BOOST_CHECK_THROW(interp.eval("set a 1 # trailing"), Error);
    (void)interp.eval("set list {}\nlappend list \\\n    2\n");
    BOOST_TEST(interp.getVariable("list").asList().size() == 1);
}

BOOST_AUTO_TEST_CASE(a_word_is_substituted_once) {
    Interpreter interp;
    (void)interp.eval("set a {$nosuch [nosuch]}; set b $a; set c \"<$a>\"");
    BOOST_TEST(interp.getVariable("b").asString() == "$nosuch [nosuch]");
    BOOST_TEST(interp.getVariable("c").asString() == "<$nosuch [nosuch]>");
    BOOST_TEST(interp.eval(R"(set d "\$5 [string length "a b"]")").asString() == "$5 3");
    BOOST_TEST(interp.eval("set v 1.10; set w \"$v 007\"").asString() == "1.10 007");
    BOOST_TEST(interp.eval("if {1} { set e \"a\\tb\" }").asString() == "a\tb");
}

BOOST_AUTO_TEST_CASE(comments_may_hold_anything) {
    Interpreter interp;
    (void)interp.eval("#no space\n# don't { \" [\nset a 1");
    BOOST_TEST(interp.getVariable("a").asInt() == 1);
}

BOOST_AUTO_TEST_CASE(lists_keep_elements_that_hold_spaces_and_braces) {
    Interpreter interp;
    BOOST_TEST(interp.eval("llength {{a b} {c d}}").asInt() == 2);
    BOOST_TEST(interp.eval("lindex {{a b} {c d}} 1").asString() == "c d");
    BOOST_TEST(interp.eval("list {a b} {} c").asString() == "{a b} {} c");
    for (const std::string odd : {"x{y", "a \\ b", "\"q\" $z", "}"}) {
        const std::string text = Value::list({Value::string(odd), Value::string("z")}).asString();
        const std::vector<Value> back = Value::string(text).asList();
        BOOST_REQUIRE(back.size() == 2U);
        BOOST_TEST(back.front().asString() == odd);
    }
    BOOST_CHECK_THROW((void)interp.eval("llength \"{a\""), Error);
}

BOOST_AUTO_TEST_CASE(expr_compares_strings_and_stops_when_the_answer_is_known) {
    Interpreter interp;
    (void)interp.eval("set name simpl; set n 0");
    BOOST_TEST(interp.eval(R"(expr {$name == "simpl"})").asBool());
    BOOST_TEST(!interp.eval(R"(expr {$name == "abacus"})").asBool());
    BOOST_TEST(interp.eval("expr {$name ne {abacus} && $n eq 0}").asBool());
    BOOST_TEST(!interp.eval("expr {$n != 0 && 1 / $n > 2 && [nosuch]}").asBool());
    BOOST_TEST(interp.eval("expr {1 || $missing}").asBool());
    BOOST_TEST(interp.eval("expr {[llength {a b}] * 2 - -1}").asInt() == 5);
    BOOST_TEST(interp.eval("expr {10 - 3 - 2}").asInt() == 5);
    BOOST_TEST(interp.eval("expr {-7 % 3}").asInt() == 2);
    BOOST_TEST(interp.eval("expr {9223372036854775807 % -1}").asInt() == 0);
    BOOST_TEST(interp.eval("expr {int(7 / 2)}").isInt());
    (void)interp.eval("set flag 0");
    BOOST_TEST(!interp.eval("expr {$flag}").asBool());
}

BOOST_AUTO_TEST_CASE(a_malformed_expression_is_an_error) {
    Interpreter interp;
    for (const std::string text : {"abs()", "min()", "max(1", "pow(2)", "(1", "1 +", "1 2", "1 / 0",
                                   "1 % 0", "nosuch(1)", "1abc", "", "\"a\" + 1"}) {
        BOOST_CHECK_THROW((void)interp.eval("expr {" + text + "}"), Error);
    }
}

BOOST_AUTO_TEST_CASE(string_takes_the_pattern_first_as_tcl_does) {
    Interpreter interp;
    BOOST_TEST(interp.eval("string match ad* adaptec1").asBool());
    BOOST_TEST(!interp.eval("string match adaptec1 ad*").asBool());
    BOOST_TEST(interp.eval("string first b abcb").asInt() == 1);
    BOOST_TEST(interp.eval("string last b abcb").asInt() == 3);
    BOOST_TEST(interp.eval("string first z abc").asInt() == -1);
    BOOST_TEST(interp.eval("string toupper aBc").asString() == "ABC");
    BOOST_TEST(interp.eval("string trim {  a b }").asString() == "a b");
    BOOST_CHECK_THROW((void)interp.eval("string match a"), Error);
}

BOOST_AUTO_TEST_CASE(a_script_that_sources_itself_is_stopped) {
    ScriptFile script("");
    std::ofstream(script.getStr()) << "source " << script.getStr();
    Interpreter interp;
    BOOST_CHECK_THROW((void)interp.evalFile(script.getStr()), Error);
    BOOST_TEST(interp.eval("set a 1").asInt() == 1);
}

BOOST_AUTO_TEST_CASE(an_unfinished_script_is_recognised) {
    for (const std::string text : {"if {1} {", "puts \"a", "set a [list b", "set a \\\n"}) {
        BOOST_TEST(!isCompleteScript(text), text);
    }
    for (const std::string text : {"set a 1", "puts {a \"b}", "# it's {", "set a {b}c"}) {
        BOOST_TEST(isCompleteScript(text), text);
    }
}

BOOST_AUTO_TEST_CASE(a_failure_stops_the_script) {
    Interpreter interp;
    BOOST_CHECK_THROW(interp.eval("set a 1\nnosuchcommand x\nset b 2"), Error);
    BOOST_TEST(interp.hasVariable("a"));
    BOOST_TEST(interp.hasVariable("b") == false);
}

BOOST_AUTO_TEST_CASE(source_runs_another_file) {
    ScriptFile inner("set from_file 7");
    ScriptFile outer("source {" + inner.getStr() + "}");
    Interpreter interp;
    (void)interp.evalFile(outer.getStr());
    BOOST_TEST(interp.getVariable("from_file").asInt() == 7);
}

BOOST_AUTO_TEST_CASE(a_missing_script_is_reported_by_path) {
    Interpreter interp;
    BOOST_CHECK_THROW(interp.evalFile("/nonexistent/ktplace/script.tcl"), Error);
}

namespace {

class OptionsFixture {
public:
    OptionsFixture() {
        ConfigMgr::getInstance().clear();
    }

    ~OptionsFixture() {
        ConfigMgr::getInstance().clear();
    }

    OptionsFixture(const OptionsFixture &) = delete;
    OptionsFixture &operator=(const OptionsFixture &) = delete;
};

}  // namespace

namespace {

[[nodiscard]] ComponentOptions getOptionsOf(Component component) {
    return ConfigMgr::getInstance().getComponentOption(component);
}

template <OptionType T>
[[nodiscard]] T getStored(Component component, std::string_view key) {
    const std::optional<T> value = getOptionsOf(component).get<T>(key);
    BOOST_REQUIRE(value.has_value());
    return *value;
}

[[nodiscard]] std::string getExampleScript(const char *name) {
    return std::string(KTPLACE_SOURCE_ROOT) + "/tcl/test/" + name;
}

}  // namespace

BOOST_AUTO_TEST_CASE(the_basic_example_sets_what_it_says) {
    const OptionsFixture fixture;
    (void)getTclInterpreter().evalFile(getExampleScript("add_option_basic.tcl"));

    BOOST_TEST(getStored<int>(Component::Simpl, "grid") == 64);
    BOOST_TEST(getStored<double>(Component::Simpl, "cg_tol") == 1e-6);
    BOOST_TEST(getStored<int>(Component::Abacus, "max_row_dist") == 3);
    BOOST_TEST(getOptionsOf(Component::FastDp).empty());
}

BOOST_AUTO_TEST_CASE(the_types_example_keeps_each_type) {
    const OptionsFixture fixture;
    (void)getTclInterpreter().evalFile(getExampleScript("add_option_types.tcl"));

    BOOST_TEST(getStored<int>(Component::Simpl, "grid") == 64);
    BOOST_TEST(getStored<double>(Component::Simpl, "alpha_base") == 1.5e-3);
    BOOST_TEST(getOptionsOf(Component::Simpl).get<bool>("fences").value_or(true) == false);
    BOOST_TEST(getStored<std::string>(Component::GlobalPlacer, "algorithm") == "kraftwerk2");
}

BOOST_AUTO_TEST_CASE(the_computed_example_runs_ordinary_tcl) {
    const OptionsFixture fixture;
    (void)getTclInterpreter().evalFile(getExampleScript("computed_options.tcl"));

    BOOST_TEST(getStored<int>(Component::Simpl, "grid") == 64);
    BOOST_TEST(getStored<int>(Component::Abacus, "max_row_dist") == 3);
    BOOST_TEST(getStored<int>(Component::FastDp, "window") == 2);
    BOOST_TEST(getStored<int>(Component::Simpl, "report_every") == 20);
}

BOOST_AUTO_TEST_CASE(a_broken_example_names_the_file_and_the_mistake) {
    const OptionsFixture fixture;
    BOOST_CHECK_THROW((void)getTclInterpreter().evalFile(getExampleScript("invalid_option.tcl")),
                      Error);
    BOOST_TEST(ConfigMgr::getInstance().size() == 0);
}

BOOST_AUTO_TEST_CASE(add_option_records_a_typed_value_per_component) {
    const OptionsFixture fixture;
    (void)getTclInterpreter().eval(
        "add_option simpl grid 64\n"
        "add_option simpl cg_tol 1e-6\n"
        "add_option simpl fences 0\n"
        "add_option abacus max_row_dist 3\n");

    BOOST_TEST(!getOptionsOf(Component::Simpl).contains("iters"));
    BOOST_TEST(getOptionsOf(Component::FastDp).empty());

    BOOST_TEST(getStored<double>(Component::Simpl, "cg_tol") == 1e-6);
    BOOST_TEST(getStored<int>(Component::Simpl, "grid") == 64);

    BOOST_TEST(getStored<int>(Component::Abacus, "max_row_dist") == 3);
    BOOST_TEST(!getOptionsOf(Component::Abacus).contains("grid"));
}

BOOST_AUTO_TEST_CASE(add_option_needs_three_arguments) {
    const OptionsFixture fixture;
    BOOST_CHECK_THROW(getTclInterpreter().eval("add_option simpl grid"), tcl::Error);
    BOOST_CHECK_THROW(getTclInterpreter().eval("add_option simpl grid 1 extra"), tcl::Error);
    BOOST_TEST(ConfigMgr::getInstance().size() == 0);
}

BOOST_AUTO_TEST_CASE(a_misspelled_option_is_an_error_that_lists_the_valid_ones) {
    const OptionsFixture fixture;
    BOOST_CHECK_EXCEPTION((void)getTclInterpreter().eval("add_option simpl gird 64"), tcl::Error,
                          [](const tcl::Error &error) {
                              const std::string_view message = error.what();
                              return message.contains("'gird' is not an option of simpl") &&
                                     message.contains("grid, cg_tol");
                          });
    BOOST_TEST(ConfigMgr::getInstance().size() == 0);
}

BOOST_AUTO_TEST_CASE(every_component_has_options_that_say_what_they_mean) {
    for (const std::string_view name : componentNames) {
        const std::vector<OptionRow> rows = getOptionRowsOf(*getComponentFromName(name));
        BOOST_TEST(!rows.empty(), name);
        for (const OptionRow &row : rows) {
            BOOST_TEST(!row.meaning.empty(), row.name);
            BOOST_TEST((row.choices.empty() ||
                        std::ranges::contains(row.choices, toText(row.defaultValue))),
                       row.name);
        }
    }
}

BOOST_AUTO_TEST_CASE(an_option_value_is_taken_from_a_variable) {
    const OptionsFixture fixture;
    (void)getTclInterpreter().eval("set g 128\nadd_option simpl grid $g\n");
    BOOST_TEST(getStored<int>(Component::Simpl, "grid") == 128);
}

BOOST_AUTO_TEST_CASE(a_braced_value_stays_a_string) {
    const OptionsFixture fixture;
    (void)getTclInterpreter().eval("add_option global_placer algorithm {64}\n");
    BOOST_TEST(getStored<std::string>(Component::GlobalPlacer, "algorithm") == "64");
}

BOOST_AUTO_TEST_CASE(a_component_reads_its_own_options) {
    const OptionsFixture fixture;
    (void)getTclInterpreter().eval("add_option simpl grid 96\nadd_option simpl fences 0\n");

    const ComponentOptions simpl = getOptionsOf(Component::Simpl);
    BOOST_TEST(simpl.get<int>("grid").value_or(-1) == 96);
    BOOST_TEST(simpl.get<bool>("fences").value_or(true) == false);
    BOOST_TEST(!simpl.get<int>("iters").has_value());
}

BOOST_AUTO_TEST_CASE(load_options_keeps_the_component_defaults_for_unset_keys) {
    const OptionsFixture fixture;
    (void)getTclInterpreter().eval("add_option simpl grid 96\nadd_option simpl fences 0\n");

    const auto options = loadOptions<SimplOptions>();
    BOOST_TEST(options.binsPerAxis == 96u);
    BOOST_TEST(options.fences == false);
    BOOST_TEST(options.maxIters == SimplOptions{}.maxIters);
    BOOST_TEST(options.cgTol == SimplOptions{}.cgTol);
}

BOOST_AUTO_TEST_CASE(a_value_of_the_wrong_type_is_refused_not_converted) {
    const OptionsFixture fixture;
    (void)getTclInterpreter().eval("add_option simpl grid sixty-four\n");
    BOOST_TEST(!getOptionsOf(Component::Simpl).get<int>("grid").has_value());
    BOOST_TEST(loadOptions<SimplOptions>().binsPerAxis == SimplOptions{}.binsPerAxis);
}

BOOST_AUTO_TEST_CASE(numbers_convert_to_the_type_asked_for) {
    BOOST_TEST(convertOption<double>(OptionValue{3}).value_or(-1.0) == 3.0);
    BOOST_TEST(convertOption<int>(OptionValue{64.0}).value_or(-1) == 64);
    BOOST_TEST(convertOption<bool>(OptionValue{0}).value_or(true) == false);
    BOOST_TEST(convertOption<bool>(OptionValue{2.5}).value_or(false) == true);
    BOOST_TEST(convertOption<std::size_t>(OptionValue{7}).value_or(0u) == 7u);
    BOOST_TEST(!convertOption<std::size_t>(OptionValue{-1}).has_value());
    BOOST_TEST(!convertOption<int>(OptionValue{true}).has_value());
    BOOST_TEST(!convertOption<int>(OptionValue{std::string("64")}).has_value());
    BOOST_TEST(!convertOption<std::string>(OptionValue{64}).has_value());
}

BOOST_AUTO_TEST_CASE(component_names_round_trip) {
    for (const std::string_view name : componentNames) {
        const std::optional<Component> id = getComponentFromName(name);
        BOOST_REQUIRE(id.has_value());
        BOOST_TEST(toString(*id) == name);
    }
    BOOST_TEST(!getComponentFromName("nonesuch").has_value());
}

BOOST_AUTO_TEST_CASE(help_describes_every_registered_command) {
    Interpreter interpreter;
    interpreter.registerCommand({.name = "greet",
                                 .usage = "greet <who>",
                                 .summary = "say hello",
                                 .arity = {.min = 1, .max = 1}},
                                [](Interpreter &, Arguments args) {
                                    return Value::string("hello " + args[0].asString());
                                });
    const std::string all = interpreter.eval("help").asString();
    BOOST_TEST(all.find("greet <who>") != std::string::npos);
    BOOST_TEST(all.find("foreach <var> <list> <body>") == std::string::npos);
    BOOST_TEST(all.find("Tcl builtins:") != std::string::npos);
    BOOST_TEST(all.find(" foreach ") != std::string::npos);
    BOOST_TEST(interpreter.eval("help greet").asString() == "greet <who>\n  say hello");
    BOOST_TEST(interpreter.eval("greet -h").asString() == "greet <who>\n  say hello");
    BOOST_TEST(interpreter.eval("greet --help").asString() == "greet <who>\n  say hello");
    BOOST_TEST(interpreter.eval("greet -help").asString() == "greet <who>\n  say hello");
    BOOST_TEST(interpreter.eval("greet you").asString() == "hello you");
    BOOST_TEST(interpreter.eval("help foreach").asString().starts_with("foreach <var>"));
    BOOST_TEST(interpreter.eval("set h -h").asString() == "-h");
    BOOST_CHECK_THROW((void)interpreter.eval("help nonesuch"), Error);
    BOOST_CHECK_THROW((void)interpreter.eval("greet"), Error);
    BOOST_TEST(getTclInterpreter()
                   .eval("help add_option")
                   .asString()
                   .find("add_option <component> <key> <value>") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(exec_returns_the_output_and_a_failure_is_an_error) {
    Interpreter interpreter;
    BOOST_TEST(interpreter.eval("exec echo hello world").asString() == "hello world");
    BOOST_TEST(interpreter.eval("set n 3; exec echo $n | sort").asString().starts_with("3"));
    BOOST_CHECK_THROW((void)interpreter.eval("exec false"), Error);
    BOOST_CHECK_THROW((void)interpreter.eval("exec"), Error);
}

BOOST_AUTO_TEST_CASE(cd_pwd_and_ls_walk_the_file_system) {
    const std::filesystem::path start = std::filesystem::current_path();
    const std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                      ("ktplace_tcl_ls_" + std::to_string(std::random_device()()));
    std::filesystem::create_directories(dir / "sub");
    std::ofstream(dir / "placed.pl") << "x\n";
    Interpreter interpreter;
    const std::string entered = interpreter.eval("cd {" + dir.string() + "}").asString();
    BOOST_TEST(std::filesystem::equivalent(entered, dir));
    BOOST_TEST(interpreter.eval("pwd").asString() == std::filesystem::current_path().string());
    BOOST_TEST(interpreter.eval("ls").asString() == "placed.pl\nsub");
    BOOST_TEST(interpreter.eval("ls -d *.pl").asString() == "placed.pl");
    BOOST_CHECK_THROW((void)interpreter.eval("cd no_such_dir"), Error);
    BOOST_CHECK_THROW((void)interpreter.eval("ls no_such_file"), Error);
    std::filesystem::current_path(start);
    std::filesystem::remove_all(dir);
}
