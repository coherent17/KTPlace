#include "detailPlacer/fastdp/fastdp.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "detailPlacer/fastdp/fastdp_options.h"
#include "detailPlacer/fastdp/fastdp_placeSearch.h"
#include "detailPlacer/fastdp/fastdp_rearrangement.h"
#include "detailPlacer/fastdp/fastdp_stripe.h"
#include "geometry/kt_geometry.h"
#include "util/kt_parallel.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <oneapi/tbb/enumerable_thread_specific.h>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace::fastdp {

namespace {

constexpr double anyGain = -std::numeric_limits<double>::infinity();

enum class Technique : std::uint8_t { GlobalSwap, VerticalSwap, Reordering, Clustering };
constexpr std::array<std::string_view, 4> techniqueNames{"global swap", "vertical swap",
                                                         "local reordering", "clustering"};

struct Progress {
    std::size_t numChanges = 0;
    double gain = 0.0;
};
using ProgressOfTechniques = std::array<Progress, techniqueNames.size()>;

class StripeImprover {
public:
    StripeImprover(Stripe &currentStripe, const FastdpOptions &options)
        : stripe(currentStripe),
          opts(options),
          search(currentStripe, options),
          rearrangement(currentStripe) {}

    void swapCells(double allowedLoss);
    void swapVertically();
    void reorderCells();
    void clusterCells(double leastGain);

    [[nodiscard]] const ProgressOfTechniques &getProgress() const {
        return progress;
    }

private:
    void tryExchange(const Exchange &exchange, Technique technique, double leastGain);
    void tryEveryOrder(std::uint32_t segment, std::size_t first, std::size_t numCells);
    void planOrder(std::uint32_t segment, std::size_t first, std::span<const std::uint32_t> order);
    void accept(Technique technique, double gain);
    void legalize();

