#include "tnrp/PhoneRecording.h"

#include "tnrp/LapDelta.h"
#include "tnrp/LapProgress.h"
#include "tnrp/PairServer.h"
#include "tnrp/control_rows.h"
#include "PairLapData.h"

namespace tnrp {

std::string phoneLapDataJson(const TnrdReader& reader, int lapNum,
                             const std::vector<std::string>& channels,
                             bool forCharts, int driverIndex) {
    // The column path reads the recorded player's laps only.
    if (forCharts && driverIndex < 0) {
        std::string columns = reader.phoneChartLapJson(lapNum, channels);
        if (!columns.empty()) return columns;
    }
    const std::string lapData = reader.getLapDataMessage(lapNum, pairLapDataRowMask(channels), driverIndex);
    return pairLapDataJson(lapData, channels);
}

std::string phoneDriverLapsJson(const TnrdReader& reader, int driverIndex) {
    return pairPhoneDriverLaps(reader.lapBlocksMessage(), driverIndex);
}

std::string phoneLapDeltaJson(const AnalysisLapProgress& current,
                              const AnalysisLapProgress& comparison, bool sectorDelta) {
    std::string response = writeJson(calculateLapDelta(current, comparison, sectorDelta));
    if (response.empty() || response.back() != '}') return std::string{};
    response.pop_back();
    response += ",\"currentStartSessionTime\":" + std::to_string(current.startSessionTime) +
        ",\"currentEndSessionTime\":" + std::to_string(current.endSessionTime) +
        ",\"currentProgress\":" + writeJson(current.points) +
        ",\"currentProgressMap\":" + writeJson(lapProgressMapRow(
            buildLapProgressMap(current.points, current.startSessionTime, current.endSessionTime))) + "}";
    return response;
}

TimelineFile timelineFileOf(const TnrdReader& reader) {
    TimelineFile file;
    PlaybackLapBlocksRow catalog;
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(catalog, reader.lapBlocksMessage())) return file;
    for (const LapBlockMeta& block : catalog.blocks)
        if (block.lapNum >= 1 && block.endSessionTime > block.startSessionTime)
            file.laps.push_back({block.lapNum, block.startSessionTime, block.endSessionTime});
    const float start = reader.startTime();
    const float end = reader.totalTime();
    if (end > start) {
        file.recording_start = start;
        file.recording_end = end;
    }
    if (reader.sessionType() > 0) file.session_type = reader.sessionType();
    return file;
}

} // namespace tnrp
