#pragma once

#include "tnrp/MergedLapTimeline.h"
#include "tnrp/TnrdReader.h"

#include <string>
#include <vector>

namespace tnrp {

struct AnalysisLapProgress;

// A recording's answers to a phone's lap requests (request_lap_data,
// request_driver_laps, request_lap_delta), read from any reader: the engine's
// for the file playing, or a second reader for the file it is compared with
// (the second-file comparison). Each is the JSON a paired phone receives as
// the reply's "data", or "" when the lap or driver is unknown.

// One lap's requested channels. forCharts: the request draws no map, so a V6
// recording's lap of its recorded player (driverIndex -1) is read straight
// from its columns, with no positions.
std::string phoneLapDataJson(const TnrdReader& reader, int lapNum,
                             const std::vector<std::string>& channels,
                             bool forCharts, int driverIndex);

// One driver's lap catalogue for a phone's lap picker.
std::string phoneDriverLapsJson(const TnrdReader& reader, int driverIndex);

// The lap delta of two laps already read, each possibly from another recording.
std::string phoneLapDeltaJson(const AnalysisLapProgress& current,
                              const AnalysisLapProgress& comparison, bool sectorDelta);

// The recording's laps (its recorded player's), its span and its session type,
// as one file of a merged lap timeline (buildMergedLapTimeline).
TimelineFile timelineFileOf(const TnrdReader& reader);

} // namespace tnrp
