#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <glaze/glaze.hpp>

#include "tnrp/CardColors.h"

// Typed structs for the lower-frequency / control / playback rows that used to be
// built with nlohmann::json. Serialise with glaze, mirroring tnrp/rows.h.
//
// Member names map 1:1 to JSON keys via glaze reflection (no glz::meta needed),
// except ProtocolStatusRow whose "override" key can't be a bare member name.
//
// Nullable fields are std::optional<>. glaze's default skip_null_members=true
// OMITS empty optionals — which is what race_event wants (per-code keys). Rows
// that must emit explicit `null` (protocol_status / protocol_warning /
// playback_loaded) are written with writeJsonNullable() below.

namespace tnrp {

// ── write helpers ──────────────────────────────────────────────────────────

template <class T>
inline void writeJson(const T& v, std::string& buf) {
    buf.clear();
    (void)glz::write_json(v, buf);
}

template <class T>
inline std::string writeJson(const T& v) {
    std::string buf;
    (void)glz::write_json(v, buf);
    return buf;
}

// Emits empty optionals as explicit JSON null instead of omitting the key.
template <class T>
inline std::string writeJsonNullable(const T& v) {
    std::string buf;
    (void)glz::write<glz::opts{.skip_null_members = false}>(v, buf);
    return buf;
}

// ── session (≤2 Hz) ────────────────────────────────────────────────────────

struct MarshalZone {
    double zone_start{};
    int    flag{};
};

struct WeatherSample {
    int time_offset{};
    int weather{};
    int rain_percentage{};
    // The session this sample forecasts (m_sessionType); absent in older
    // recordings.
    std::optional<int> session_type;
};

struct SessionRow {
    std::string type{"session"};
    std::string ts;
    std::optional<uint64_t> session_uid; // header identity; absent in older recordings
    int weather{};
    int track_temp{};
    int air_temp{};
    int track_length_m{};
    int track_id{};
    std::optional<int> formula; // F1 formula/game mode; absent in older recordings
    int session_type{};
    int total_laps{};
    int session_time_left{};
    int session_duration{};
    int pit_speed_limit{};
    int pit_stop_window_ideal_lap{};
    int pit_stop_window_latest_lap{};
    int pit_stop_rejoin_position{};
    int num_marshal_zones{};
    std::vector<MarshalZone>   marshal_zones;
    std::vector<WeatherSample> weather_forecast_samples;
    int safety_car_status{};
    int forecast_accuracy{};
    int ai_difficulty{};
    int64_t time_of_day{};
    int num_safety_car_periods{};
    int num_virtual_sc_periods{};
    int num_red_flag_periods{};
    // 2026 active-aero (SLM) track status: 0 = Full, 1 = Partial, -1 = n/a
    // (F1 24/25). Selects which SLM zone set the map draws (dry vs wet).
    int active_aero_track_status{-1};
};

// The packet carries forecasts for several sessions (e.g. qualifying and the
// race), each a block of samples starting again at offset 0. Returns the
// block for the session being driven: matched by session_type when samples
// carry it, otherwise (older recordings) the first block.
inline std::vector<WeatherSample> currentSessionForecast(const SessionRow& session) {
    std::vector<WeatherSample> out;
    const auto& samples = session.weather_forecast_samples;
    for (const WeatherSample& sample : samples)
        if (sample.session_type && *sample.session_type == session.session_type)
            out.push_back(sample);
    if (!out.empty()) return out;
    for (size_t i = 0; i < samples.size(); ++i) {
        if (i > 0 && samples[i].time_offset <= samples[i - 1].time_offset) break;
        out.push_back(samples[i]);
    }
    return out;
}

// ── participants (rare) ────────────────────────────────────────────────────

struct Driver {
    int         idx{};
    std::string name;
    int         team_id{};
    int         race_number{};
    bool        ai{};
    std::string livery_color;
    // Game-provided color, before presets/overrides. Older recordings omit it;
    // their stored livery_color is retained as the best available source.
    std::optional<std::string> source_livery_color;
    std::optional<int> your_telemetry; // V6: 0 restricted, 1 public; absent in older files
};

struct ParticipantsRow {
    std::string         type{"participants"};
    int                 num_active_cars{};
    int                 player_idx{-1};
    std::vector<Driver> drivers;
};

// ── tyre_sets (rare) ───────────────────────────────────────────────────────

struct TyreSet {
    int  idx{};
    int  actual_compound{};
    int  visual_compound{};
    int  wear{};
    bool available{};
    int  recommended_session{};
    int  life_span{};
    int  usable_life{};
    int  lap_delta_ms{};
    bool fitted{};
    // Wear gained per lap since the set was first seen this session, set by
    // the parser. Laps are the drop in life_span, which the game decrements
    // once per lap driven on the set. Absent until that has happened.
    std::optional<double> avg_wear_per_lap;
};

struct TyreSetsRow {
    std::string          type{"tyre_sets"};
    std::string          ts;
    float                session_time{};
    int                  car_idx{-1};
    std::vector<TyreSet> sets;
    int                  fitted_idx{};
};

// ── session_history / fastest_lap (rare) ───────────────────────────────────

struct SessionHistoryLap {
    int lap_num{};
    int lap_time_ms{};
    int s1_ms{};
    int s2_ms{};
    int s3_ms{};
    bool lap_valid{};
    bool s1_valid{};
    bool s2_valid{};
    bool s3_valid{};
};

struct SessionHistoryTyreStint {
    int end_lap{};
    int actual_compound{};
    int visual_compound{};
};

struct SessionHistoryFastestRow {
    std::string type{"session_history_fastest"};
    std::string ts;
    int         car_idx{};
    int64_t     best_lap_time_ms{};
    std::optional<int> latest_lap_num;
    std::optional<int> latest_lap_time_ms;
    std::vector<SessionHistoryLap> laps;
    std::vector<SessionHistoryTyreStint> tyre_stints;
};

// ── driver_lap_history (on request) ────────────────────────────────────────
// One car's completed laps, answering a UI request: live from the car's latest
// session history, in playback up to the cursor.

struct DriverLapHistoryRow {
    std::string type{"driver_lap_history"};
    int car_idx{-1};
    std::optional<int> best_lap_num;
    std::vector<SessionHistoryLap> laps;
    // First lap of the tyre stint in use, from Session History (0 = unknown).
    // In playback this is the stint in use at the cursor.
    int stint_start_lap{};
    // Fastest valid sector times across every car (0 = none yet).
    int overall_best_s1_ms{};
    int overall_best_s2_ms{};
    int overall_best_s3_ms{};
};

struct FastestLapRow {
    std::string type{"fastest_lap"};
    std::string ts;
    int         car_idx{};
    float       lap_time_s{};
};

// ── race_event (rare) — optionals omitted per code (default skip_null_members) ─

struct RaceEventRow {
    std::string         type{"race_event"};
    std::string         ts;
    float               session_time{};
    std::string         code;
    std::optional<int>   car_idx;
    std::optional<float> lap_time_s;
    std::optional<int>   safety_car_type;
    std::optional<int>   event_type;
    std::optional<int>   penalty_type;
    std::optional<int>   infringement_type;
    std::optional<int>   penalty_time_s;
    std::optional<uint32_t> flashback_frame_identifier;
    std::optional<float> flashback_session_time;
};

// ── protocol_status / protocol_warning (control) — emit explicit null ───────

struct Capabilities {
    std::optional<int> gameYear;
    bool hasBlisters{};
    bool hasLiveryColors{};
    bool hasLapPositions{};
    bool hasMguh{};
};

struct ProtocolStatusRow {
    std::string        type{"protocol_status"};
    std::optional<int> detected_format;
    std::optional<int> active_format;
    // UI/catalog format after applying the 2026 Formula gate. The parser still
    // routes packets using active_format.
    std::optional<int> presentation_format;
    // Raw PacketSessionData::m_formula value when known.
    std::optional<int> formula;
    // Car Telemetry 2 m_2026Regulations (one car decides for the session) when known.
    std::optional<bool> regulations_2026;
    std::string        override_;   // mapped to "override" below
    Capabilities       capabilities;
    // Library-owned i18n label catalog for the active format (see tnrp/Labels.h).
    // The renderer caches this and resolves every UI label through it, so labels
    // re-theme live when the format changes.
    std::map<std::string, std::string> labels;
    // Library-owned declarative card-colour spec (format-independent; see
    // tnrp/CardColors.h). Shipped here so the renderer shares one colour model.
    std::map<std::string, ColorSpec> cardColors;
    // Overtaking-aid mode for the active format: "drs" (F1 24/25) or "slm"
    // (F1 26). Selects the track-map overlay (see tnrp/AeroMode.h).
    std::string aero_mode;
    // Top of the RPM chart axis: 16000, 20000 or 24000 (see tnrp/RpmAxis.h).
    int rpm_axis_max{16000};
};

struct ProtocolWarningRow {
    std::string        type{"protocol_warning"};
    std::optional<int> detected_format;
    std::optional<int> forced_format;
};

// Emitted by the asynchronous recording disk thread when a .tnrd stream cannot
// be opened, written, flushed, finalized, or repaired after a flashback. Hosts
// must surface this independently of recording intent: logging can remain
// enabled even though no usable output stream exists.
struct RecordingErrorRow {
    std::string type{"recording_error"};
    std::string operation;
    std::string message;
    std::string path;
};

// Emitted by the recording disk thread when a recording's files are finished.
// A path is empty when that file was not written. With `ask`, the user's
// recording scope for this session category is Ask: both files were written
// and the host asks which to keep, deleting the other (or neither). Like
// recording_error, hosts intercept it before row parsing. Not emitted at
// engine shutdown, where both files are simply kept.
struct RecordingFinishedRow {
    std::string type{"recording_finished"};
    std::string reason;        // send, session_change, disabled, playback, reset, closed
    bool        ask{};
    std::string category;      // practice, qualifying, race, time_trial, unknown
    int         session_type{};
    std::string session_name;
    std::string track_name;
    std::string all_path;
    std::string driver_path;
    // Files the RecordingDiscard rule deleted; their path above is empty.
    std::vector<std::string> discarded_paths;
};

// ── TNRD file header (writer emits, reader parses) ─────────────────────────

struct HeaderRow {
    std::string magic;
    std::optional<std::string> compression;  // V2–V5: "zstd"; omitted by V1
    int         protocol{};
    int         track_id{};
    std::string track_name;
    std::optional<int> track_length_m;         // V3; omitted by V1/V2
    std::optional<int> formula;                // V5; omitted by V1–V4
    // V6, from Car Telemetry 2 m_2026Regulations. Learned after the stream opens,
    // so it is stored in the metadata written when the file is finished; absent
    // in older and recovered recordings, which fall back to `formula`.
    std::optional<bool> regulations_2026;
    int         session_type{};
    std::string session_name;
    int64_t     start_time{};
};

// ── playback control messages (Engine) ────────────────────────────────────

struct PlaybackLoadedRow {
    std::string              type{"playback_loaded"};
    bool                     ok{};
    std::optional<HeaderRow> header;   // null on failure → writeJsonNullable
};

struct PlaybackSeekFlushRow {
    std::string type{"playback_seek_flush"};
    float       currentLapStart{};
    int         lapNum{};
};

struct PlaybackStateRow {
    std::string type{"playback_state"};
    bool        playing{};
    float       current_time{};
    float       total_time{};
    float       speed{};
    // Absolute session_time of the recording's first row. current_time is
    // relative to it; consumers needing the absolute cursor add the two.
    float       start_time{};
    // Lap-synced playback (Engine::playerSetMergedTimeline): the merged
    // clock. Absent otherwise.
    std::optional<double> merged_time;
};

struct TypeOnlyRow {
    std::string type;
};

// ── playback payloads built by TnrdReader (raw rows embedded verbatim) ─────

// Slim per-lap chart points for the renderer's Speed/RPM/ERS comparison view.
// Only populated when the reader runs with binary playback enabled (the
// Electron path); empty arrays otherwise — additive for JSON-only consumers.
struct SlimTelemetryPoint {
    std::string type{"telemetry"};
    float       session_time{};
    int         speed_kph{};
    int         rpm{};
};

struct SlimStatusPoint {
    std::string type{"status"};
    float       session_time{};
    double      ers_pct{};
    int         tyre_compound{};
    int         visual_compound{};
};

struct LapBlockMeta {
    int   lapNum{};
    float startSessionTime{};
    float endSessionTime{};
    std::vector<SlimTelemetryPoint> telemetry;
    std::vector<SlimStatusPoint>    statusHistory;
    // Constructed from the complete lap-data stream during the initial file
    // scan. Zero means the recording did not contain enough distance data.
    float sector1EndDistanceM{};
    float sector2EndDistanceM{};
};

// V3-only player progress samples. current_lap_ms and lap_distance_m originate
// in the same menu-rate Lap Data packet, so interpolating between these points
// yields elapsed time at a common physical position around the circuit.
struct LapProgressPoint {
    float session_time{};
    int   current_lap_ms{};
    float lap_distance_m{};
    int   sector{};
    int   s1_ms{};
    int   s2_ms{};
};

// Compact player-only world position used by Analyze's lap map. The source
// positions row contains every car; keeping only player_idx avoids multiplying
// the already sizeable per-lap payload by the full grid.
struct PlayerPositionPoint {
    float  session_time{};
    double x{};
    double z{};
};

struct LapMeta {
    int lapNum{};
    int lapTimeMs{};
};

struct AnalysisDriverLapCatalog {
    int                       driverIndex{-1};
    std::string               driverName;
    bool                      isPlayer{};
    // The car's identity for driver pickers (-1 = not recorded), and whether
    // only its public telemetry was recorded by the end of the session.
    int                       raceNumber{-1};
    int                       teamId{-1};
    bool                      restricted{};
    std::vector<LapBlockMeta> blocks;
    std::vector<LapMeta>      laps;
    int                       fastestLapNum{};
};

struct PlaybackLapBlocksRow {
    std::string                type{"playback_lap_blocks"};
    std::vector<LapBlockMeta>  blocks;
    int                        fastestLapNum{};
    double                     initialFuelKg{-1.0};
    std::vector<glz::raw_json> events;
    std::vector<LapMeta>       laps;
    std::string                tnrdVersion;
    // TNRD_V6 writer revision (0 = TNRD_V6, 1 = TNRD_V6.1); 0 for other versions.
    int                        tnrdRevision{};
    bool                       deltaAvailable{};
    bool                       lapDistanceAvailable{};
    int                        trackLengthM{};
    int                        playbackDriverIndex{-1};
    std::vector<AnalysisDriverLapCatalog> analysisDrivers;
};

// Emitted for the driver whose rows playback is projecting: on load, on every
// driver change, and whenever the setting changes under a moving cursor. Paired
// clients cannot derive this from the row stream, because restricted data is an
// absence of chunks rather than a value, so the desktop states it outright and
// caches it for re-request.
struct DriverRestrictionRow {
    std::string type{"driver_restriction"};
    int         driverIndex{-1};
    // True when that driver's private telemetry is not readable at the cursor.
    bool        restricted{};
    // False until a Participants update supplied the setting. An unknown
    // setting is not the same as a public one and must not be shown as either.
    bool        known{};
};

// A lap's map (tnrp/LapProgress.h) in a lap payload, one entry per point:
// session time, elapsed lap time (ms) and lap distance (m). Point 0 is the
// lap's origin.
struct LapProgressMapRow {
    std::vector<float> t;
    std::vector<int>   elapsedMs;
    std::vector<float> distance;
};

struct PlaybackLapDataRow {
    std::string                type{"playback_lap_data"};
    int                        lapNum{};
    float                      startSessionTime{};
    float                      endSessionTime{};
    std::vector<glz::raw_json> telemetry;
    std::vector<glz::raw_json> statusHistory;
    std::vector<glz::raw_json> motionHistory;
    std::vector<glz::raw_json> motionExHistory;
    std::vector<glz::raw_json> damageHistory;
    // Original all-driver families, requested by their existing row-type bits.
    std::vector<glz::raw_json> timingHistory;
    std::vector<glz::raw_json> allStatusHistory;
    std::vector<glz::raw_json> positionsHistory;
    std::vector<glz::raw_json> participantsHistory;
    std::vector<LapProgressPoint> lapProgress;
    // Written by writeLapDataJson from lapProgress; absent when the lap has
    // no usable map.
    std::optional<LapProgressMapRow> progressMap;
    std::vector<PlayerPositionPoint> playerPositions;
    uint32_t                   rowTypeMask{};
};

} // namespace tnrp

// ProtocolStatusRow needs an explicit mapping because the JSON key "override"
// cannot be a bare C++ member name.
template <>
struct glz::meta<tnrp::ProtocolStatusRow> {
    using T = tnrp::ProtocolStatusRow;
    static constexpr auto value = glz::object(
        "type",            &T::type,
        "detected_format", &T::detected_format,
        "active_format",   &T::active_format,
        "presentation_format", &T::presentation_format,
        "formula",         &T::formula,
        "regulations_2026", &T::regulations_2026,
        "override",        &T::override_,
        "capabilities",    &T::capabilities,
        "labels",          &T::labels,
        "cardColors",      &T::cardColors,
        "aero_mode",       &T::aero_mode,
        "rpm_axis_max",    &T::rpm_axis_max
    );
};
