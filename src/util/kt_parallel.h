#pragma once

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>
#include <vector>

namespace ktplace {

inline constexpr std::size_t parallelGrain = 4096;

template <typename Body>
void parallelFor(std::size_t n, Body body, std::size_t grain = parallelGrain) {
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, n, grain),
                      [&](const tbb::blocked_range<std::size_t> &range) {
                          for (std::size_t i = range.begin(); i < range.end(); ++i) {
                              body(i);
                          }
                      });
}

template <typename Body, typename Sum = double>
Sum getDeterministicSum(std::size_t n, Body body, Sum zero = {}) {
    const std::size_t chunks = (n + parallelGrain - 1) / parallelGrain;
    std::vector<Sum> partial(chunks, zero);
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, chunks, 1),
                      [&](const tbb::blocked_range<std::size_t> &range) {
                          for (std::size_t c = range.begin(); c < range.end(); ++c) {
                              const std::size_t end = std::min(n, (c + 1) * parallelGrain);
                              Sum sum = zero;
                              for (std::size_t i = c * parallelGrain; i < end; ++i) {
                                  sum = sum + body(i);
                              }
                              partial[c] = sum;
                          }
                      });
    return std::accumulate(partial.begin(), partial.end(), zero);
}

inline double getDot(const std::vector<double> &a, const std::vector<double> &b) {
    return getDeterministicSum(a.size(), [&](std::size_t i) {
        return a[i] * b[i];
    });
}

template <typename Term>
double getOrderedSum(std::size_t n, Term term) {
    std::vector<double> terms(n);
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, n, 1024),
                      [&](const tbb::blocked_range<std::size_t> &range) {
                          for (std::size_t i = range.begin(); i < range.end(); ++i) {
                              terms[i] = term(i);
                          }
                      });
    double total = 0.0;
    for (const double t : terms) {
        total += t;
    }
    return total;
}

}  // namespace ktplace
