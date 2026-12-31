#pragma once

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "io/kt_inputReader.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace ktplace {

class LefDefReader final : public InputReader {
public:
    explicit LefDefReader(std::unique_ptr<ktDM> db = nullptr);

    ~LefDefReader() override;

    LefDefReader(const LefDefReader &) = delete;
    LefDefReader &operator=(const LefDefReader &) = delete;

    LefDefReader(LefDefReader &&) noexcept;
    LefDefReader &operator=(LefDefReader &&) noexcept;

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

    [[nodiscard]] const ConstraintMgr &getConstraints() const {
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

    class DefParser;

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
    ConstraintMgr fences;
};

}  // namespace ktplace
