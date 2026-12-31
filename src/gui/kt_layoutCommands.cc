#include "gui/kt_layoutCommands.h"

#include "gui/kt_displayStyle.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_selectionSet.h"
#include "tcl/kt_tcl.h"
#include "tcl/kt_tclMgr.h"

#include <QImage>
#include <QMetaObject>
#include <QString>
#include <QThread>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

using tcl::Arguments;
using tcl::Arity;
using tcl::Value;
using Body = std::function<Value(LayoutView &, Arguments)>;

constexpr auto answerPoll = std::chrono::milliseconds(50);

std::atomic<LayoutView *> bound{nullptr};

Value onViewThread(const Body &body, Arguments args) {
    LayoutView *view = bound.load();
    if (view == nullptr) {
        throw std::logic_error("no layout window is open");
    }
    if (QThread::currentThread() == view->thread()) {
        return body(*view, args);
    }
    auto answer = std::make_shared<std::promise<Value>>();
    std::future<Value> result = answer->get_future();
    QMetaObject::invokeMethod(
        view,
        [answer, body, words = std::vector<Value>(args.begin(), args.end())] {
            try {
                LayoutView *live = bound.load();
                if (live == nullptr) {
                    throw std::logic_error("the layout window closed");
                }
                answer->set_value(body(*live, words));
            } catch (...) {
                answer->set_exception(std::current_exception());
            }
        },
        Qt::QueuedConnection);
    while (result.wait_for(answerPoll) != std::future_status::ready) {
        if (bound.load() == nullptr) {
            throw std::logic_error("the layout window closed");
        }
    }
    return result.get();
}

void registerLayoutCommand(tcl::CommandSpec spec, Body body) {
    tcl::TclMgr::getInstance().interpreter.registerCommand(
        std::move(spec), [body = std::move(body)](tcl::Interpreter &, Arguments args) {
            return onViewThread(body, args);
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

DisplayLayer getLayerNamed(const std::string &word) {
    if (const std::optional<DisplayLayer> layer = DisplayStyle::fromKey(word)) {
        return *layer;
    }
    std::string known;
    for (const DisplayLayer layer : displayLayers) {
        known += std::format("{}{}", known.empty() ? "" : ", ", DisplayStyle::getKey(layer));
    }
    throw std::logic_error(std::format("unknown layer \"{}\"; known layers: {}", word, known));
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
         .summary = "show or hide the nets of the selected cells; returns how many are shown",
         .arity = {.min = 0, .max = 1}},
        [](LayoutView &view, Arguments args) {
            getShownFrame(view);
            if (args.empty() || args.front().asBool()) {
                view.showConnectivity();
            } else {
                view.hideConnectivity();
            }
            return getCount(view.getSelection().getNets().size());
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
            if (args.empty()) {
                std::vector<Value> layers;
                for (const DisplayLayer layer : displayLayers) {
                    layers.push_back(
                        Value::string(std::format("{} {}", DisplayStyle::getKey(layer),
                                                  view.getStyle().isShown(layer) ? "on" : "off")));
                }
                return Value::list(std::move(layers));
            }
            const DisplayLayer layer = getLayerNamed(args[0].asString());
            if (args.size() == 2) {
                DisplayStyle next = view.getStyle();
                next[layer].visible = args[1].asBool();
                view.setStyle(next);
            }
            return Value::boolean(view.getStyle().isShown(layer));
        });
    registerLayoutCommand({.name = "layout_capture",
                           .usage = "layout_capture file.png",
                           .summary = "save the layout view as an image; returns the file",
                           .arity = {.min = 1, .max = 1}},
                          [](LayoutView &view, Arguments args) {
                              const std::string file = args[0].asString();
                              if (!view.capture().save(QString::fromStdString(file))) {
                                  throw std::logic_error(std::format("cannot write \"{}\"", file));
                              }
                              return Value::string(file);
                          });
}

}  // namespace

LayoutCommandBinding::LayoutCommandBinding(LayoutView &target) : view(target) {
    static const bool registered = (registerCommands(), true);
    (void)registered;
    bound.store(&view);
}

LayoutCommandBinding::~LayoutCommandBinding() {
    LayoutView *expected = &view;
    bound.compare_exchange_strong(expected, nullptr);
}

}  // namespace ktplace::gui
