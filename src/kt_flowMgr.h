#pragma once

#include "kt_flowObserver.h"

#include <memory>
#include <string>

namespace ktplace {

class kt_option;

class FlowMgr {
public:
    FlowMgr();
    ~FlowMgr();

    FlowMgr(const FlowMgr &) = delete;
    FlowMgr &operator=(const FlowMgr &) = delete;
    FlowMgr(FlowMgr &&) noexcept;
    FlowMgr &operator=(FlowMgr &&) noexcept;

    void run(const kt_option &options);

    void observe(FlowObserver observer);

    void begin(const kt_option &options);
    [[nodiscard]] std::string evaluate(const std::string &script);
    void finish();
    [[nodiscard]] bool hasDesign() const;
    [[nodiscard]] bool isFreshlyLoaded(const std::string &dirPath) const;
    [[nodiscard]] const std::string &getDesignPath() const;

    void readDesign(const std::string &dirPath);
    void globalPlace();
    void legalize();
    void detailPlace();
    std::string writePlacement(const std::string &path = {});
    void writePlots();
    [[nodiscard]] double getHpwl() const;
    void reportDesign() const;
    [[nodiscard]] bool isPlacementLegal() const;

private:
    class Impl;
    std::unique_ptr<Impl> pImpl;
};

}  // namespace ktplace
