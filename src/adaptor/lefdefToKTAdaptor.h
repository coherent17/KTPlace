#pragma once

#include "adaptor/kt_inputReader.h"
#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace ktplace {

class LefDefInputAdapter final : public InputReader {
public:
    explicit LefDefInputAdapter(std::unique_ptr<ktDM> db = nullptr);

    ~LefDefInputAdapter() override;

    LefDefInputAdapter(const LefDefInputAdapter &) = delete;
    LefDefInputAdapter &operator=(const LefDefInputAdapter &) = delete;

    LefDefInputAdapter(LefDefInputAdapter &&) noexcept;
    LefDefInputAdapter &operator=(LefDefInputAdapter &&) noexcept;

    [[nodiscard]] bool isRecognised(const std::string &dirPath) const override;
    [[nodiscard]] std::unique_ptr<ktDM> read(const std::string &dirPath) override;
    [[nodiscard]] std::string_view formatName() const override {
        return "lefdef";
    }

    [[nodiscard]] bool readFromDirectory(const std::string &dirPath);

    [[nodiscard]] bool readFromFiles(const std::string &defFile,
                                     const std::vector<std::string> &lefFiles);

    [[nodiscard]] ktDM &getDM() {
        return *db;
    }
    [[nodiscard]] const ktDM &getDM() const {
        return *db;
    }

    [[nodiscard]] const constraintMgr &getConstraints() const {
        return fences;
    }

    [[nodiscard]] std::unique_ptr<ktDM> releaseDM() {
        return std::move(db);
    }

private:
    struct MacroRec {
        double widthMicrons = 1.0;
        double heightMicrons = 1.0;
        std::unordered_map<std::string, bool> pinIsInput;
        std::unordered_map<std::string, Point> pinOffset;
        std::unordered_map<std::string, bool> pinExists;
    };

    struct NetPinRef {
        std::string inst;
        std::string pin;
        std::string ioPin;
    };

    bool parseLefFile(const std::string &filePath);
    bool parseDefFile(const std::string &filePath);
    void peekDefUnits(const std::string &filePath);

    std::vector<std::string> static tokenize(const std::string &line);
    std::string static sanitizeName(const std::string &name);

    std::unique_ptr<ktDM> db;
    std::unordered_map<std::string, MacroRec> macros;
    std::unordered_map<std::string, std::string> instMacro;
    double unitsPerMicron = 1.0;
    double siteWidthMicrons = 0.0;
    double siteHeightMicrons = 0.0;
    constraintMgr fences;
};

}  // namespace ktplace
