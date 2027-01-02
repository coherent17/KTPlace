#include "kt_flowMgr.h"

#include "kt_option.h"
#include "kt_tclCmd.h"

#include "cluster/cluster.h"
#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_solution.h"
#include "detailPlacer/abcdplace/abcdplace.h"
#include "detailPlacer/fastdp/fastdp.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/eplace/eplace.h"
#include "globalPlacer/kraftwerk2/kraftwerk2.h"
#include "globalPlacer/ntuplace1/ntuplace1.h"
#include "globalPlacer/simpl/simpl.h"
#include "io/kt_bookshelfWriter.h"
#include "io/kt_inputReader.h"
#include "legalizer/abacus/abacus.h"
#include "legalizer/multirow/multirow.h"
#include "legalizer/ripplelg/ripplelg.h"
#include "legalizer/tetris/tetris.h"
#include "tcl/kt_tcl.h"
#include "util/kt_configMgr.h"
#include "util/kt_log.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"
#include "visualization/kt_frame.h"
#include "visualization/kt_plotRecorder.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iomanip>
#include <ios>
#include <memory>
#include <oneapi/tbb/global_control.h>
#include <oneapi/tbb/info.h>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

template <auto place, typename Options>
Solution run(const ktDM &db, const ProgressHooks &hooks) {
    const auto options = loadOptions<Options>();
    const std::size_t movable = db.getNumMovableCells();
    ktlog.beginStep(std::string(toString(Options::component)));
    ktlog.echo(
        "database built from ktDM {:08x}: {} cells ({} movable, {} fixed), {} nets, {} pins, {} "
        "rows",
        db.getChecksum(), db.getNumCells(), movable, db.getNumCells() - movable, db.getNumNets(),
        db.getNumPins(), db.getNumRows());
    reportOptions(options);
    const ScopedTimer timer(std::string(toString(Options::component)));
    return place(db, options, hooks);
}

using Placer = Solution (*)(const ktDM &db, const ProgressHooks &hooks);

struct AlgorithmEntry {
    std::string_view name;
    std::string_view title;
    Placer run = nullptr;
    Placer resume = nullptr;
    Placer placeClusters = nullptr;
    bool placesMultiRowCells = false;
};

constexpr std::array globalPlacers{
    AlgorithmEntry{.name = "eplace",
                   .title = "ePlace",
                   .run = run<eplace::runEplace, EplaceOptions>,
                   .resume = run<eplace::resumeEplace, EplaceOptions>,
                   .placeClusters = run<eplace::placeClusters, EplaceOptions>},
    AlgorithmEntry{.name = "simpl",
                   .title = "SimPL",
                   .run = run<simpl::runSimpl, SimplOptions>,
                   .resume = run<simpl::resumeSimpl, SimplOptions>,
                   .placeClusters = run<simpl::runSimpl, SimplOptions>},
    AlgorithmEntry{.name = "ntuplace1",
                   .title = "NTUplace1",
                   .run = run<ntuplace1::runNtuplace1, Ntuplace1Options>,
                   .resume = run<ntuplace1::runNtuplace1, Ntuplace1Options>},
    AlgorithmEntry{.name = "kraftwerk2",
                   .title = "Kraftwerk2",
                   .run = run<kraftwerk2::runKraftwerk2, Kraftwerk2Options>},
};

constexpr std::array legalizers{
    AlgorithmEntry{
        .name = "abacus", .title = "Abacus", .run = run<abacus::runAbacus, AbacusOptions>},
    AlgorithmEntry{
        .name = "tetris", .title = "Tetris", .run = run<tetris::runTetris, TetrisOptions>},
    AlgorithmEntry{.name = "ripplelg",
                   .title = "RippleLG",
                   .run = run<ripplelg::runRipplelg, RipplelgOptions>,
                   .placesMultiRowCells = true},
};

constexpr std::array detailedPlacers{
    AlgorithmEntry{
        .name = "fastdp", .title = "FastDP", .run = run<fastdp::runFastdp, FastdpOptions>},
    AlgorithmEntry{.name = "abcdplace",
                   .title = "ABCDPlace",
                   .run = run<abcdplace::runAbcdplace, AbcdplaceOptions>},
};

