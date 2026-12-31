#include "io/kt_inputReader.h"

#include "io/kt_bookshelfReader.h"
#include "io/kt_lefDefReader.h"

#include <vector>

namespace ktplace {

std::unique_ptr<InputReader> makeInputReader(const std::string &dirPath) {
    std::vector<std::unique_ptr<InputReader>> candidates;
    candidates.push_back(std::make_unique<BookshelfReader>());
    candidates.push_back(std::make_unique<LefDefReader>());
    for (std::unique_ptr<InputReader> &candidate : candidates) {
        if (candidate->isRecognised(dirPath)) {
            return std::move(candidate);
        }
    }
    return nullptr;
}

}  // namespace ktplace
