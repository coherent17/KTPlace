#include "stage/kt_stageCatalog.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_optionDb.h"
#include "detailPlacer/fastdp/fastdp_dm.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_dm.h"
#include "globalPlacer/ntuplace1/ntuplace1_dm.h"
#include "globalPlacer/simpl/simpl_dm.h"
#include "legalizer/abacus/abacus_dm.h"
#include "legalizer/multirow/multirow_dm.h"
#include "legalizer/ripplelg/ripplelg_dm.h"
#include "legalizer/tetris/tetris_dm.h"
#include "util/kt_log.h"

#include <algorithm>
#include <array>
#include <span>
#include <string>

namespace ktplace {

namespace {

template <auto buildModel>
std::unique_ptr<Stage> build(const ktDM &db) {
    return std::make_unique<decltype(buildModel(db))>(buildModel(db));
}

constexpr std::array globalPlacers{
    StageEntry{.name = "simpl",
               .build = build<simpl::buildSimplDM>,
               .frameName = "simpl",
               .frameDirectory = "simpl"},
    StageEntry{.name = "ntuplace1", .build = build<ntuplace1::buildNtuplace1DM>},
    StageEntry{.name = "kraftwerk2",
               .build = build<kraftwerk2::buildKraftwerk2DM>,
               .frameName = "kraftwerk2",
               .frameDirectory = "kraftwerk2"},
};

constexpr std::array legalizers{
    StageEntry{.name = "abacus", .build = build<abacus::buildAbacusDM>, .frameName = "legalize"},
    StageEntry{
        .name = "tetris", .build = build<tetris::buildTetrisDM>, .frameName = "legalize_tetris"},
    StageEntry{.name = "ripplelg",
               .build = build<ripplelg::buildRipplelgDM>,
               .frameName = "legalize_ripple",
               .placesTallCells = true},
};

constexpr StageEntry multiRowLegalizer{.name = "multirow",
                                       .build = build<multirow::buildMultiRowDM>,
                                       .frameName = "legalize_multi",
                                       .placesTallCells = true};

constexpr StageEntry detailedPlacer{
    .name = "fastdp", .build = build<fastdp::buildFastdpDM>, .frameName = "detailplace"};

std::string getNameList(std::span<const StageEntry> entries) {
    std::string list(entries.front().name);
    for (std::size_t i = 1; i < entries.size(); ++i) {
        list += i + 1 < entries.size() ? ", " : " or ";
        list += entries[i].name;
    }
    return list;
}

const StageEntry &getChosen(std::span<const StageEntry> entries, std::string_view key,
                            std::string_view kind) {
    const std::string name = OptionDb::getInstance()
                                 .getComponentOption(Component::Flow)
                                 .get<std::string>(key)
                                 .value_or(std::string(entries.front().name));
    const auto found = std::ranges::find(entries, name, &StageEntry::name);
    if (found == entries.end()) {
        ktlog.fatal("unknown {} '{}'; expected {}", kind, name, getNameList(entries));
    }
    return *found;
}

}  // namespace

const StageEntry &getChosenGlobalPlacer() {
    return getChosen(globalPlacers, "algorithm", "placer");
}

const StageEntry &getChosenLegalizer() {
    return getChosen(legalizers, "legalizer", "legalizer");
}

const StageEntry &getMultiRowLegalizer() {
    return multiRowLegalizer;
}

const StageEntry &getDetailedPlacer() {
    return detailedPlacer;
}

}  // namespace ktplace
