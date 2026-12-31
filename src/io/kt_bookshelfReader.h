#pragma once

#include "datamodel/kt_dm.h"
#include "io/kt_inputReader.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace ktplace {

class BookshelfReader final : public InputReader {
public:
    explicit BookshelfReader(std::unique_ptr<ktDM> db = nullptr);

    ~BookshelfReader() override;

    BookshelfReader(const BookshelfReader &) = delete;
    BookshelfReader &operator=(const BookshelfReader &) = delete;

    BookshelfReader(BookshelfReader &&) noexcept;
    BookshelfReader &operator=(BookshelfReader &&) noexcept;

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
    struct PinRec;
    struct NetRec;

    bool parseNodesFile(const std::string &filePath);
    bool parseNetsFile(const std::string &filePath);
    bool parsePlacementFile(const std::string &filePath);
    bool parseSclFile(const std::string &filePath);
    bool parseWtsFile(const std::string &filePath);

    static std::vector<NetRec> findNets(const std::vector<std::string> &lines);
    static void parsePins(const std::vector<std::string> &lines, NetRec &net);
    void addNet(const NetRec &net);
    bool parsePlacementLine(const std::string &line);
    void parseSclRow(const std::vector<std::string> &lines);

    static std::string stripComments(const std::string &line);
    static std::vector<std::string> tokenize(const std::string &line);

    std::unique_ptr<ktDM> db;
    std::unordered_map<std::string, double> netWeights;
};

}  // namespace ktplace
