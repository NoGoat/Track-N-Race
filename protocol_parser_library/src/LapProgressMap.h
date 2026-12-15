#pragma once

#include <vector>

#include "tnrp/LapDelta.h"
#include "tnrp/LapProgress.h"

namespace tnrp::detail {

// A lap's map (tnrp::LapProgressMap, built by tnrp::LapProgressBuilder) with
// each point's elapsed time alongside, for the lap delta and the Analysis map
// calculations.
struct ProgressMap {
    std::vector<LapProgressPoint> points;
    // Elapsed time at each point, in ms: current_lap_ms, aligned with the lap's
    // official split times by the lap delta when it needs them.
    std::vector<double> elapsedMs;
    float maxDistance{};
};

ProgressMap buildProgressMap(const AnalysisLapProgress& lap);

// Elapsed seconds at a lap distance; NaN outside the recorded distances.
double interpolateElapsed(const ProgressMap& progress, float distance);

} // namespace tnrp::detail
