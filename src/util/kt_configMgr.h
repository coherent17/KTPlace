#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace ktplace {

enum class Component : std::uint8_t {
    Flow,
    Cluster,
    GlobalPlacer,
    Eplace,
    Simpl,
    NtuPlace1,
    Kraftwerk2,
    Legalizer,
    Abacus,
    Tetris,
    RippleLg,
    DetailedPlacer,
    FastDp,
    Abcdplace,
    Visualizer
};

inline constexpr std::array<std::string_view, 15> componentNames{
    "flow",      "cluster",         "global_placer", "eplace",    "simpl",
    "ntuplace1", "kraftwerk2",      "legalizer",     "abacus",    "tetris",
    "ripplelg",  "detailed_placer", "fastdp",        "abcdplace", "visualizer"};

static_assert(componentNames.size() == std::to_underlying(Component::Visualizer) + 1);

[[nodiscard]] constexpr std::string_view toString(Component component) noexcept {
    return componentNames[std::to_underlying(component)];
}

[[nodiscard]] std::optional<Component> getComponentFromName(std::string_view name) noexcept;

using OptionValue = std::variant<int, bool, double, std::string>;
using OptionMap = std::map<std::string, OptionValue, std::less<>>;

[[nodiscard]] std::string toText(const OptionValue &value);

template <typename T>
concept OptionType = std::same_as<T, int> || std::same_as<T, bool> || std::same_as<T, double> ||
                     std::same_as<T, std::size_t> || std::same_as<T, std::string>;

template <OptionType T>
[[nodiscard]] std::optional<T> convertOption(const OptionValue &value) {
    return std::visit(
        [](const auto &held) -> std::optional<T> {
            using Held = std::decay_t<decltype(held)>;
            if constexpr (std::same_as<T, Held>) {
                return held;
            } else if constexpr (std::same_as<T, std::string> || std::same_as<Held, std::string>) {
                return std::nullopt;
            } else if constexpr (std::same_as<T, bool>) {
                return held != Held{};
            } else if constexpr (std::same_as<Held, bool>) {
                return std::nullopt;
            } else if constexpr (std::same_as<T, std::size_t>) {
                return held < 0 ? std::nullopt : std::optional<T>(static_cast<T>(held));
            } else {
                return static_cast<T>(held);
            }
        },
        value);
}

template <OptionType T>
[[nodiscard]] OptionValue toOptionValue(T value) {
    if constexpr (std::same_as<T, std::size_t>) {
        return static_cast<int>(value);
    } else {
        return value;
    }
}

template <OptionType T>
[[nodiscard]] constexpr std::string_view getOptionTypeName() noexcept {
    if constexpr (std::same_as<T, int>) {
        return "int";
    } else if constexpr (std::same_as<T, bool>) {
        return "bool";
    } else if constexpr (std::same_as<T, double>) {
        return "double";
    } else if constexpr (std::same_as<T, std::size_t>) {
        return "non-negative int";
    } else {
        return "string";
    }
}

class ComponentOptions {
public:
    explicit ComponentOptions(Component component, OptionMap configured = {});

    [[nodiscard]] bool empty() const noexcept {
        return values.empty();
    }
    [[nodiscard]] std::size_t size() const noexcept {
        return values.size();
    }
    [[nodiscard]] bool contains(std::string_view key) const {
        return values.contains(key);
    }

    template <OptionType T>
    [[nodiscard]] std::optional<T> get(std::string_view key) const {
        const auto found = values.find(key);
        if (found == values.end()) {
            return std::nullopt;
        }
        std::optional<T> typed = convertOption<T>(found->second);
        if (!typed) {
            warnWrongType(key, found->second, getOptionTypeName<T>());
        }
        return typed;
    }

private:
    void warnWrongType(std::string_view key, const OptionValue &value,
                       std::string_view expected) const;

    Component id;
    OptionMap values;
};

class ConfigMgr {
public:
    static ConfigMgr &getInstance();

