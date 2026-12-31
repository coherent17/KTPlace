#include "datamodel/kt_configMgr.h"

#include "util/kt_log.h"
#include "util/kt_reportTable.h"

#include <algorithm>
#include <format>

namespace ktplace {

namespace {

std::string toText(const OptionValue &value) {
    return std::visit(
        [](const auto &held) -> std::string {
            using Held = std::decay_t<decltype(held)>;
            if constexpr (std::same_as<Held, bool>) {
                return held ? "1" : "0";
            } else {
                return std::format("{}", held);
            }
        },
        value);
}

}  // namespace

std::optional<Component> getComponentFromName(std::string_view name) noexcept {
    const auto found = std::ranges::find(componentNames, name);
    if (found == componentNames.end()) {
        return std::nullopt;
    }
    return static_cast<Component>(std::distance(componentNames.begin(), found));
}

ComponentOptions::ComponentOptions(Component component, OptionMap configured)
    : id(component), values(std::move(configured)) {}

void ComponentOptions::warnWrongType(std::string_view key, const OptionValue &value,
                                     std::string_view expected) const {
    ktlog.warning("option {} {}: expected {}, got '{}'; the default is used", toString(id), key,
                  expected, toText(value));
}

void reportOptionTable(Component component, const std::vector<OptionRow> &rows) {
    if (rows.empty()) {
        return;
    }
    ktReportTable table(std::string(toString(component)) + " options");
    table.setHeaders({"option", "value", "default"});
    for (const OptionRow &row : rows) {
        table.addRow({std::string(row.name), toText(row.value),
                      row.value == row.defaultValue ? "" : toText(row.defaultValue)});
    }
    table.emit();
}

ConfigMgr &ConfigMgr::getInstance() {
    static ConfigMgr db;
    return db;
}

void ConfigMgr::set(Component component, std::string key, OptionValue value) {
    byComponent[std::to_underlying(component)].insert_or_assign(std::move(key), std::move(value));
}

void ConfigMgr::clear() noexcept {
    for (OptionMap &options : byComponent) {
        options.clear();
    }
}

ComponentOptions ConfigMgr::getComponentOption(Component component) const {
    return ComponentOptions(component, byComponent[std::to_underlying(component)]);
}

std::size_t ConfigMgr::size() const noexcept {
    std::size_t total = 0;
    for (const OptionMap &options : byComponent) {
        total += options.size();
    }
    return total;
}

void ConfigMgr::report() const {
    if (size() == 0) {
        return;
    }
    ktReportTable table("Configured options");
    table.setHeaders({"component", "option", "value"});
    for (std::size_t c = 0; c < byComponent.size(); ++c) {
        for (const auto &[key, value] : byComponent[c]) {
            table.addRow({std::string(componentNames[c]), key, toText(value)});
        }
    }
    table.emit();
}

}  // namespace ktplace
