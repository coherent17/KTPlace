#pragma once

#include "adaptor/kt_inputReader.h"
#include "datamodel/kt_dm.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace ktplace {

class BookshelfInputAdapter final : public InputReader {
public:
    explicit BookshelfInputAdapter(std::unique_ptr<ktDM> db = nullptr);

    ~BookshelfInputAdapter() override;

    BookshelfInputAdapter(const BookshelfInputAdapter &) = delete;
    BookshelfInputAdapter &operator=(const BookshelfInputAdapter &) = delete;

    BookshelfInputAdapter(BookshelfInputAdapter &&) noexcept;
    BookshelfInputAdapter &operator=(BookshelfInputAdapter &&) noexcept;

    [[nodiscard]] bool isRecognised(const std::string &dirPath) const override;
    [[nodiscard]] std::unique_ptr<ktDM> read(const std::string &dirPath) override;
    [[nodiscard]] std::string_view formatName() const override {
        return "bookshelf";
    }

    [[nodiscard]] bool readFromDirectory(const std::string &dirPath);

    [[nodiscard]] bool readFromFiles(const std::string &nodesFile, const std::string &netsFile,
                                     const std::string &plFile = "",
                                     const std::string &sclFile = "",
                                     const std::string &wtsFile = "");

    [[nodiscard]] ktDM &getDM() {
        return *db;
    }
    [[nodiscard]] const ktDM &getDM() const {
        return *db;
    }

    [[nodiscard]] std::unique_ptr<ktDM> releaseDM() {
        return std::move(db);
    }

private:
    bool parseNodesFile(const std::string &filePath);
    bool parseNetsFile(const std::string &filePath);
    bool parsePlacementFile(const std::string &filePath);
    bool parseSclFile(const std::string &filePath);
    bool parseWtsFile(const std::string &filePath);

    bool parsePlacementLine(const std::string &line);
    bool parseSclRow(const std::vector<std::string> &tokens);

    std::string stripComments(const std::string &line);
    std::vector<std::string> tokenize(const std::string &line);

    std::unique_ptr<ktDM> db;
    std::unordered_map<std::string, double> netWeights;
};

}  // namespace ktplace