    Stripe &stripe;
    const FastdpOptions &opts;
    PlaceSearch search;
    Rearrangement rearrangement;
    ProgressOfTechniques progress{};
};

void StripeImprover::swapCells(double allowedLoss) {
    const double leastGain = allowedLoss > 0.0 ? -allowedLoss : eps;
    for (std::uint32_t cell = 0; cell < stripe.getNumCells(); ++cell) {
        if (const std::optional<Exchange> exchange = search.getBestInStripe(cell, leastGain)) {
            tryExchange(*exchange, Technique::GlobalSwap, leastGain);
        }
    }
    legalize();
}

void StripeImprover::swapVertically() {
    for (std::uint32_t cell = 0; cell < stripe.getNumCells(); ++cell) {
        if (const std::optional<Exchange> exchange = search.getBestInNextRow(cell, eps)) {
            tryExchange(*exchange, Technique::VerticalSwap, eps);
        }
    }
    legalize();
}

void StripeImprover::tryExchange(const Exchange &exchange, Technique technique, double leastGain) {
    rearrangement.clear();
    rearrangement.addExchange(exchange, opts.exactGain);
    if (opts.exactGain && !rearrangement.fits()) {
        return;
    }
    const double gain = rearrangement.carryOut(opts.exactGain);
    if (gain > leastGain || !opts.exactGain) {
        accept(technique, gain);
    } else {
        rearrangement.undo();
    }
}

void StripeImprover::reorderCells() {
    constexpr std::size_t mostCells = 5;
    const std::size_t numCells = std::clamp<std::size_t>(opts.reorderWindow, 2, mostCells);
    for (std::uint32_t s = 0; s < stripe.getNumSegments(); ++s) {
        const std::size_t cellsInSegment = stripe.getSegment(s).cells.size();
        for (std::size_t first = 0; first + numCells <= cellsInSegment; ++first) {
            tryEveryOrder(s, first, numCells);
        }
    }
    legalize();
}

void StripeImprover::tryEveryOrder(std::uint32_t segment, std::size_t first, std::size_t numCells) {
    const std::span group = std::span(stripe.getSegment(segment).cells).subspan(first, numCells);
    std::vector<std::uint32_t> order(group.begin(), group.end());
    std::vector<std::uint32_t> bestOrder;
    double bestGain = eps;
    std::ranges::sort(order);
    do {
        planOrder(segment, first, order);
        if (const double gain = rearrangement.carryOut(opts.exactGain); gain > bestGain) {
            bestGain = gain;
            bestOrder = order;
        }
        rearrangement.undo();
    } while (std::ranges::next_permutation(order).found);
    if (!bestOrder.empty()) {
        planOrder(segment, first, bestOrder);
        accept(Technique::Reordering, rearrangement.carryOut(opts.exactGain));
    }
}

void StripeImprover::planOrder(std::uint32_t segment, std::size_t first,
                               std::span<const std::uint32_t> order) {
    const std::span group =
        std::span(stripe.getSegment(segment).cells).subspan(first, order.size());
    double x = stripe.getCell(group.front()).x;
    double space = stripe.getCell(group.back()).getRight() - x;
    for (const std::uint32_t cell : group) {
        space -= stripe.getWidth(cell);
    }
    rearrangement.clear();
    rearrangement.addWindow(segment, first, first + order.size());
    for (const std::uint32_t cell : order) {
        rearrangement.addCell(cell, x);
        x += stripe.getWidth(cell) + space / static_cast<double>(order.size() - 1);
    }
}

void StripeImprover::legalize() {
    if (!opts.exactGain) {
        clusterCells(anyGain);
    }
}

void StripeImprover::clusterCells(double leastGain) {
    for (std::uint32_t s = 0; s < stripe.getNumSegments(); ++s) {
        const std::vector<std::uint32_t> &row = stripe.getSegment(s).cells;
        rearrangement.clear();
        rearrangement.addWindow(s, 0, row.size());
        for (const std::uint32_t cell : row) {
            rearrangement.addCell(cell, stripe.getCell(cell).x);
        }
        if (row.empty() || !rearrangement.fits()) {
            continue;
        }
        if (const double gain = rearrangement.carryOut(true); gain > leastGain) {
            accept(Technique::Clustering, gain);
        } else {
            rearrangement.undo();
        }
    }
}

void StripeImprover::accept(Technique technique, double gain) {
    rearrangement.accept();
    Progress &made = progress[static_cast<std::size_t>(technique)];
    ++made.numChanges;
    made.gain += gain;
}

struct Clip {
    std::size_t segment = 0;
    std::size_t first = 0;
    std::size_t end = 0;
    std::vector<std::uint32_t> cells = {};
};

struct ImprovedStripe {
    std::vector<Clip> clips;
    ProgressOfTechniques progress{};
};

std::vector<BBox> getStripes(const BBox &area, double thickness, std::size_t pass) {
    constexpr double goldenRatio = 0.618034;
    const double turns = goldenRatio * static_cast<double>(pass);
    const double shift = thickness * (turns - std::floor(turns));
    const bool isAlongRows = pass % 2 == 0;
    const Interval across = isAlongRows ? area.getY() : area.getX();
    std::vector<BBox> stripes;
    for (double start = across.start - shift; start < across.end; start += thickness) {
        const double end = start + thickness;
        stripes.push_back(
            isAlongRows ? BBox(Point(area.lowerLeft.x, start), Point(area.upperRight.x, end))
                        : BBox(Point(start, area.lowerLeft.y), Point(end, area.upperRight.y)));
    }
    return stripes;
}

}  // namespace

class FastDetailedPlacer {
public:
    FastDetailedPlacer(const ktDM &database, const FastdpOptions &options,
                       const ProgressHooks &callbacks);

    [[nodiscard]] Solution place();

private:
    enum class Pass : std::uint8_t { Legalization, AllTechniques, Clustering };

