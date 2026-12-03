#include "tnrp/RowPairing.h"

namespace tnrp {

std::vector<int32_t> nearestRowIndices(const double* keys, size_t nKeys,
                                       const double* targets, size_t nTargets, double lag) {
    std::vector<int32_t> out(nTargets, -1);
    const auto key = [keys](size_t i) { return keys[i]; };
    for (size_t t = 0; t < nTargets; ++t)
        out[t] = static_cast<int32_t>(nearestRowIndex(nKeys, key, targets[t], lag));
    return out;
}

std::vector<int32_t> interleaveRows(const double* aKeys, size_t nA, const double* bKeys, size_t nB) {
    std::vector<int32_t> out;
    out.reserve(nA + nB);
    size_t i = 0, j = 0;
    while (i < nA || j < nB) {
        if (i < nA && (j >= nB || aKeys[i] <= bKeys[j])) out.push_back(static_cast<int32_t>(i++));
        else out.push_back(-static_cast<int32_t>(j++) - 1);
    }
    return out;
}

} // namespace tnrp
