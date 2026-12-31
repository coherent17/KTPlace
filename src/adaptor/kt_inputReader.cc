#include "adaptor/kt_inputReader.h"

#include "adaptor/bookshelfToKTAdaptor.h"
#include "adaptor/lefdefToKTAdaptor.h"

#include <vector>

namespace ktplace {

std::unique_ptr<InputReader> makeInputReader(const std::string &dirPath) {
    std::vector<std::unique_ptr<InputReader>> candidates;
    candidates.push_back(std::make_unique<BookshelfInputAdapter>());
    candidates.push_back(std::make_unique<LefDefInputAdapter>());
    for (std::unique_ptr<InputReader> &candidate : candidates) {
        if (candidate->isRecognised(dirPath)) {
            return std::move(candidate);
        }
    }
    return nullptr;
}

}  // namespace ktplace