    [[nodiscard]] double getRight(std::uint32_t cell) const {
        return solution.x[cell] + graph.getCell(cell).width;
    }
    [[nodiscard]] RowSegment getClipped(const RowSegment &segment, const Interval &x,
                                        Clip &clip) const;
    [[nodiscard]] std::vector<RowSegment> getSegmentsIn(const BBox &box,
                                                        std::vector<Clip> &clips) const;
    void run(Pass pass, double allowedLoss = 0.0);
    void improve(StripeImprover &improver, Pass pass, double allowedLoss) const;
    void store(const ImprovedStripe &stripe);
    void runUntilLittleGain(Pass pass);
    void report() const;

    const ktDM &db;
    const FastdpOptions &opts;
    const ProgressHooks &hooks;
    const Graph &graph = db.getGraph();
    const NetsByCell netsByCell{graph};
    std::vector<RowSegment> segments = db.getRowSegments();
    BBox area = BBox::getEmpty();
    Solution solution = db.getSolution();
    double hpwl = db.getHpwl();
    Solution best;
    double bestHpwl = std::numeric_limits<double>::infinity();
    std::size_t numPasses = 0;
    ProgressOfTechniques progress{};
    tbb::enumerable_thread_specific<LocalIds> localIds{graph.getNumCells(), graph.getNumNets()};
};

FastDetailedPlacer::FastDetailedPlacer(const ktDM &database, const FastdpOptions &options,
                                       const ProgressHooks &callbacks)
    : db(database), opts(options), hooks(callbacks) {
    for (const RowSegment &segment : segments) {
        area.extend(BBox::of(segment.x.start, segment.y, segment.x.getLength(), db.getRowHeight()));
    }
}

RowSegment FastDetailedPlacer::getClipped(const RowSegment &segment, const Interval &x,
                                          Clip &clip) const {
    const auto getX = [this](std::uint32_t cell) {
        return solution.x[cell];
    };
    const auto begin = segment.cells.begin();
    const auto first = std::ranges::lower_bound(segment.cells, x.start - eps, {}, getX);
    auto end = std::ranges::lower_bound(first, segment.cells.end(), x.end, {}, getX);
    if (end != first && getRight(*std::prev(end)) > x.end + eps) {
        --end;
    }
    const double left = first == begin ? segment.x.start : getRight(*std::prev(first));
    const double right = end == segment.cells.end() ? segment.x.end : solution.x[*end];
    clip.first = static_cast<std::size_t>(first - begin);
    clip.end = static_cast<std::size_t>(end - begin);
    return {.x = Interval(segment.sites.getSiteAtOrAfter(std::max(left, x.start)),
                          segment.sites.getSiteAtOrBefore(std::min(right, x.end))),
            .y = segment.y,
            .sites = segment.sites,
            .region = segment.region,
            .cells = std::vector(first, end)};
}

std::vector<RowSegment> FastDetailedPlacer::getSegmentsIn(const BBox &box,
                                                          std::vector<Clip> &clips) const {
    std::vector<RowSegment> clipped;
    auto segment = std::ranges::lower_bound(segments, box.lowerLeft.y, {}, &RowSegment::y);
    for (; segment != segments.end() && segment->y < box.upperRight.y; ++segment) {
        if (segment->x.start < box.upperRight.x && segment->x.end > box.lowerLeft.x) {
            Clip clip{.segment = static_cast<std::size_t>(segment - segments.begin())};
            RowSegment part = getClipped(*segment, box.getX(), clip);
            if (part.x.getLength() > eps) {
                clipped.push_back(std::move(part));
                clips.push_back(std::move(clip));
            }
        }
    }
    return clipped;
}

