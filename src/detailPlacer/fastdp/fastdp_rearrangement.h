#pragma once

#include "detailPlacer/fastdp/fastdp_placeSearch.h"
#include "detailPlacer/fastdp/fastdp_stripe.h"
#include "geometry/kt_geometry.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ktplace::fastdp {

class CentralBounds {
public:
    explicit CentralBounds(std::vector<float> &bounds);

    void merge(const CentralBounds &other, float shift);
    [[nodiscard]] bool empty() const {
        return count == 0;
    }
    [[nodiscard]] double getMedian() const {
        return Interval(kept[count / 2 - 1], kept[count / 2]).getCenter();
    }

private:
    static constexpr std::size_t capacity = 16;

    void keepCentral(std::span<const float> sorted);

    std::array<float, capacity> kept{};
    std::size_t count = 0;
};

class Rearrangement {
public:
    explicit Rearrangement(Stripe &currentStripe);

    void clear();
    void addWindow(std::uint32_t segment, std::size_t first, std::size_t end);
    void addCell(std::uint32_t cell, double x);
    void addExchange(const Exchange &exchange, bool isShifting);
    [[nodiscard]] bool fits() const;

    [[nodiscard]] double carryOut(bool isShifting);
    void accept();
    void undo();

private:
    struct Window {
        std::uint32_t segment = none;
        std::size_t first = 0;
        std::size_t end = 0;
        Interval space = {};
        std::size_t firstPlanned = 0;
        std::size_t endPlanned = 0;
    };
    struct PlannedCell {
        double x = 0.0;
        double formerX = 0.0;
        std::uint32_t formerSegment = none;
    };
    struct ChangedNet {
        std::uint32_t id = 0;
        bool hasLostEdge = false;
        std::size_t firstInWindow = 0;
        std::size_t lastInWindow = 0;
        Edges unmoved{};
        Edges edges{};
    };
    struct Cluster {
        CentralBounds bounds;
        double width = 0.0;
        double x = 0.0;
        std::size_t first = 0;
        std::size_t end = 0;
    };

    [[nodiscard]] Window getWindow(const Place &place, std::size_t numReplaced,
                                   double growth) const;
    void moveCells();
    [[gnu::flatten]] void addPinsOf(std::size_t index);
    void clusterCells(const Window &window);
    void findNetsIn(const Window &window);
    [[nodiscard]] CentralBounds getBounds(std::size_t index, const Window &window);
    void putAtBestPlace(Cluster &cluster, const Window &window) const;

    Stripe &stripe;
    NetNumbers numberOfNet;
    std::vector<Window> windows;
    std::vector<std::uint32_t> cells;
    std::vector<PlannedCell> planned;
    std::vector<ChangedNet> changedNets;
    std::vector<Cluster> clusters;
    std::vector<float> bounds;
};

}  // namespace ktplace::fastdp