std::string getNameList(std::span<const AlgorithmEntry> entries) {
    std::string list(entries.front().name);
    for (std::size_t i = 1; i < entries.size(); ++i) {
        list += i + 1 < entries.size() ? ", " : " or ";
        list += entries[i].name;
    }
    return list;
}

const AlgorithmEntry &getChosen(std::span<const AlgorithmEntry> entries, std::string_view name,
                                std::string_view kind) {
    const auto found = std::ranges::find(entries, name, &AlgorithmEntry::name);
    if (found == entries.end()) {
        ktlog.fatal("unknown {} '{}'; expected {}", kind, name, getNameList(entries));
    }
    return *found;
}

class CellsHeldFixed {
public:
    CellsHeldFixed(ktDM &database, const std::vector<std::size_t> &heldCells)
        : db(database), cells(heldCells) {
        setFixed(true);
    }
    ~CellsHeldFixed() {
        setFixed(false);
    }
    CellsHeldFixed(const CellsHeldFixed &) = delete;
    CellsHeldFixed &operator=(const CellsHeldFixed &) = delete;

private:
    void setFixed(bool fixed) {
        for (const std::size_t c : cells) {
            db.setCellFixed(c, fixed);
        }
    }

    ktDM &db;
    const std::vector<std::size_t> &cells;
};

struct CommittedStage {
    std::string stage;
    std::string step;
    double wallSeconds = 0.0;
    double cpuSeconds = 0.0;
    double hpwl = 0.0;
    std::uint32_t checksum = 0;
};

std::string getDesignName(const std::string &directory) {
    return (std::filesystem::path(directory) / "").parent_path().filename().string();
}

std::string getChange(double before, double after) {
    return before > 0.0 ? std::format("{:+.2f}%", 100.0 * (after / before - 1.0)) : std::string();
}

void reportSummary(std::span<const CommittedStage> stages) {
    ReportTable table("Run summary");
    table.setHeaders({"stage", "HPWL", "change", "wall", "cpu", "ktDM"});
    double before = 0.0;
    for (const CommittedStage &entry : stages) {
        table.addRow({entry.step == entry.stage ? entry.stage
                                                : std::format("{} ({})", entry.stage, entry.step),
                      std::format("{:.6e}", entry.hpwl), getChange(before, entry.hpwl),
                      std::format("{:.3f}s", entry.wallSeconds),
                      std::format("{:.3f}s", entry.cpuSeconds),
                      std::format("{:08x}", entry.checksum)});
        before = entry.hpwl;
    }
    table.emit();
}

void writeTimerFile(const std::string &path, const std::string &design, std::size_t threads,
                    std::span<const CommittedStage> stages) {
    const std::vector<TimedRun> runs = TimerRegistry::getInstance().getRuns();
    std::ofstream file(path, std::ios::binary);
    file << std::format(R"({{"program":"KTPlace {}","threads":{},"design":)", version, threads)
         << std::quoted(design) << R"(,"stages":[)";
    std::string_view separator = "\n";
    for (const CommittedStage &entry : stages) {
        file << separator
             << std::format(R"({{"stage":"{}","algorithm":"{}","hpwl":{:.1f},"ktDM":"{:08x}"}})",
                            entry.stage, entry.step, entry.hpwl, entry.checksum);
        separator = ",\n";
    }
    file << "\n],\"steps\":[";
    separator = "\n";
    for (const TimedRun &run : runs) {
        const std::chrono::duration<double> start = run.start - runs.front().start;
        file << separator
             << std::format(
                    R"({{"step":"{}","depth":{},"start":{:.6f},"wall":{:.6f},"cpu":{:.6f}}})",
                    run.step, run.depth, start.count(), run.wallSeconds, run.cpuSeconds);
        separator = ",\n";
    }
    file << "\n]}\n";
    if (!file.flush()) {
        ktlog.warning("cannot write '{}'", path);
    }
}

}  // namespace

class FlowMgr::Impl {
public:
    CommitHook commitHook;
    FrameHook frameHook;
    kt_option options;
    std::unique_ptr<ktDM> db;

    void begin(const kt_option &sessionOptions);
    void run(const kt_option &runOptions);
    std::string evaluate(const std::string &script);
    void finish();

