#include "gui/kt_layoutCommands.h"

#include "kt_tclCmd.h"

#include "geometry/kt_geometry.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutStyle.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_selectionSet.h"
#include "gui/kt_taskQueue.h"
#include "tcl/kt_tcl.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <future>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

using tcl::Arguments;
using tcl::Arity;
using tcl::Value;
using Body = std::function<Value(LayoutView &, Arguments)>;

struct OpenWindow {
    LayoutView &view;
    TaskQueue &tasks;
    std::thread::id thread = std::this_thread::get_id();
};

std::optional<OpenWindow> window;

Value runInWindow(const Body &body, Arguments args) {
    if (!window) {
        throw std::logic_error("no layout window is open");
    }
    if (std::this_thread::get_id() == window->thread) {
        return body(window->view, args);
    }
    std::packaged_task<Value()> job([&] {
        return body(window->view, args);
    });
    std::future<Value> result = job.get_future();
    window->tasks.post(std::move(job));
    try {
        return result.get();
    } catch (const std::future_error &) {
        throw std::logic_error("the layout window closed");
    }
}

void registerLayoutCommand(tcl::CommandSpec spec, Body body) {
    getTclInterpreter().registerCommand(
        std::move(spec), [body = std::move(body)](tcl::Interpreter &, Arguments args) {
            return runInWindow(body, args);
        });
}

const LayoutFrame &getShownFrame(const LayoutView &view) {
    if (!view.getFrame().isDrawable()) {
        throw std::logic_error("no design is shown; read or open one first");
    }
    return view.getFrame();
}

std::vector<std::uint32_t> matchAll(const std::vector<std::string> &names, Arguments patterns) {
    std::vector<std::string> globs;
    for (const Value &pattern : patterns) {
        globs.push_back(pattern.asString());
    }
    return matchNames(names, globs);
}

Value getCount(std::size_t count) {
    return Value::integer(static_cast<std::int64_t>(count));
}

template <typename Named, std::size_t count>
Named getNamed(const std::array<Named, count> &all, const std::string &key) {
    std::string known;
    for (const Named &each : all) {
        if (getKey(each) == key) {
            return each;
        }
        known += std::format("{}{}", known.empty() ? "" : ", ", getKey(each));
    }
    throw std::logic_error(std::format("unknown name \"{}\"; known names: {}", key, known));
}

