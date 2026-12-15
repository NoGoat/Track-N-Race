#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <limits>
#include <vector>

#include "tnrp/control_rows.h"

namespace tnrp {

// A lap's distance/elapsed-time curve, the one every frontend's distance axis,
// lap delta and Analysis calculation reads a lap through.
//
// points[0] is the lap's origin: where the timed lap begins, at elapsed 0. The
// rest are the lap's own rows, in order, with session time and lap distance
// never decreasing and each distance appearing once (its first arrival).
// Rows before the timed lap begins are left out: an out-lap whose timer was
// still showing, or the run-up from a restart grid box behind the line.
struct LapProgressMap {
    std::vector<LapProgressPoint> points;
    float maxSessionTime{};
    float maxDistance{};
    // A map needs two points to interpolate across.
    bool usable() const { return points.size() >= 2; }
};

// Builds a lap's map from its rows as they arrive (the live lap), or all at
// once (a recorded lap). A build from scratch and any sequence of appends of
// the same rows give the same map.
class LapProgressBuilder {
public:
    // Starts a lap window, dropping every row fed before.
    void reset(float startSessionTime,
               float endSessionTime = std::numeric_limits<float>::infinity());
    // Feeds rows in session-time order; rows outside the window are ignored.
    // True when the map changed.
    bool append(const LapProgressPoint* rows, size_t count);
    bool append(const LapProgressPoint& row) { return append(&row, 1); }
    const LapProgressMap& map() const { return map_; }
    float startSessionTime() const { return start_; }
    float endSessionTime() const { return end_; }
    // Changes whenever the map is rebuilt rather than extended. Between two
    // equal generations the map only grew at its end or replaced its last
    // point, so a mirror of it can sync from its last point on.
    unsigned generation() const { return generation_; }

private:
    void rebuild();
    bool ingest(const LapProgressPoint& row);

    float start_{0.0f};
    float end_{std::numeric_limits<float>::infinity()};
    // The window's rows with a finite distance, kept so a later timed-lap cut
    // or origin can rebuild the map.
    std::vector<LapProgressPoint> rows_;
    size_t first_{0};          // index in rows_ where the timed lap's rows begin
    float timedStart_{0.0f};
    float originRaw_{std::numeric_limits<float>::infinity()};
    float origin_{0.0f};
    bool scanned_{false};      // the last row scanned for a cut, if any:
    int scanElapsedMs_{0};
    float scanDistance_{0.0f};
    float lastTime_{0.0f};
    float lastDistance_{0.0f};
    LapProgressMap map_;
    unsigned generation_{0};
};

// The map of a complete set of rows.
LapProgressMap buildLapProgressMap(const std::vector<LapProgressPoint>& rows,
                                   float startSessionTime,
                                   float endSessionTime = std::numeric_limits<float>::infinity());

// A map as it travels in lap payloads (PlaybackLapDataRow::progressMap and the
// live lap headers); empty arrays when the map is not usable.
LapProgressMapRow lapProgressMapRow(const LapProgressMap& map);

// A lap payload as JSON, with its map (progressMap) built from its lapProgress
// rows. Every reader writes its lap payloads through this.
std::string writeLapDataJson(PlaybackLapDataRow& lap);

} // namespace tnrp