    void readDesign(const std::string &dirPath);
    void createFence(const std::string &name, std::vector<BBox> boxes);
    std::size_t addCellsToFence(const std::string &name, std::span<const std::uint32_t> cells);
    void globalPlace();
    void legalize();
    void detailPlace();
    std::string writePlacement(const std::string &path);
    void writePlots();
    [[nodiscard]] const ktDM &getDesign() const;
    [[nodiscard]] bool isFreshlyLoaded(const std::string &dirPath) const;
    void reportDesign() const;

private:
    std::string loadedDesign;
    std::string sessionLog;
    PlotRecorder plots;
    const AlgorithmEntry *globalPlacer = nullptr;
    const AlgorithmEntry *legalizer = nullptr;
    const AlgorithmEntry *detailedPlacer = nullptr;
    std::vector<CommittedStage> committed;
    std::string_view runningStage;
    std::optional<tbb::global_control> threadLimit;
    std::size_t threads = 0;
    bool hasNewFences = false;
    bool stepsRun = false;
    bool placementWritten = false;

    [[nodiscard]] std::optional<int> getFence(const std::string &name) const;
    void showNewFences();
    void startStep();
    void loadDesign(const std::string &dirPath);
    void runScript();
    void runGlobalPlacement();
    void runLegalization();
    void runDetailedPlacement();
    void chooseAlgorithms();
    void limitThreads();
    void runStage(std::string_view name, const std::function<void()> &work);
    void run(const AlgorithmEntry &algorithm, std::string_view heading, Placer place);
    void placeClusters(const ClusterOptions &clusterOptions);
    ProgressHooks getHooks(const AlgorithmEntry &algorithm, std::string_view heading,
                           std::function<Solution(const Solution &)> getCells = std::identity());
    void savePlacement(const std::string &outputPath) const;
    void drawPictures();
    void commit(std::string_view stageName, const Stopwatch &stopwatch);
};

FlowMgr::FlowMgr() : pImpl(std::make_unique<Impl>()) {
    bindTclCommands(*this);
}

FlowMgr::~FlowMgr() {
    unbindTclCommands(*this);
}

FlowMgr::FlowMgr(FlowMgr &&) noexcept = default;
FlowMgr &FlowMgr::operator=(FlowMgr &&) noexcept = default;

void FlowMgr::run(const kt_option &options) {
    pImpl->run(options);
}

void FlowMgr::setCommitHook(CommitHook hook) {
    pImpl->commitHook = std::move(hook);
}

void FlowMgr::setFrameHook(FrameHook hook) {
    pImpl->frameHook = std::move(hook);
}

void FlowMgr::begin(const kt_option &options) {
    pImpl->begin(options);
    bindTclCommands(*this);
}

std::string FlowMgr::evaluate(const std::string &script) {
    return pImpl->evaluate(script);
}

void FlowMgr::finish() {
    pImpl->finish();
}

bool FlowMgr::hasDesign() const {
    return pImpl->db != nullptr;
}

bool FlowMgr::isFreshlyLoaded(const std::string &dirPath) const {
    return pImpl->isFreshlyLoaded(dirPath);
}

const std::string &FlowMgr::getDesignPath() const {
    return pImpl->options.inputPath;
}

void FlowMgr::readDesign(const std::string &dirPath) {
    pImpl->readDesign(dirPath);
}

void FlowMgr::createFence(const std::string &name, std::vector<BBox> boxes) {
    pImpl->createFence(name, std::move(boxes));
}

std::size_t FlowMgr::addCellsToFence(const std::string &name,
                                     std::span<const std::uint32_t> cells) {
    return pImpl->addCellsToFence(name, cells);
}

void FlowMgr::globalPlace() {
    pImpl->globalPlace();
}

void FlowMgr::legalize() {
    pImpl->legalize();
}

void FlowMgr::detailPlace() {
    pImpl->detailPlace();
}

std::string FlowMgr::writePlacement(const std::string &path) {
    return pImpl->writePlacement(path);
}

void FlowMgr::writePlots() {
    pImpl->writePlots();
}

const ktDM &FlowMgr::getDesign() const {
    return pImpl->getDesign();
}

