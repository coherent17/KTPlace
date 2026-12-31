#pragma once

#include "datamodel/kt_dm.h"

#include <memory>
#include <string>
#include <string_view>

namespace ktplace {

class InputReader {
public:
    virtual ~InputReader() = default;

    [[nodiscard]] virtual bool isRecognised(const std::string &dirPath) const = 0;

    [[nodiscard]] virtual std::unique_ptr<ktDM> read(const std::string &dirPath) = 0;

    [[nodiscard]] virtual std::string_view formatName() const = 0;
};

[[nodiscard]] std::unique_ptr<InputReader> makeInputReader(const std::string &dirPath);

}  // namespace ktplace
