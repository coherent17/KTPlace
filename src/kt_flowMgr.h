#pragma once

#include "geometry/kt_geometry.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ktplace {

class ktDM;
class kt_option;

class FlowMgr {
public:
    using CommitHook = std::function<void(std::string_view stage, const ktDM &db)>;
    using FrameHook = std::function<void(std::string_view stage, const std::vector<float> &xs,
                                         const std::vector<float> &ys, double hpwl)>;

    FlowMgr();
    ~FlowMgr();

    FlowMgr(const FlowMgr &) = delete;
    FlowMgr &operator=(const FlowMgr &) = delete;
    FlowMgr(FlowMgr &&) noexcept;
    FlowMgr &operator=(FlowMgr &&) noexcept;

    void run(const kt_option &options);

    void setCommitHook(CommitHook hook);
    void setFrameHook(FrameHook hook);

    void begin(const kt_option &options);
    [[nodiscard]] std::string evaluate(const std::string &script);
    void finish();
    [[nodiscard]] bool hasDesign() const;
    [[nodiscard]] bool isFreshlyLoaded(const std::string &dirPath) const;
    [[nodiscard]] const std::string &getDesignPath() const;

    void readDesign(const std::string &dirPath);
    void createFence(const std::string &name, std::vector<BBox> boxes);
    std::size_t addCellsToFence(const std::string &name, std::span<const std::uint32_t> cells);
    void globalPlace();
    void legalize();
    void detailPlace();
    std::string writePlacement(const std::string &path = {});
    void writePlots();
    [[nodiscard]] const ktDM &getDesign() const;
    void reportDesign() const;
    [[nodiscard]] bool isPlacementLegal() const;

private:
    class Impl;
    std::unique_ptr<Impl> pImpl;
};

}  // namespace ktplace
