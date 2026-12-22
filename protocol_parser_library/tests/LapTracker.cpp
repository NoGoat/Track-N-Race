#include "tnrp/LapTracker.h"

#include <cassert>
#include <cmath>
#include <string>

using namespace tnrp;

namespace {

constexpr float kTrack = 1000.0f;

bool near(double a, double b) { return std::fabs(a - b) < 1e-3; }

LapRow lapRow(float time, int lap, int currentMs, float distance, int sector = 0, int s1 = 0,
              int s2 = 0, int lastMs = 0, bool invalid = false, int status = -1) {
    LapRow row;
    row.session_time = time;
    row.lap_num = lap;
    row.current_lap_ms = currentMs;
    row.lap_distance_m = distance;
    row.sector = sector;
    row.s1_ms = s1;
    row.s2_ms = s2;
    row.last_lap_ms = lastMs;
    row.lap_invalid = invalid;
    row.driver_status = status;
    return row;
}

// One lap at constant speed, a row every 100 m from the line to 900 m. Sectors
// end at 300 m and 600 m. The first row carries the previous lap's time.
float drive(LapTracker& tracker, int lap, float start, float speed, int previousMs,
            int status = -1, bool invalid = false) {
    const int sectorMs = static_cast<int>(300.0f / speed * 1000.0f);
    for (int d = 0; d < 1000; d += 100) {
        const float elapsed = static_cast<float>(d) / speed;
        const int sector = d < 300 ? 0 : d < 600 ? 1 : 2;
        tracker.onLap(lapRow(start + elapsed, lap, static_cast<int>(elapsed * 1000.0f),
                             static_cast<float>(d), sector, sector >= 1 ? sectorMs : 0,
                             sector >= 2 ? sectorMs : 0, d == 0 ? previousMs : 0,
                             invalid && d == 500, status));
    }
    return start + kTrack / speed;
}

}  // namespace