void registerCommands() {
    registerLayoutCommand(
        {.name = "layout_select",
         .usage = "layout_select ?-add? pattern ?pattern ...?",
         .summary = "select the cells whose names match; returns how many matched",
         .arity = {.min = 1, .max = Arity::unlimited}},
        [](LayoutView &view, Arguments args) {
            const LayoutFrame &frame = getShownFrame(view);
            const bool add = args.front().asString() == "-add";
            const Arguments patterns = args.subspan(add ? 1 : 0);
            if (patterns.empty()) {
                throw std::logic_error("give at least one pattern");
            }
            std::vector<std::uint32_t> found = matchAll(frame.geometry->name, patterns);
            const Value count = getCount(found.size());
            if (add) {
                view.getSelection().addCells(found);
            } else {
                view.getSelection().selectCells(std::move(found));
            }
            return count;
        });
    registerLayoutCommand({.name = "layout_mark_nets",
                           .usage = "layout_mark_nets pattern ?pattern ...?",
                           .summary = "mark the nets whose names match; returns how many matched",
                           .arity = {.min = 1, .max = Arity::unlimited}},
                          [](LayoutView &view, Arguments args) {
                              const LayoutFrame &frame = getShownFrame(view);
                              view.getSelection().markNets(matchAll(frame.geometry->netName, args));
                              return getCount(view.getSelection().getNets().size());
                          });
    registerLayoutCommand(
        {.name = "layout_connectivity",
         .usage = "layout_connectivity ?on|off?",
         .summary = "show or hide what the selected cells connect to; returns how many nets",
         .arity = {.min = 0, .max = 1}},
        [](LayoutView &view, Arguments args) {
            const LayoutFrame &frame = getShownFrame(view);
            bool &isShown = view.getStyle()[Layer::Connectivity].isShown;
            isShown = args.empty() || args.front().asBool();
            return getCount(
                isShown ? frame.geometry->getNetsOf(view.getSelection().getCells()).size() : 0);
        });
    registerLayoutCommand({.name = "layout_clear",
                           .usage = "layout_clear",
                           .summary = "drop the selected cells and the marked nets",
                           .arity = {}},
                          [](LayoutView &view, Arguments) {
                              view.getSelection().clear();
                              return Value();
                          });
    registerLayoutCommand({.name = "layout_view_all",
                           .usage = "layout_view_all",
                           .summary = "show the whole die",
                           .arity = {}},
                          [](LayoutView &view, Arguments) {
                              view.zoomFit();
                              return Value();
                          });
    registerLayoutCommand({.name = "layout_view_area",
                           .usage = "layout_view_area x1 y1 x2 y2",
                           .summary = "show the area between two corners, in design units",
                           .arity = {.min = 4, .max = 4}},
                          [](LayoutView &view, Arguments args) {
                              BBox area = BBox::getEmpty();
                              area.extend(args[0].asDouble(), args[1].asDouble());
                              area.extend(args[2].asDouble(), args[3].asDouble());
                              view.zoomTo(area);
                              return Value();
                          });
    registerLayoutCommand(
        {.name = "layout_view_selection",
         .usage = "layout_view_selection",
         .summary = "show the selected cells and marked nets; returns 1 if there were any",
         .arity = {}},
        [](LayoutView &view, Arguments) {
            return Value::boolean(view.zoomToSelection());
        });
    registerLayoutCommand(
        {.name = "layout_layer",
         .usage = "layout_layer ?layer? ?on|off?",
         .summary = "list the layers, tell whether one is shown, or show or hide it",
         .arity = {.min = 0, .max = 2}},
        [](LayoutView &view, Arguments args) {
            LayoutStyle &style = view.getStyle();
            if (args.empty()) {
                std::vector<Value> states;
                for (const Layer layer : layers) {
                    states.push_back(Value::string(
                        std::format("{} {}", getKey(layer), style[layer].isShown ? "on" : "off")));
                }
                return Value::list(std::move(states));
            }
            LayerLook &look = style[getNamed(layers, args[0].asString())];
            if (args.size() == 2) {
                look.isShown = args[1].asBool();
            }
            return Value::boolean(look.isShown);
        });
    registerLayoutCommand(
        {.name = "layout_heat_map",
         .usage = "layout_heat_map ?off|cells|pins|routing?",
         .summary = "draw the cell density, pin density or routing demand over the layout",
         .arity = {.min = 0, .max = 1}},
        [](LayoutView &view, Arguments args) {
            Heat &heat = view.getStyle().heat;
            if (!args.empty()) {
                heat = getNamed(heats, args[0].asString());
            }
            return Value::string(std::string(getKey(heat)));
        });
    registerLayoutCommand({.name = "layout_capture",
                           .usage = "layout_capture file.png",
                           .summary = "save the layout view as an image; returns the file",
                           .arity = {.min = 1, .max = 1}},
                          [](LayoutView &view, Arguments args) {
                              const std::string file = args[0].asString();
                              if (!view.saveImage(file)) {
                                  throw std::logic_error(std::format("cannot write \"{}\"", file));
                              }
                              return Value::string(file);
                          });
}

}  // namespace

LayoutCommandBinding::LayoutCommandBinding(LayoutView &view, TaskQueue &tasks) {
    window.emplace(view, tasks);
    registerCommands();
}

LayoutCommandBinding::~LayoutCommandBinding() {
    window.reset();
}

}  // namespace ktplace::gui
