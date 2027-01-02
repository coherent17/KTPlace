#include "detailPlacer/fastdp/fastdp_rearrangement.h"

#include "datamodel/kt_rows.h"

#include <algorithm>
#include <ranges>

namespace ktplace::fastdp {

CentralBounds::CentralBounds(std::vector<float> &bounds) {
    std::ranges::sort(bounds);
    keepCentral(bounds);
}

void CentralBounds::merge(const CentralBounds &other, float shift) {
    const auto getShifted = [shift](float bound) {
        return bound - shift;
    };
    std::array<float, 2 * capacity> merged;
    std::ranges::merge(std::span(kept).first(count),
                       std::span(other.kept).first(other.count) | std::views::transform(getShifted),
                       merged.begin());
    keepCentral(std::span(merged).first(count + other.count));
}

void CentralBounds::keepCentral(std::span<const float> sorted) {
    count = std::min(sorted.size(), capacity);
    std::ranges::copy(sorted.subspan((sorted.size() - count) / 2, count), kept.begin());
}

Rearrangement::Rearrangement(Stripe &currentStripe)
    : stripe(currentStripe), numberOfNet(currentStripe.getNumNets()) {}

void Rearrangement::clear() {
    windows.clear();
    cells.clear();
    planned.clear();
}

void Rearrangement::addWindow(std::uint32_t segment, std::size_t first, std::size_t end) {
    windows.push_back({.segment = segment,
                       .first = first,
                       .end = end,
                       .space = stripe.getSpace(stripe.getSegment(segment), first, end),
                       .firstPlanned = cells.size(),
                       .endPlanned = cells.size()});
}

void Rearrangement::addCell(std::uint32_t cell, double x) {
    cells.push_back(cell);
    planned.push_back(
        {.x = x, .formerX = stripe.getCell(cell).x, .formerSegment = stripe.getCell(cell).segment});
    windows.back().endPlanned = cells.size();
}

Rearrangement::Window Rearrangement::getWindow(const Place &place, std::size_t numReplaced,
                                               double growth) const {
    constexpr std::size_t mostCellsShifted = 32;
    const RowSegment &row = stripe.getSegment(place.segment);
    std::size_t first = place.index;
    std::size_t end = place.index + numReplaced;
    double space = 0.0;
    for (std::size_t gap = first; gap <= end; ++gap) {
        space += stripe.getGap(row, gap).getLength();
    }
    while (space < growth - eps && end - first < mostCellsShifted &&
           (first > 0 || end < row.cells.size())) {
        if (first > 0) {
            space += stripe.getGap(row, --first).getLength();
        }
        if (end < row.cells.size()) {
            space += stripe.getGap(row, ++end).getLength();
        }
    }
    return {.segment = place.segment, .first = first, .end = end};
}

void Rearrangement::addExchange(const Exchange &exchange, bool isShifting) {
    const auto &[cell, partner, from, to, x, partnerX] = exchange;
    const double growth = isShifting ? stripe.getWidth(cell) - stripe.getWidth(partner) : 0.0;
    std::array places{getWindow(to, partner == none ? 0 : 1, growth), getWindow(from, 1, -growth)};
    std::ranges::stable_sort(places, std::ranges::greater{}, &Window::first);
    std::size_t numWindows = 2;
    if (to.segment == from.segment && places[0].first <= places[1].end) {
        places[0].first = places[1].first;
        places[0].end = std::max(places[0].end, places[1].end);
        numWindows = 1;
    }
    for (const Window &window : std::span(places).first(numWindows)) {
        addWindow(window.segment, window.first, window.end);
        const std::vector<std::uint32_t> &row = stripe.getSegment(window.segment).cells;
        for (std::size_t k = window.first; k <= window.end; ++k) {
            if (window.segment == to.segment && k == to.index) {
                addCell(cell, x);
            }
            const std::uint32_t next = k < window.end ? row[k] : none;
            if (next == cell && partner != none) {
                addCell(partner, partnerX);
            } else if (next != cell && next != partner && next != none) {
                addCell(next, stripe.getCell(next).x);
            }
        }
    }
}

bool Rearrangement::fits() const {
    return std::ranges::all_of(windows, [this](const Window &window) {
        double room = stripe.getSegment(window.segment).sites.getRoom(window.space);
        for (std::size_t k = window.firstPlanned; k < window.endPlanned; ++k) {
            room -= stripe.getWidth(cells[k]);
        }
        return room >= -eps;
    });
}

double Rearrangement::carryOut(bool isShifting) {
    moveCells();
    if (isShifting) {
        for (const Window &window : windows) {
            clusterCells(window);
        }
    }
    for (ChangedNet &net : changedNets) {
        net.edges = net.unmoved;
    }
    for (std::size_t k = 0; k < cells.size(); ++k) {
        addPinsOf(k);
    }
    double gain = 0.0;
    for (const ChangedNet &net : changedNets) {
        gain += getHalfPerimeter(stripe.getEdgesOfNet(net.id) - net.edges);
    }
    return gain;
}

void Rearrangement::moveCells() {
    numberOfNet.clear();
    changedNets.clear();
    for (const std::uint32_t cell : cells) {
        const Edges position = stripe.getEdgesOfCell(cell);
        stripe.lift(cell);
        for (const auto &[offsets, id] : stripe.getPins(cell)) {
            if (!numberOfNet.contains(id)) {
                numberOfNet.set(id, changedNets.size());
                changedNets.emplace_back().id = id;
            }
            if (any_of(position + offsets == stripe.getEdgesOfNet(id))) {
                changedNets[numberOfNet[id]].hasLostEdge = true;
            }
        }
    }
    for (ChangedNet &net : changedNets) {
        net.unmoved =
            net.hasLostEdge ? stripe.getEdgesOfPlacedCells(net.id) : stripe.getEdgesOfNet(net.id);
    }
    for (const Window &window : windows) {
        for (std::size_t k = window.firstPlanned; k < window.endPlanned; ++k) {
            stripe.move(cells[k], window.segment, planned[k].x);
        }
    }
}

void Rearrangement::addPinsOf(std::size_t index) {
    const Edges &position = stripe.getEdgesOfCell(cells[index]);
    for (const auto &[offsets, id] : stripe.getPins(cells[index])) {
        Edges &edges = changedNets[numberOfNet[id]].edges;
        edges = min(edges, position + offsets);
    }
}

void Rearrangement::clusterCells(const Window &window) {
    const auto isTooClose = [this] {
        const std::size_t last = clusters.size() - 1;
        return last > 0 && clusters[last - 1].x + clusters[last - 1].width > clusters[last].x + eps;
    };
    findNetsIn(window);
    clusters.clear();
    for (std::size_t k = window.firstPlanned; k < window.endPlanned; ++k) {
        clusters.push_back({.bounds = getBounds(k, window),
                            .width = stripe.getWidth(cells[k]),
                            .first = k,
                            .end = k + 1});
        putAtBestPlace(clusters.back(), window);
        while (isTooClose()) {
            const Cluster &last = clusters.back();
            Cluster &merged = clusters[clusters.size() - 2];
            merged.bounds.merge(last.bounds, static_cast<float>(merged.width));
            merged.width += last.width;
            merged.end = last.end;
            clusters.pop_back();
            putAtBestPlace(merged, window);
        }
    }
    for (const Cluster &cluster : clusters) {
        double x = cluster.x;
        for (std::size_t k = cluster.first; k < cluster.end; ++k) {
            stripe.move(cells[k], window.segment, x);
            x += stripe.getWidth(cells[k]);
        }
    }
}

void Rearrangement::findNetsIn(const Window &window) {
    for (ChangedNet &net : changedNets) {
        net.edges = net.unmoved;
        net.firstInWindow = window.endPlanned;
        net.lastInWindow = window.firstPlanned;
    }
    for (std::size_t k = 0; k < cells.size(); ++k) {
        if (k < window.firstPlanned || k >= window.endPlanned) {
            addPinsOf(k);
            continue;
        }
        for (const Stripe::PinOfCell &pin : stripe.getPins(cells[k])) {
            ChangedNet &net = changedNets[numberOfNet[pin.net]];
            net.firstInWindow = std::min(net.firstInWindow, k);
            net.lastInWindow = k;
        }
    }
}

CentralBounds Rearrangement::getBounds(std::size_t index, const Window &window) {
    const double y = stripe.getSegment(window.segment).y;
    const Edges beforeWindow = stripe.getEdges(window.space.start - stripe.getWidestCell(), y);
    const Edges afterWindow = stripe.getEdges(window.space.end + stripe.getWidestCell(), y);
    bounds.clear();
    for (const auto &[offsets, id] : stripe.getPins(cells[index])) {
        const ChangedNet &net = changedNets[numberOfNet[id]];
        Edges others = net.edges;
        if (net.firstInWindow < index) {
            others = min(others, beforeWindow);
        }
        if (net.lastInWindow > index) {
            others = min(others, afterWindow);
        }
        if (others[0] != unreached) {
            bounds.push_back(others[0] - offsets[0]);
            bounds.push_back(offsets[1] - others[1]);
        }
    }
    return CentralBounds(bounds);
}

void Rearrangement::putAtBestPlace(Cluster &cluster, const Window &window) const {
    const double wanted = cluster.bounds.empty()
                              ? planned[cluster.first].x
                              : stripe.getOrigin().x + cluster.bounds.getMedian();
    cluster.x =
        stripe.getSegment(window.segment).sites.getClampedSite(wanted, cluster.width, window.space);
}

void Rearrangement::accept() {
    for (const ChangedNet &net : changedNets) {
        stripe.setEdgesOfNet(net.id, net.edges);
    }
    for (const Window &window : windows) {
        stripe.replaceCells(
            window.segment, window.first, window.end,
            std::span(cells).subspan(window.firstPlanned, window.endPlanned - window.firstPlanned));
    }
}

void Rearrangement::undo() {
    for (std::size_t k = 0; k < cells.size(); ++k) {
        stripe.move(cells[k], planned[k].formerSegment, planned[k].formerX);
    }
}

}  // namespace ktplace::fastdp