int main() {
    // ── Race: lap times, validity, fastest, sector ends, delta ───────────────
    {
        LapTracker t;
        t.setSessionType(15);
        t.setTrackLength(kTrack);
        const float end1 = drive(t, 1, 0.0f, 10.0f, 0);
        assert(t.currentLap() && t.currentLap()->lapNum == 1 && t.currentLap()->fromStart);
        assert(!t.fastestLap() && !t.delta());
        assert(t.sectorEnd(1) && near(*t.sectorEnd(1), 300.0) && t.sectorEnd(2) && near(*t.sectorEnd(2), 600.0));

        const float end2 = drive(t, 2, end1, 8.0f, 100000, -1, true);
        assert(t.fastestLap() && t.fastestLap()->lapNum == 1 && t.fastestLap()->lapTimeMs == 100000);
        assert(near(t.laps()[0].endSessionTime, 100.0));
        // Lap 2 at 900 m: 112.5 s against lap 1's 90 s; 7.5 s lost in each sector.
        assert(t.delta() && t.delta()->referenceLap == 1 && near(t.delta()->lapSeconds, 22.5));
        assert(near(*t.delta()->sectorSeconds[0], 7.5) && near(*t.delta()->sectorSeconds[1], 7.5) &&
               near(*t.delta()->sectorSeconds[2], 7.5));

        // An invalid lap is never the fastest, however quick.
        const float end3 = drive(t, 3, end2, 12.5f, 125000);
        assert(t.laps()[1].lapTimeMs == 125000 && !t.laps()[1].valid);
        assert(t.fastestLap()->lapNum == 1);
        t.onLap(lapRow(end3, 4, 0, 0.0f, 0, 0, 0, 80000));
        assert(t.fastestLap()->lapNum == 3 && t.fastestLap()->lapTimeMs == 80000);

        // Older snapshots are ignored.
        assert(!t.onLap(lapRow(end3 + 1.0f, 3, 90000, 950.0f)));
        assert(t.currentLap()->lapNum == 4);

        // Flashback into lap 2: later laps go, lap 2 runs again, fastest is lap 1.
        assert(t.rewind(150.0f));
        assert(t.laps().size() == 2 && t.currentLap() && t.currentLap()->lapNum == 2);
        assert(t.currentLap()->lapTimeMs == 0 && t.currentLap()->endSessionTime < 0.0f);
        assert(t.fastestLap()->lapNum == 1 && !t.delta());

        const std::string json = t.stateJson(150.0f);
        assert(json.rfind("{\"type\":\"lap_state\",\"session_time\":150,\"tracking\":true,\"lap_num\":2,", 0) == 0);
        assert(json.find("\"fastest_lap\":1,\"fastest_ms\":100000") != std::string::npos);
        assert(json.find("\"sector_ends\":[300,600]") != std::string::npos);

        t.reset();
        assert(t.laps().empty() && !t.fastestLap() && !t.sectorEnd(1) && !t.currentLap());
    }

    // ── No time cap: a valid 400 s lap is the fastest ───────────────────────
    {
        LapTracker t;
        t.setSessionType(15);
        const float end = drive(t, 1, 0.0f, 2.5f, 0);
        t.onLap(lapRow(end, 2, 0, 0.0f, 0, 0, 0, 400000));
        assert(t.fastestLap() && t.fastestLap()->lapTimeMs == 400000);
    }

    // ── Timed session: flying laps only, the in-lap row keeps the lap ────────
    {
        LapTracker t;
        t.setSessionType(5);
        const float outEnd = drive(t, 1, 0.0f, 10.0f, 0, 3);
        assert(!t.currentLap() && t.laps().empty());
        drive(t, 2, outEnd, 10.0f, 0, 1);
        assert(t.currentLap() && t.currentLap()->lapNum == 2 && t.currentLap()->fromStart);
        assert(t.onLap(lapRow(200.0f, 3, 0, 0.0f, 0, 0, 0, 100000, false, 2)));
        assert(!t.currentLap() && t.laps().size() == 1 && t.laps()[0].lapTimeMs == 100000);
        assert(t.fastestLap()->lapNum == 2);

        // A flying lap abandoned part way is dropped.
        t.onLap(lapRow(400.0f, 5, 0, 0.0f, 0, 0, 0, 0, false, 1));
        assert(t.currentLap() && t.currentLap()->lapNum == 5);
        assert(t.onLap(lapRow(420.0f, 5, 20000, 200.0f, 0, 0, 0, 0, false, 2)));
        assert(!t.currentLap() && t.laps().size() == 1);
    }

    // ── A stale timer on the first row of a lap is corrected ─────────────────
    {
        LapTracker t;
        t.setSessionType(15);
        drive(t, 1, 0.0f, 10.0f, 0);
        t.onLap(lapRow(100.0f, 2, 99900, 0.0f, 0, 0, 0, 100000));
        assert(t.onLap(lapRow(100.5f, 2, 500, 5.0f)));
        assert(near(t.currentLap()->startSessionTime, 100.0) && t.currentLap()->fromStart);
        assert(near(t.laps()[0].endSessionTime, 100.0));
    }

    // ── Stint start and fuel limit, also after a flashback ───────────────────
    {
        LapTracker t;
        assert(t.onStatus(0.0f, 16, 16, 0, 50.0));
        assert(*t.stintStart() == 0.0f && near(*t.fuelUpperLimit(), 51.0));
        assert(!t.onStatus(10.0f, 16, 16, 1, 49.0));
        assert(t.onStatus(20.0f, 16, 16, 3, 48.0) && *t.stintStart() == 20.0f);
        assert(t.onStatus(30.0f, 17, 17, 0, 60.0) && *t.stintStart() == 30.0f);
        assert(near(*t.fuelUpperLimit(), 61.0));
        t.rewind(25.0f);
        assert(*t.stintStart() == 20.0f && near(*t.fuelUpperLimit(), 51.0));
        assert(!t.onStatus(26.0f, 16, 16, 3, 47.0) && *t.stintStart() == 20.0f);
        // Missing tyre values leave the stint alone.
        assert(!t.onStatus(27.0f, std::nullopt, std::nullopt, std::nullopt, std::nullopt));
    }

    // ── Delta JSON ───────────────────────────────────────────────────────────
    {
        LapTracker t;
        t.setSessionType(15);
        t.setTrackLength(kTrack);
        assert(t.deltaJson(1.0f) == "{\"type\":\"live_delta\",\"session_time\":1,\"available\":false}");
        const float end1 = drive(t, 1, 0.0f, 10.0f, 0);
        t.onLap(lapRow(end1, 2, 0, 0.0f, 0, 0, 0, 100000));
        t.onLap(lapRow(end1 + 12.5f, 2, 12500, 100.0f));
        assert(t.deltaJson(112.5f) ==
               "{\"type\":\"live_delta\",\"session_time\":112.5,\"available\":true,\"lap_num\":2,"
               "\"reference_lap\":1,\"delta_s\":2.5,\"sectors_s\":[2.5,null,null]}");
    }
    return 0;
}