void FlowMgr::reportDesign() const {
    pImpl->reportDesign();
}

bool FlowMgr::isPlacementLegal() const {
    const ktDM &db = pImpl->getDesign();
    db.checkPlacement();
    return db.getDefects().empty();
}

void FlowMgr::Impl::begin(const kt_option &sessionOptions) {
    options = sessionOptions;
    if (options.getLogFile() == sessionLog) {
        return;
    }
    sessionLog = options.getLogFile();
    ktlog.configure(sessionLog, options.verbose);
    ktlog.beginStep("setup");
    options.report();
}

void FlowMgr::Impl::run(const kt_option &runOptions) {
    const bool alreadyLoaded = isFreshlyLoaded(runOptions.inputPath);
    begin(runOptions);
    if (!options.inputPath.empty() && !alreadyLoaded) {
        readDesign(options.inputPath);
    }
    runScript();
    if (!stepsRun) {
        if (!db) {
            ktlog.fatal("nothing to place: give a design directory, or read_design in the script");
        }
        chooseAlgorithms();
        runGlobalPlacement();
        runLegalization();
        runDetailedPlacement();
        savePlacement(options.getOutputPath());
    }
    finish();
}

std::string FlowMgr::Impl::evaluate(const std::string &script) {
    std::string result = getTclInterpreter().eval(script).asString();
    showNewFences();
    return result;
}

void FlowMgr::Impl::finish() {
    if (stepsRun && db && !placementWritten) {
        ktlog.warning("the placement was not written; call write_placement to save it");
    }
    drawPictures();
    if (!committed.empty()) {
        ktlog.beginStep("summary");
        TimerRegistry::getInstance().report();
        writeTimerFile(options.getTimerFile(), getDesignName(loadedDesign), threads, committed);
        reportSummary(committed);
    }
}

bool FlowMgr::Impl::isFreshlyLoaded(const std::string &dirPath) const {
    return db && !dirPath.empty() && dirPath == loadedDesign && !stepsRun && committed.size() == 1;
}

void FlowMgr::Impl::readDesign(const std::string &dirPath) {
    options.inputPath = dirPath;
    loadedDesign = dirPath;
    plots.discard();
    committed.clear();
    hasNewFences = false;
    runStage("load", [&] {
        loadDesign(dirPath);
    });
}

void FlowMgr::Impl::createFence(const std::string &name, std::vector<BBox> boxes) {
    if (getFence(name)) {
        throw std::invalid_argument(std::format("there is already a fence {}", name));
    }
    const BBox die = db->getDie();
    for (BBox &box : boxes) {
        box = box.getIntersection(die);
    }
    if (db->addFence(name, std::move(boxes)) == noRegion) {
        throw std::invalid_argument(std::format("fence {} has no area inside the die", name));
    }
    hasNewFences = true;
}

std::size_t FlowMgr::Impl::addCellsToFence(const std::string &name,
                                           std::span<const std::uint32_t> cells) {
    const std::optional<int> fence = getFence(name);
    if (!fence) {
        throw std::invalid_argument(std::format("there is no fence {}", name));
    }
    hasNewFences = true;
    return db->addCellsToFence(*fence, cells);
}

std::optional<int> FlowMgr::Impl::getFence(const std::string &name) const {
    const std::vector<Region> &fences = getDesign().getConstraints().getRegions();
    const auto fence = std::ranges::find(fences, name, &Region::name);
    return fence == fences.end() ? std::nullopt
                                 : std::optional(static_cast<int>(fence - fences.begin()));
}

void FlowMgr::Impl::showNewFences() {
    if (!std::exchange(hasNewFences, false)) {
        return;
    }
    db->reportFences();
    if (commitHook) {
        commitHook("fences", *db);
    }
}

void FlowMgr::Impl::globalPlace() {
    startStep();
    chooseAlgorithms();
    runGlobalPlacement();
}

void FlowMgr::Impl::legalize() {
    startStep();
    chooseAlgorithms();
    runLegalization();
}

void FlowMgr::Impl::detailPlace() {
    startStep();
    chooseAlgorithms();
    runDetailedPlacement();
}