    void set(Component component, std::string key, OptionValue value);
    void clear() noexcept;

    [[nodiscard]] ComponentOptions getComponentOption(Component component) const;
    [[nodiscard]] std::size_t size() const noexcept;

    void report() const;

private:
    std::array<OptionMap, componentNames.size()> byComponent;
};

using Choices = std::span<const std::string_view>;

template <typename Options, OptionType T>
struct OptionKey {
    std::string_view name;
    T Options::*member;
    std::string_view meaning;
    Choices choices;
};

template <typename Options, OptionType T>
[[nodiscard]] constexpr OptionKey<Options, T> option(std::string_view name, T Options::*member,
                                                     std::string_view meaning,
                                                     Choices choices = {}) {
    return {name, member, meaning, choices};
}

template <typename T>
concept ComponentOptionSet = requires {
    { T::component } -> std::convertible_to<Component>;
};

template <ComponentOptionSet Options>
[[nodiscard]] Options loadOptions() {
    const ComponentOptions configured =
        ConfigMgr::getInstance().getComponentOption(Options::component);
    Options out;
    std::apply(
        [&](const auto &...key) {
            ((out.*key.member =
                  configured.get<std::remove_cvref_t<decltype(out.*key.member)>>(key.name).value_or(
                      out.*key.member)),
             ...);
        },
        Options::getConfigurableOptions());
    return out;
}

struct OptionRow {
    std::string_view name;
    OptionValue value;
    OptionValue defaultValue;
    std::string_view meaning;
    Choices choices;
};

template <ComponentOptionSet Options>
[[nodiscard]] std::vector<OptionRow> getOptionRows(const Options &options) {
    const Options defaults;
    return std::apply(
        [&](const auto &...key) {
            return std::vector<OptionRow>{{.name = key.name,
                                           .value = toOptionValue(options.*key.member),
                                           .defaultValue = toOptionValue(defaults.*key.member),
                                           .meaning = key.meaning,
                                           .choices = key.choices}...};
        },
        Options::getConfigurableOptions());
}

void reportOptionTable(Component component, const std::vector<OptionRow> &rows);

template <ComponentOptionSet Options>
void reportOptions(const Options &options) {
    reportOptionTable(Options::component, getOptionRows(options));
}

struct FlowOptions {
    static constexpr Component component = Component::Flow;

    std::size_t threads = 0;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("threads", &FlowOptions::threads,
                   "how many threads to use from the next step on, unless -j on the command line "
                   "says it; 0 is all this machine has"),
        };
    }
};

struct GlobalPlacerOptions {
    static constexpr Component component = Component::GlobalPlacer;
    static constexpr std::array<std::string_view, 4> algorithms{"eplace", "simpl", "ntuplace1",
                                                                "kraftwerk2"};

    std::string algorithm = "eplace";
    bool macrosFirst = true;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("algorithm", &GlobalPlacerOptions::algorithm, "the global placer that runs",
                   algorithms),
            option("macros_first", &GlobalPlacerOptions::macrosFirst,
                   "give the movable macros (cells of more than 3 rows) their legal places first "
                   "and then place the other cells again around them"),
        };
    }
};

struct LegalizerOptions {
    static constexpr Component component = Component::Legalizer;
    static constexpr std::array<std::string_view, 3> algorithms{"abacus", "tetris", "ripplelg"};

    std::string algorithm = "abacus";

    static constexpr auto getConfigurableOptions() {
        return std::tuple{option("algorithm", &LegalizerOptions::algorithm,
                                 "the legalizer that runs", algorithms)};
    }
};

struct DetailedPlacerOptions {
    static constexpr Component component = Component::DetailedPlacer;
    static constexpr std::array<std::string_view, 2> algorithms{"fastdp", "abcdplace"};

    std::string algorithm = "fastdp";

    static constexpr auto getConfigurableOptions() {
        return std::tuple{option("algorithm", &DetailedPlacerOptions::algorithm,
                                 "the detailed placer that runs", algorithms)};
    }
};

}  // namespace ktplace
