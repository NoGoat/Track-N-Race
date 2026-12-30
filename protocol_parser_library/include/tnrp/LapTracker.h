#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "tnrp/rows.h"

namespace tnrp {

// One lap as LapTracker knows it.
struct TrackedLap {
    int lapNum{};
    float startSessionTime{};
    float endSessionTime = -1.0f;   // -1 while the lap runs
    int lapTimeMs{};                // 0 while it runs, or when the game gave no time
    bool valid = true;              // no row of the lap had lap_invalid
    bool fromStart{};               // the lap was seen from the line
};

// The followed driver's lap position and the lap facts every frontend shows,
// computed once from that driver's lap and status rows (live), so the hosts
// only display them.
//
// - Timed sessions (session types 1-14) count flying laps only: a row with
//   driver_status other than 1 ends tracking and drops the lap in progress.
//   A lap completed on the row that already reports the in-lap is kept.
// - Lap times are the game's last_lap_ms, given to the lap just completed when
//   lap_num rises by one; a jump of more laps leaves the lap without a time.
// - The fastest lap is the quickest valid lap with a time.
// - Sector ends are learned once per session from the first lap that crosses
//   them after starting in sector 1 on the track.
// - The stint starts with the first tyre sample and again on a compound
//   change, falling tyre age, or age jumping by more than one lap within 30 s.
// - The live delta compares the lap in progress, by distance, with the
//   fastest lap.
class LapTracker {
public:
    struct Delta {
        int referenceLap{};
        double lapSeconds{};
        std::array<std::optional<double>, 3> sectorSeconds{};
    };

    // A new session: every lap, split and stint is forgotten.
    void reset();
    // Session types 1-14 apply the flying-lap rule.
    void setSessionType(int sessionType);
    // Closes the fastest lap's distance curve at the line.
    void setTrackLength(float metres);

    // Each returns whether the lap state (stateJson) changed.
    bool onLap(const LapRow& row);
    // Tyre and fuel values the row lacks are empty.
    bool onStatus(float sessionTime, std::optional<int> tyreCompound,
                  std::optional<int> visualCompound, std::optional<int> tyreAgeLaps,
                  std::optional<double> fuelKg);
    // A flashback (or the session clock going back) to `target`: everything
    // after it is forgotten and the lap holding it runs again.
    bool rewind(float target);
    // Session time of the newest row seen, -1 before the first.
    float latestTime() const { return latestTime_; }

    // The lap in progress, or null between laps and outside flying laps.
    const TrackedLap* currentLap() const;
    // Completed laps, then the lap in progress.
    std::vector<TrackedLap> laps() const;
    // Null when no valid lap has a time.
    const TrackedLap* fastestLap() const;
    // Track distance where sector `index` (1 or 2) ends.
    std::optional<float> sectorEnd(int index) const;
    std::optional<float> stintStart() const;
    // Highest fuel seen plus 1 kg (the fuel charts' upper bound).
    std::optional<double> fuelUpperLimit() const;
    // The lap in progress against the fastest lap, after the last lap row.
    const std::optional<Delta>& delta() const { return delta_; }

    // {"type":"lap_state",...}: the whole state, sent when it changes.
    std::string stateJson(float sessionTime) const;
    // {"type":"live_delta",...}: the delta after each lap row.
    std::string deltaJson(float sessionTime) const;

private:
    struct SplitChange {
        float time;
        int s1Ms;
        int s2Ms;
    };
    struct Lap {
        TrackedLap info;
        // The lap's progress, rising in both: elapsed ms and distance (m).
        std::vector<float> elapsedMs;
        std::vector<float> distance;
        int s1Ms{};
        int s2Ms{};
        std::vector<SplitChange> splits;
        std::optional<float> invalidSince;
        bool sawSectorOne{};   // a row in sector 1 (sector field 0) on the track
    };
    struct TyreSample {
        float time{};
        int compound{};
        int visual{};
        int age{};
    };

    Lap* current();
    const Lap* current() const;
    void beginLap(const LapRow& row, float start);
    void finishLap(Lap& lap, int lapTimeMs, float end);
    void recomputeFastest();
    void learnSectorEnds(Lap& lap, const LapRow& row, bool& changed);
    void updateDelta(const Lap& lap, const LapRow& row);
    std::optional<float> elapsedAt(const Lap& lap, float distance) const;
    std::optional<float> distanceAt(const Lap& lap, float elapsedMs) const;

    std::vector<Lap> laps_;
    bool running_{};            // laps_.back() is the lap in progress
    int fastest_ = -1;          // index into laps_
    int sessionType_{};
    float trackLength_{};
    float latestTime_ = -1.0f;
    std::array<std::optional<float>, 2> sectorEnds_{};
    std::optional<TyreSample> lastTyres_;
    std::vector<float> stintStarts_;
    std::vector<std::pair<float, double>> fuelPeaks_;   // time, highest fuel by then
    std::optional<Delta> delta_;
};

// stateJson() and deltaJson() as typed rows, for the C++ hosts.
struct LapStateLap {
    int lap{};
    float start{};
    std::optional<float> end;       // empty while the lap runs
    std::optional<int> time_ms;     // empty without a time
    bool valid = true;
    bool from_start{};
};

struct LapStateRow {
    std::string type{"lap_state"};
    float session_time{};
    bool tracking{};
    std::optional<int> lap_num;
    std::optional<float> lap_start;
    std::vector<LapStateLap> laps;   // completed laps, then the one running
    std::optional<int> fastest_lap;
    std::optional<int> fastest_ms;
    std::array<std::optional<float>, 2> sector_ends{};
    std::optional<float> stint_start;
    std::optional<double> fuel_upper_limit;
};

struct LiveDeltaRow {
    std::string type{"live_delta"};
    float session_time{};
    bool available{};
    std::optional<int> lap_num;
    std::optional<int> reference_lap;
    std::optional<double> delta_s;
    std::array<std::optional<double>, 3> sectors_s{};
};

}  // namespace tnrp

template <>
struct glz::meta<tnrp::LapStateLap> {
    using T = tnrp::LapStateLap;
    static constexpr auto value = glz::object(
        "lap", &T::lap, "start", &T::start, "end", &T::end, "time_ms", &T::time_ms,
        "valid", &T::valid, "from_start", &T::from_start);
};

template <>
struct glz::meta<tnrp::LapStateRow> {
    using T = tnrp::LapStateRow;
    static constexpr auto value = glz::object(
        "type", &T::type, "session_time", &T::session_time, "tracking", &T::tracking,
        "lap_num", &T::lap_num, "lap_start", &T::lap_start, "laps", &T::laps,
        "fastest_lap", &T::fastest_lap, "fastest_ms", &T::fastest_ms,
        "sector_ends", &T::sector_ends, "stint_start", &T::stint_start,
        "fuel_upper_limit", &T::fuel_upper_limit);
};

template <>
struct glz::meta<tnrp::LiveDeltaRow> {
    using T = tnrp::LiveDeltaRow;
    static constexpr auto value = glz::object(
        "type", &T::type, "session_time", &T::session_time, "available", &T::available,
        "lap_num", &T::lap_num, "reference_lap", &T::reference_lap, "delta_s", &T::delta_s,
        "sectors_s", &T::sectors_s);
};
