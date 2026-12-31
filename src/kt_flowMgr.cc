#include "kt_flowMgr.h"

#include "kt_option.h"
#include "kt_tclCmd.h"

#include "adaptor/kt_inputReader.h"
#include "adaptor/kt_placementWriter.h"
#include "datamodel/kt_dm.h"
#include "stage/kt_stageCatalog.h"
#include "tcl/kt_tclMgr.h"
#include "util/kt_log.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"
#include "visualization/kt_plotRecorder.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

struct CommittedStage {
    std::string stage;
    std::string step;
    double hpwl = 0.0;
    std::uint32_t checksum = 0;
};

std::string getSeconds(const TimerStats *time, double TimerStats::*field) {
    return time != nullptr ? std::format("{:.3f}s", time->*field) : std::string();
}

std::string getChange(double before, double after) {
    return before > 0.0 ? std::format("{:+.2f}%", 100.0 * (after / before - 1.0)) : std::string();
}

void reportSummary(std::span<const CommittedStage> stages) {
    ktReportTable table("Run summary");
    table.setHeaders({"stage", "HPWL", "change", "wall", "cpu", "ktDM"});
    double before = 0.0;
    for (const CommittedStage &entry : stages) {
        const TimerStats *time = TimerRegistry::getInstance().find(entry.stage);
        table.addRow({entry.step == entry.stage ? entry.stage
                                                : std::format("{} ({})", entry.stage, entry.step),
                      std::format("{:.6e}", entry.hpwl), getChange(before, entry.hpwl),
                      getSeconds(time, &TimerStats::wallSeconds),
                      getSeconds(time, &TimerStats::cpuSeconds),
                      std::format("{:08x}", entry.checksum)});
        before = entry.hpwl;
    }
    table.emit();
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
    std::vector<CommittedStage> committed;
    bool stepsRun = false;
    bool placementWritten = false;

    void startStep();
    void loadDesign(const std::string &dirPath);
    void runScript();
    void runGlobalPlacement();
    void runLegalization();
    void runDetailedPlacement();
    void runStage(Stage &stage, const StageEntry &entry);
    void savePlacement(const std::string &outputPath) const;
    void drawPictures();
    void commit(std::string_view stageName);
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

double FlowMgr::getHpwl() const {
    return pImpl->getDesign().getHpwl();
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
        runGlobalPlacement();
        runLegalization();
        runDetailedPlacement();
        savePlacement(options.getOutputPath());
    }
    finish();
}

std::string FlowMgr::Impl::evaluate(const std::string &script) {
    return tcl::TclMgr::getInstance().interpreter.eval(script).asString();
}

void FlowMgr::Impl::finish() {
    if (stepsRun && db && !placementWritten) {
        ktlog.warning("the placement was not written; call write_placement to save it");
    }
    drawPictures();
    if (!committed.empty()) {
        ktlog.beginStep("summary");
        TimerRegistry::getInstance().report();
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
    loadDesign(dirPath);
}

void FlowMgr::Impl::globalPlace() {
    startStep();
    runGlobalPlacement();
}

void FlowMgr::Impl::legalize() {
    startStep();
    runLegalization();
}

void FlowMgr::Impl::detailPlace() {
    startStep();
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
}

void FlowMgr::Impl::startStep() {
    (void)getDesign();
    stepsRun = true;
}

void FlowMgr::Impl::loadDesign(const std::string &dirPath) {
    ktlog.beginStep("load");
    ScopedTimer timer("load", true);

    std::error_code ec;
    if (!std::filesystem::is_directory(dirPath, ec)) {
        ktlog.fatal("cannot read input directory: {}", dirPath);
    }

    const std::unique_ptr<InputReader> reader = makeInputReader(dirPath);
    if (!reader) {
        ktlog.fatal("no input format recognises {}", dirPath);
    }
    ktlog.echo("Reading {} input from {}", reader->formatName(), dirPath);

    db = reader->read(dirPath);
    if (!db) {
        ktlog.fatal("Failed to read {} design from {}", reader->formatName(), dirPath);
    }
    reportDesign();
    commit("load");
}

void FlowMgr::Impl::runScript() {
    if (options.tclFile.empty()) {
        return;
    }
    try {
        tcl::TclMgr::getInstance().loadScript(options.tclFile);
    } catch (const tcl::Error &error) {
        ktlog.fatal("{}: {}", options.tclFile, error.what());
    }
}

void FlowMgr::Impl::runStage(Stage &stage, const StageEntry &entry) {
    if (entry.offersFrames() && (plots.isRecording() || frameHook)) {
        plots.beginStage(entry.frameName, entry.frameDirectory);
        stage.setBoundsHook([this](std::span<const BoundsPoint> curve) {
            plots.recordBounds(curve);
        });
        stage.setFrameHook(
            [this, name = entry.frameName, die = db->getPlacementDieBox()](
                const std::vector<float> &xs, const std::vector<float> &ys, const FrameInfo &info) {
                plots.recordFrame(xs, ys, die, info);
                if (frameHook) {
                    frameHook(name, xs, ys, info.hpwl);
                }
            });
    }
    stage.run();
    db->setSolution(stage.getSolution());
}

void FlowMgr::Impl::runGlobalPlacement() {
    const ScopedTimer timer("global placement", true);
    const StageEntry &placer = getChosenGlobalPlacer();
    plots.prepare(options.getPlotDir());
    runStage(*placer.build(*db), placer);
    commit("global placement");
}

void FlowMgr::Impl::runLegalization() {
    const ScopedTimer timer("legalization", true);
    plots.prepare(options.getPlotDir());
    plots.releaseHeldFrames();
    const StageEntry &chosen = getChosenLegalizer();
    const std::size_t tallCells = chosen.placesTallCells ? 0 : db->getMultiRowCells();
    const StageEntry &legalizer = tallCells > 0 ? getMultiRowLegalizer() : chosen;
    const std::unique_ptr<Stage> stage = legalizer.build(*db);
    if (tallCells > 0) {
        ktlog.echo("multi-row legalization ({} cell(s) taller than a row)", tallCells);
        if (chosen.name == "tetris") {
            ktlog.echo("Tetris places cells of one row height only; using the multi-row legalizer");
        }
    }
    runStage(*stage, legalizer);
    db->checkPlacement();
    commit("legalization");
}

void FlowMgr::Impl::runDetailedPlacement() {
    const ScopedTimer timer("detailed placement", true);
    plots.prepare(options.getPlotDir());
    const StageEntry &placer = getDetailedPlacer();
    runStage(*placer.build(*db), placer);
    db->checkPlacement();
    commit("detailed placement");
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

void FlowMgr::Impl::commit(std::string_view stageName) {
    const CommittedStage entry{.stage = std::string(stageName),
                               .step = ktlog.getCurrentStep(),
                               .hpwl = db->getHpwl(),
                               .checksum = db->getChecksum()};
    ktlog.echo("committed to ktDM: HPWL {:.6e}, checksum {:08x}", entry.hpwl, entry.checksum);
    committed.push_back(entry);
    if (commitHook) {
        commitHook(stageName, *db);
    }
}

}  // namespace ktplace
