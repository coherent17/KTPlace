#pragma once

#include <functional>
#include <string_view>
#include <vector>

namespace ktplace {

class ktDM;

struct FlowObserver {
    std::function<void(std::string_view stage, const ktDM &db)> committed;
    std::function<void(std::string_view stage, const std::vector<float> &x,
                       const std::vector<float> &y, double hpwl)>
        frame;
};

}  // namespace ktplace