void FastDetailedPlacer::run(Pass pass, double allowedLoss) {
    const ScopedTimer timer("fastdp passes");
    const auto rowsPerStripe = static_cast<double>(std::max<std::size_t>(opts.stripeRows, 1));
    const std::vector<BBox> stripes =
        getStripes(area, rowsPerStripe * db.getRowHeight(), numPasses++);
    std::vector<ImprovedStripe> improved(stripes.size());
    Solution next = solution;
    parallelFor(
        stripes.size(),
        [&](std::size_t s) {
            auto &[clips, gains] = improved[s];
            Stripe stripe(graph, netsByCell, solution, getSegmentsIn(stripes[s], clips),
                          localIds.local());
            StripeImprover improver(stripe, opts);
            improve(improver, pass, allowedLoss);
            stripe.store(next);
            gains = improver.getProgress();
            for (std::size_t c = 0; c < clips.size(); ++c) {
                clips[c].cells = stripe.getCellIds(c);
            }
        },
        1);
    solution = std::move(next);
    for (const ImprovedStripe &stripe : std::views::reverse(improved)) {
        store(stripe);
    }
    hpwl = db.getHpwl(solution);
    if (hpwl < bestHpwl) {
        best = solution;
        bestHpwl = hpwl;
    }
    if (opts.traceEvery > 0 && numPasses % opts.traceEvery == 0) {
        hooks.showFrame(solution, {.note = std::format("Pass {}", numPasses)});
    }
}

void FastDetailedPlacer::improve(StripeImprover &improver, Pass pass, double allowedLoss) const {
    if (pass == Pass::AllTechniques) {
        improver.swapCells(allowedLoss);
        if (!opts.searchAround) {
            improver.swapVertically();
        }
        if (allowedLoss == 0.0) {
            improver.reorderCells();
        }
    }
    improver.clusterCells(pass == Pass::Legalization ? anyGain : eps);
}

void FastDetailedPlacer::store(const ImprovedStripe &stripe) {
    for (const auto &[segment, first, end, cells] : stripe.clips) {
        std::vector<std::uint32_t> &row = segments[segment].cells;
        const auto place = row.erase(row.begin() + static_cast<std::ptrdiff_t>(first),
                                     row.begin() + static_cast<std::ptrdiff_t>(end));
        row.insert(place, cells.begin(), cells.end());
    }
    for (std::size_t t = 0; t < progress.size(); ++t) {
        progress[t].numChanges += stripe.progress[t].numChanges;
        progress[t].gain += stripe.progress[t].gain;
    }
}

void FastDetailedPlacer::runUntilLittleGain(Pass pass) {
    double before = 0.0;
    std::size_t left = opts.maxIterations;
    do {
        before = hpwl;
        run(pass);
    } while (--left > 0 && before - hpwl >= opts.minImprovement * before);
}

Solution FastDetailedPlacer::place() {
    if (segments.empty()) {
        return solution;
    }
    hooks.showFrame(solution, {.note = "Input - legal placement"});
    run(Pass::Legalization);
    if (opts.allowedLoss > 0.0) {
        const double step =
            opts.allowedLoss * db.getRowHeight() / static_cast<double>(opts.lossPasses);
        for (std::size_t left = opts.lossPasses; left > 0; --left) {
            run(Pass::AllTechniques, step * static_cast<double>(left));
        }
    }
    runUntilLittleGain(Pass::AllTechniques);
    runUntilLittleGain(Pass::Clustering);
    hooks.showFrame(best, {.note = "Output - improved placement"});
    report();
    return best;
}

void FastDetailedPlacer::report() const {
    const double hpwlBefore = db.getHpwl();
    const auto getShare = [hpwlBefore](double change) {
        return std::format("{:+.2f}%", hpwlBefore > 0.0 ? 100.0 * change / hpwlBefore : 0.0);
    };
    ReportTable table("Detailed placement (FastDP)");
    table.setHeaders({"technique", "changes", "HPWL change"});
    std::size_t numChanges = 0;
    for (std::size_t t = 0; t < techniqueNames.size(); ++t) {
        table.addRow({std::string(techniqueNames[t]), std::to_string(progress[t].numChanges),
                      getShare(-progress[t].gain)});
        numChanges += progress[t].numChanges;
    }
    table.addRow({"total", std::to_string(numChanges), getShare(bestHpwl - hpwlBefore)});
    table.emit();
}

Solution runFastdp(const ktDM &db, const FastdpOptions &options, const ProgressHooks &hooks) {
    const ScopedTimer timer("fastdp");
    return FastDetailedPlacer(db, options, hooks).place();
}

}  // namespace ktplace::fastdp