std::string FlowMgr::Impl::writePlacement(const std::string &path) {
    startStep();
    const std::string target = path.empty() ? options.getOutputPath() : path;
    savePlacement(target);
    placementWritten = true;
    return target;
}

void FlowMgr::Impl::writePlots() {
    startStep();
    drawPictures();
}

const ktDM &FlowMgr::Impl::getDesign() const {
    if (!db) {
        throw std::logic_error("no design is loaded; call read_design first");
    }
    return *db;
}

void FlowMgr::Impl::reportDesign() const {
    const ktDM &loaded = getDesign();
    loaded.report();
    loaded.reportStatistics();
    loaded.reportUtilisation();
    if (loaded.hasFences()) {
        loaded.reportFences();
    }
}

void FlowMgr::Impl::startStep() {
    (void)getDesign();
    stepsRun = true;
}

void FlowMgr::Impl::loadDesign(const std::string &dirPath) {
    ktlog.beginStep("load");
    std::error_code ec;
    if (!std::filesystem::is_directory(dirPath, ec)) {
        ktlog.fatal("cannot read input directory: {}", dirPath);
    }

    const InputFormat *format = getInputFormat(dirPath);
    if (format == nullptr) {
        ktlog.fatal("no input format recognises {}", dirPath);
    }
    ktlog.echo("Reading {} input from {}", format->name, dirPath);
    try {
        db = format->read(dirPath);
    } catch (const std::exception &error) {
        ktlog.fatal("cannot read the {} design in {}: {}", format->name, dirPath, error.what());
    }
    reportDesign();
}

void FlowMgr::Impl::runScript() {
    if (options.tclFile.empty()) {
        return;
    }
    try {
        getTclInterpreter().evalFile(options.tclFile);
        ConfigMgr::getInstance().report();
    } catch (const tcl::Error &error) {
        ktlog.fatal("{}: {}", options.tclFile, error.what());
    }
}

void FlowMgr::Impl::chooseAlgorithms() {
    globalPlacer =
        &getChosen(globalPlacers, loadOptions<GlobalPlacerOptions>().algorithm, "placer");
    legalizer = &getChosen(legalizers, loadOptions<LegalizerOptions>().algorithm, "legalizer");
    detailedPlacer = &getChosen(detailedPlacers, loadOptions<DetailedPlacerOptions>().algorithm,
                                "detailed placer");
}

void FlowMgr::Impl::run(const AlgorithmEntry &algorithm, std::string_view heading, Placer place) {
    db->setSolution(place(*db, getHooks(algorithm, heading)));
}

ProgressHooks FlowMgr::Impl::getHooks(const AlgorithmEntry &algorithm, std::string_view heading,
                                      std::function<Solution(const Solution &)> getCells) {
    const double hpwlBefore = committed.size() > 1 ? committed.back().hpwl : 0.0;
    plots.beginStage(algorithm.name, std::format("{} - {}", heading, algorithm.title), hpwlBefore);
    ProgressHooks hooks;
    hooks.onBounds = [this](std::span<const BoundsPoint> curve) {
        plots.recordBounds(curve);
    };
    if (plots.isRecordingFrames() || frameHook) {
        hooks.onFrame = [this, getCells = std::move(getCells)](const Solution &placed,
                                                               const FrameInfo &info) {
            const Solution solution = getCells(placed);
            const CellPositions cells{.x = {solution.x.begin(), solution.x.end()},
                                      .y = {solution.y.begin(), solution.y.end()}};
            const double hpwl = db->getHpwl(placed);
            plots.recordFrame(cells, hpwl, info);
            if (frameHook) {
                frameHook(runningStage, cells.x, cells.y, hpwl);
            }
        };
    }
    return hooks;
}

void FlowMgr::Impl::placeClusters(const ClusterOptions &clusterOptions) {
    if (globalPlacer->placeClusters == nullptr) {
        ktlog.fatal("{} cannot place the cells from where the clusters are; use eplace or simpl",
                    globalPlacer->title);
    }
    Solution cells;
    {
        const cluster::CellClusters clusters(*db, clusterOptions);
        const auto getCells = [&clusters](const Solution &placed) {
            return clusters.getCellPositions(placed);
        };
        cells = getCells(globalPlacer->placeClusters(
            *db, getHooks(*globalPlacer, "Placement of clusters", getCells)));
    }
    db->setSolution(cells);
}

void FlowMgr::Impl::limitThreads() {
    const auto usable = static_cast<std::size_t>(tbb::info::default_concurrency());
    const std::size_t asked =
        options.threads > 0 ? options.threads : loadOptions<FlowOptions>().threads;
    const std::size_t limit = asked > 0 ? std::min(asked, usable) : usable;
    if (limit != threads) {
        threads = limit;
        threadLimit.reset();
        threadLimit.emplace(tbb::global_control::max_allowed_parallelism, threads);
        ktlog.echo("using {} of {} threads", threads, usable);
    }
}

void FlowMgr::Impl::runStage(std::string_view name, const std::function<void()> &work) {
    showNewFences();
    limitThreads();
    runningStage = name;
    const Stopwatch stopwatch;
    {
        const ScopedTimer timer(std::string(name), true);
        work();
    }
    commit(name, stopwatch);
}

void FlowMgr::Impl::runGlobalPlacement() {
    plots.prepare(options.getPlotDir());
    const auto clusterOptions = loadOptions<ClusterOptions>();
    const bool usesClusters = clusterOptions.algorithm != "none";
    if (usesClusters) {
        runStage("placement of clusters", [&] {
            placeClusters(clusterOptions);
        });
    }
    runStage("global placement", [&] {
        run(*globalPlacer, "Global placement",
            usesClusters ? globalPlacer->resume : globalPlacer->run);
    });
    constexpr std::size_t mostRowsOfACell = 3;
    const std::vector<std::size_t> macros = db->getCellsTallerThan(mostRowsOfACell);
    if (macros.empty() || !loadOptions<GlobalPlacerOptions>().macrosFirst) {
        return;
    }
    runStage("macro legalization", [&] {
        ktlog.beginStep("macro legalization");
        db->setSolution(multirow::placeMacros(*db, macros));
    });
    if (globalPlacer->resume != nullptr) {
        runStage("placement around macros", [&] {
            const CellsHeldFixed held(*db, macros);
            run(*globalPlacer, "Placement around macros", globalPlacer->resume);
        });
    }
}

void FlowMgr::Impl::runLegalization() {
    plots.prepare(options.getPlotDir());
    runStage("legalization", [this] {
        const std::vector<std::size_t> multiRowCells =
            legalizer->placesMultiRowCells ? std::vector<std::size_t>{} : db->getCellsTallerThan(1);
        if (!multiRowCells.empty()) {
            ktlog.beginStep("legalization");
            ktlog.echo("{} places cells of one row only, so the multi-row cells go first",
                       legalizer->title);
            db->setSolution(multirow::placeMultiRowCells(*db, multiRowCells));
        }
        const CellsHeldFixed held(*db, multiRowCells);
        run(*legalizer, "Legalization", legalizer->run);
    });
    db->checkPlacement();
}

void FlowMgr::Impl::runDetailedPlacement() {
    plots.prepare(options.getPlotDir());
    runStage("detailed placement", [this] {
        run(*detailedPlacer, "Detailed placement", detailedPlacer->run);
    });
    db->checkPlacement();
}

void FlowMgr::Impl::savePlacement(const std::string &outputPath) const {
    ktlog.beginStep("write");
    const ScopedTimer timer("write", true);
    writeBookshelfPlacement(*db, outputPath);
}

void FlowMgr::Impl::drawPictures() {
    if (db) {
        plots.draw(*db);
    }
}

void FlowMgr::Impl::commit(std::string_view stageName, const Stopwatch &stopwatch) {
    const CommittedStage entry{.stage = std::string(stageName),
                               .step = ktlog.getCurrentStep(),
                               .wallSeconds = stopwatch.getElapsedSeconds(),
                               .cpuSeconds = stopwatch.getCpuElapsedSeconds(),
                               .hpwl = db->getHpwl(),
                               .checksum = db->getChecksum()};
    ktlog.echo("committed to ktDM: HPWL {:.6e}, checksum {:08x}", entry.hpwl, entry.checksum);
    committed.push_back(entry);
    if (commitHook) {
        commitHook(stageName, *db);
    }
}

}  // namespace ktplace
