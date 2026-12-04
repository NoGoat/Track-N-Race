#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <glaze/glaze.hpp>

#include "tnrp/rows.h"
#include "tnrp/control_rows.h"
#include "tnrp/TeamColors.h"
#include "tnrp/StrategyRaceHistory.h"

namespace tnrp {

// Strategy is a derived cold-row family. It is deliberately not recorded: the
// processor rebuilds it from the normalized rows in live and playback paths.
inline constexpr uint8_t kStrategyRowType = 15;
inline constexpr uint32_t kStrategyRowBit = 1u << kStrategyRowType;
inline constexpr uint32_t kStrategyDependencyMask =
    (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6) |
    (1u << 7) | (1u << 8) | (1u << 9) | (1u << 10);

// total_ms is the whole stop: in-lap loss + out-lap loss + stationary time.
struct PitLoss {
    double inlap_ms{10125.0};
    double outlap_ms{12375.0};
    double total_ms{25000.0};
    bool estimated{}; // true when the track is not in the catalog
    double stationary_ms() const { return std::max(0.0, total_ms - inlap_ms - outlap_ms); }
};

PitLoss pitLossForTrack(int trackId);

struct StrategyLapTarget {
    int lap_num{};
    double required_ms{};
    double actual_ms{};
    double delta_lap_ms{};
    double delta_stint_ms{};
    double delta_total_ms{};
    bool has_actual{};
};

struct StrategyStint {
    std::string compound_name;
    int actual_compound{};
    int visual_compound{};
    int stint_number{};
    int start_lap{};
    int end_lap{};
    int expected_laps{};
    int actual_laps{};
    bool is_last{};
    std::vector<StrategyLapTarget> rows;
};

struct StrategyPlan {
    int stops{};
    std::string mode; // "defensive" | "attacking"
    int target_idx{-1};
    std::string target_name;
    std::string reason;
    double confidence{};
    bool legal{true};
    std::string legality_reason;
    bool requires_compound_change{};
    std::vector<StrategyStint> stints;
};

struct StrategyCall {
    std::string kind; // "cover" | "undercut" | "overcut"
    int target_idx{-1};
    std::string target_name;
    double gap_ms{};
    std::optional<int> crossover_laps;
    std::string reason;
    int detected_lap{};
};

struct StrategyRival {
    int idx{-1};
    std::string name;
    std::string direction; // "ahead" | "behind"
    int position{};
    int result_status{};
    double gap_ms{};
    bool retired{};
    double threat_score{};
    double pace_ms{};
    double pace_delta_ms{};
    double closing_ms_per_lap{};
    int tyre_age_laps{};
    int actual_compound{};
    int visual_compound{};
    int last_pit_lap{-1};
    std::string pit_reaction;
};

struct StrategyPosition {
    int idx{-1};
    std::string name;
    std::string livery_color;
    std::string role; // "ahead" | "player" | "behind"
    int position{};
    int pit_status{};
    int num_pit_stops{};
    double gap_ms{};
    int gap_trend{}; // -1 unknown, 0 opening, 1 closing
    bool immediate{};
};

struct StrategyWearWarning {
    std::string text;
    std::string severity; // danger | warning | caution
    int priority{};
};

struct StrategyFactor {
    std::string code;
    std::string text;
    double impact_ms{};
};

struct StrategyNeutralisation {
    std::string kind; // "safety_car" | "virtual_safety_car"
    std::string recommendation; // "box" | "stay_out"
    std::string reason; // stable machine-readable reason
    double normal_pit_loss_ms{};
    double effective_pit_loss_ms{};
    double queue_loss_ms{};
    double recoverable_time_ms{};
    double net_time_ms{};
    double box_now_cost_ms{};
    double box_later_cost_ms{};
    double box_now_advantage_ms{};
    int box_later_lap{};
    int current_position{};
    int projected_box_position{};
    int projected_stay_position{};
    int projected_later_box_position{};
    int positions_lost{};
    int rivals_boxing{};
    int decision_lap{};
    double confidence{};
    double data_age_s{};
    std::string position_basis; // deployment gaps
    std::optional<int> laps_to_recover;
    std::vector<StrategyFactor> factors;
};

struct StrategyWeatherDecision {
    std::string recommendation; // stay_dry | stay_wet | prepare_intermediates | prepare_wets | prepare_slicks
    std::string target_compound;
    int forecast_weather{};
    int rain_percentage{};
    int crossover_lap{};
    int minutes_until_change{};
    double confidence{};
    std::string reason;
    // Game lap delta vs the fitted set, and wear, of the least-worn available
    // set for the target conditions (negative = faster).
    std::optional<int> lap_delta_ms;
    std::optional<int> set_wear;
};

struct StrategyDecisionRecord {
    std::string event; // lap_plan | neutralisation
    int lap_num{};
    float session_time{};
    std::string recommendation;
    std::string reason;
    int target_idx{-1};
    std::string target_name;
    int start_position{};
    int projected_position{};
    int start_num_pit_stops{};
    std::optional<int> actual_position;
    std::optional<bool> followed;
    std::optional<bool> successful;
};

struct StrategySnapshotRow {
    std::string type{"strategy"};
    float session_time{};
    std::string state{"waiting"}; // non_race | waiting | ready
    int lap_num{};
    int total_laps{};
    int current_actual_compound{};
    int current_visual_compound{};
    int current_tyre_age_laps{};
    std::string current_compound_name;
    double average_wear{};
    double wear_per_lap{};
    std::string limiting_corner;
    double limiting_wear{};
    double limiting_wear_per_lap{};
    int cliff_lap{};
    int laps_until_cliff{};
    bool is_monaco{};
    double confidence{};
    double data_age_s{};
    std::vector<StrategyFactor> explanation;
    StrategyPlan conservative;
    StrategyPlan aggressive;
    std::optional<StrategyCall> call;
    std::optional<StrategyNeutralisation> neutralisation;
    std::optional<StrategyWeatherDecision> weather_strategy;
    std::vector<StrategyDecisionRecord> decision_history;
    std::vector<StrategyRival> rivals;
    std::vector<StrategyPosition> positions;
    double wear_fl{};
    double wear_fr{};
    double wear_rl{};
    double wear_rr{};
    std::vector<StrategyWearWarning> wear_warnings;
    // Green-flag pit loss in use: the track's catalogue value corrected by
    // the clean stops seen this session (pit_loss_samples of them).
    double pit_loss_ms{};
    int pit_loss_samples{};
    bool red_flag{};
};

// Stateful reducer over normalized cold rows. snapshot() is deterministic and
// contains the complete renderer model; no strategy arithmetic belongs in a UI.
class StrategyProcessor {
public:
    struct MemoryStats {
        size_t retainedBytes{};
        size_t cachedInputCapacityBytes{};
        size_t containerCapacityBytes{};
        size_t stringCapacityBytes{};
        size_t lapTimeEntries{};
        size_t rivalEntries{};
        size_t rivalRecentLapEntries{};
        size_t wearHistoryEntries{};
        size_t frozenNeutralCarEntries{};
        size_t decisionHistoryEntries{};
        size_t conservativePastEntries{};
        size_t aggressivePastEntries{};
        size_t requiredLapEntries{};
        size_t displayLapEntries{};
        size_t displayHistoryBytes{};
    };

    explicit StrategyProcessor(uint16_t format = 2025);
    void setFormat(uint16_t format);
    void setTeamColorOverrides(TeamColorOverrides overrides);
    void setMinimumStops(int stops);
    void reset();
    void ingest(const LapRow& row);
    void ingest(const SessionRow& row);
    void ingest(const StatusRow& row);
    void ingest(const DamageRow& row);
    void ingest(const TimingRow& row);
    void ingest(const ParticipantsRow& row);
    void ingest(const TyreSetsRow& row);
    void ingest(const AllStatusRow& row);
    void ingest(const RaceEventRow& row);
    void ingestJson(std::string_view json);
    StrategySnapshotRow snapshot();
    std::string snapshotJson();
    MemoryStats memoryStats() const;
    const StrategyRaceHistory& displayHistory() const { return raceHistory_; }

private:
    struct RivalLapSample {
        int lap{};
        int lap_ms{};
        double relative_gap_ms{};
        int position{};
        int tyre_age_laps{-1};
    };

    struct RivalExperience {
        int observed_lap{-1};
        int tyre_age_laps{-1};
        int tyre_compound{};
        int visual_compound{};
        int num_pit_stops{};
        int pit_status{};
        int last_pit_lap{-1};
        // Live flags describe the lap in progress, so latch them per lap and
        // judge a completed lap by what was seen while it was being driven.
        int tainted_lap{-1};
        // A pit visit that began with an unserved drive-through/stop-go.
        bool penalty_visit{};
        // Gap to the player (+ = behind) when the car entered the pits for
        // its latest strategic stop; the gap after it includes the pit loss.
        std::optional<double> pit_entry_gap_ms;
        // Latched per lap, like tainted_lap: the lap touched the pit lane,
        // or was driven under a Safety Car, VSC or red flag.
        int pit_touched_lap{-1};
        int neutral_lap{-1};
        // The stop in progress, for measuring pit loss: the laps that touched
        // the pit lane, against the car's clean pace before it.
        double stop_sum_ms{};
        int stop_laps{};
        double stop_ref_ms{};
        bool stop_clean{};
        // Tyre type (slick/inter/wet) going into the stop. A stop onto another
        // type is a change of conditions: its out-lap is not on the pace the
        // in-lap reference was taken at, so it is no pit-loss sample.
        int stop_entry_category{-1};
        // A clean stop waiting for its first clean lap after: the in-lap is
        // priced at the pace before the stop, the out-lap at the pace after,
        // so the new tyres' gain (which the plans count from the set deltas)
        // is not also taken off the pit loss.
        double pending_stop_sum_ms{};
        int pending_stop_laps{};
        double pending_stop_ref_ms{};
        int pending_stop_lap{-1};
        std::vector<RivalLapSample> recent_laps;
    };

    struct WearSample {
        int lap{};
        int actual_compound{};
        double fl{}, fr{}, rl{}, rr{};
    };

    // Per lap, the game's lap delta of the best unfitted set of each tyre
    // category (slick, inter, wet) against the fitted set. How fast that
    // delta falls is the earliest sign of a crossover: a drying track shows
    // in the slick delta a lap or two before slicks are actually faster.
    struct ConditionSample {
        int lap{};
        int fitted_category{};
        std::array<std::optional<int>, 3> best_delta_ms{};
    };

    struct NeutralCarState {
        int idx{-1};
        int position{};
        int lap_num{};
        double gap_ms{};
        int pit_status{};
        int num_pit_stops{};
        int result_status{};
    };

    // When the forecast first wants another tyre type, as a session time.
    // Forecast offsets are coarse buckets counted from "now", so a change
    // recomputed from each packet slides later until the bucket steps down.
    // The earliest bound seen for an unchanged forecast is kept instead.
    struct ForecastAnchor {
        int category{-1};
        int offset_min{};
        float change_time{};
    };
    // A set's lap delta against the outgoing tyres, kept across a stop.
    struct PreStopDelta {
        int idx{-1};
        int actual_compound{};
        int lap_delta_ms{};
    };

    int playerIndex() const;
    float latestInputTime() const;
    PitLoss calibratedPitLoss() const;
    void startRedFlag();
    const WeatherSample* forecastChange(const std::vector<WeatherSample>& forecast,
                                        bool likelyOnly) const;
    void updateForecastAnchor(ForecastAnchor& anchor, const WeatherSample* sample) const;
    int forecastLapFor(const ForecastAnchor& anchor, const WeatherSample& sample,
                       double lapDuration, float now) const;
    void refreshRivals();
    bool isRivalThreatCandidate(int idx, bool ahead) const;
    double rivalPaceMs(int idx) const;
    double playerPaceMs() const;
    double rivalThreatScore(int idx, bool ahead) const;
    void rememberPaceLap(int lap, int milliseconds);
    void completeLap(int nextLap, int milliseconds);
    void observeStint(bool changed = false);
    // commit=false leaves the reducer untouched, so snapshot() cadence (panel
    // visibility, publish throttling, seek checkpoints) never changes results.
    // Decision state is committed only at deterministic input transitions.
    StrategySnapshotRow makeSnapshot(bool includeHistory, bool commit);
    void commitDecisions();

    uint16_t format_{2025};
    TeamColorOverrides teamColorOverrides_;
    int minimumStops_{};
    std::optional<LapRow> lap_;
    std::optional<SessionRow> session_;
    std::optional<StatusRow> status_;
    std::optional<DamageRow> damage_;
    std::optional<TimingRow> timing_;
    std::optional<ParticipantsRow> participants_;
    std::optional<TyreSetsRow> tyreSets_;
    std::optional<AllStatusRow> allStatus_;
    // Only recent clean samples belong to the pace model. The race table has
    // its own compact, unfiltered archive and is never used to estimate pace.
    std::map<int, int> lapTimes_;
    StrategyRaceHistory raceHistory_;
    int completedStops_{};
    int currentStintStart_{0};
    int rivalAhead_{-1};
    int rivalBehind_{-1};
    std::map<int, RivalExperience> rivalExperience_;
    std::set<int> retiredCars_;
    std::set<int> usedDryVisualCompounds_;
    // Intermediates or wets fitted at any point of the race: the
    // two-dry-compound rule is then waived for the rest of it.
    bool usedWetTyres_{};
    std::vector<WearSample> wearHistory_;
    int lastWearLap_{-1};
    std::vector<ConditionSample> conditionHistory_;
    int neutralisationStartLap_{};
    float neutralisationStartTime_{};
    std::vector<NeutralCarState> frozenNeutralCars_;
    std::string neutralisationRecommendation_;
    std::vector<StrategyDecisionRecord> decisionHistory_;
    // Reference gaps for the trend: the gap when the trend last changed, to the
    // same car. Gradual closing accumulates instead of being lost per row.
    double previousAheadGap_{};
    double previousBehindGap_{};
    int aheadGapIdx_{-1};
    int behindGapIdx_{-1};
    bool haveAheadGap_{false};
    bool haveBehindGap_{false};
    int playerTaintedLap_{-1};
    // First lap of the player's current tyre stint for the pace model.
    int paceStintStartLap_{};
    // Pace on the outgoing tyres and the game's set deltas against them,
    // captured at a tyre change: until the new stint has a clean lap its pace
    // is that pace plus the fitted set's delta, not the old tyres' laps.
    double preStopPaceMs_{};
    std::vector<PreStopDelta> preStopDeltas_;
    ForecastAnchor forecastCardAnchor_;
    ForecastAnchor forecastPlanAnchor_;
    // Pit losses measured from clean green-flag stops this session.
    std::vector<double> pitLossSamples_;
    // The player's latest lap driven, in part or whole, under SC/VSC/red flag.
    int neutralisedLap_{-1};
    // Red flag: from the flag until the player leaves the pit lane again.
    bool redFlag_{};
    bool redFlagSawPits_{};
    int redFlagLap_{};
    // First stop of each plan (defend, attack) as last committed, so a
    // one-lap wobble in the tyre estimates does not move the stop.
    std::array<int,2> heldFirstStop_{};
    // Whether Attack's optional extra stop was in the last committed plan.
    // That stop is marginal by construction, so it is added and dropped
    // with a margin either side rather than flipping on small changes.
    bool heldAttackExtraStop_{};
    // Set while completeLap() captures the outgoing lap's targets: that pass
    // still has the old lap number with the new lap's inputs, so it reads the
    // held stops but must not move them.
    bool capturingLap_{};
    int aheadTrend_{-1};
    int behindTrend_{-1};
    struct StintProgress {
        int start_lap{};
        int actual_compound{};
        int visual_compound{};
        std::array<int, 2> expected_laps{};
    };
    // One shared race-progress summary for both plans, updated on input even
    // with no display subscriber. Checkpoints only copy these small intervals.
    std::vector<StintProgress> stints_;
};

} // namespace tnrp

template <> struct glz::meta<tnrp::StrategyLapTarget> {
    using T = tnrp::StrategyLapTarget;
    static constexpr auto value = glz::object("lap_num",&T::lap_num,"required_ms",&T::required_ms,"actual_ms",&T::actual_ms,"delta_lap_ms",&T::delta_lap_ms,"delta_stint_ms",&T::delta_stint_ms,"delta_total_ms",&T::delta_total_ms,"has_actual",&T::has_actual);
};
template <> struct glz::meta<tnrp::StrategyStint> {
    using T = tnrp::StrategyStint;
    static constexpr auto value = glz::object("compound_name",&T::compound_name,"actual_compound",&T::actual_compound,"visual_compound",&T::visual_compound,"stint_number",&T::stint_number,"start_lap",&T::start_lap,"end_lap",&T::end_lap,"expected_laps",&T::expected_laps,"actual_laps",&T::actual_laps,"is_last",&T::is_last,"rows",&T::rows);
};
template <> struct glz::meta<tnrp::StrategyPlan> { using T=tnrp::StrategyPlan; static constexpr auto value=glz::object("stops",&T::stops,"mode",&T::mode,"target_idx",&T::target_idx,"target_name",&T::target_name,"reason",&T::reason,"confidence",&T::confidence,"legal",&T::legal,"legality_reason",&T::legality_reason,"requires_compound_change",&T::requires_compound_change,"stints",&T::stints); };
template <> struct glz::meta<tnrp::StrategyCall> { using T=tnrp::StrategyCall; static constexpr auto value=glz::object("kind",&T::kind,"target_idx",&T::target_idx,"target_name",&T::target_name,"gap_ms",&T::gap_ms,"crossover_laps",&T::crossover_laps,"reason",&T::reason,"detected_lap",&T::detected_lap); };
template <> struct glz::meta<tnrp::StrategyRival> { using T=tnrp::StrategyRival; static constexpr auto value=glz::object("idx",&T::idx,"name",&T::name,"direction",&T::direction,"position",&T::position,"result_status",&T::result_status,"gap_ms",&T::gap_ms,"retired",&T::retired,"threat_score",&T::threat_score,"pace_ms",&T::pace_ms,"pace_delta_ms",&T::pace_delta_ms,"closing_ms_per_lap",&T::closing_ms_per_lap,"tyre_age_laps",&T::tyre_age_laps,"actual_compound",&T::actual_compound,"visual_compound",&T::visual_compound,"last_pit_lap",&T::last_pit_lap,"pit_reaction",&T::pit_reaction); };
template <> struct glz::meta<tnrp::StrategyPosition> { using T=tnrp::StrategyPosition; static constexpr auto value=glz::object("idx",&T::idx,"name",&T::name,"livery_color",&T::livery_color,"role",&T::role,"position",&T::position,"pit_status",&T::pit_status,"num_pit_stops",&T::num_pit_stops,"gap_ms",&T::gap_ms,"gap_trend",&T::gap_trend,"immediate",&T::immediate); };
template <> struct glz::meta<tnrp::StrategyWearWarning> { using T=tnrp::StrategyWearWarning; static constexpr auto value=glz::object("text",&T::text,"severity",&T::severity,"priority",&T::priority); };
template <> struct glz::meta<tnrp::StrategyFactor> { using T=tnrp::StrategyFactor; static constexpr auto value=glz::object("code",&T::code,"text",&T::text,"impact_ms",&T::impact_ms); };
template <> struct glz::meta<tnrp::StrategyNeutralisation> {
    using T=tnrp::StrategyNeutralisation;
    static constexpr auto value=glz::object("kind",&T::kind,"recommendation",&T::recommendation,"reason",&T::reason,"normal_pit_loss_ms",&T::normal_pit_loss_ms,"effective_pit_loss_ms",&T::effective_pit_loss_ms,"queue_loss_ms",&T::queue_loss_ms,"recoverable_time_ms",&T::recoverable_time_ms,"net_time_ms",&T::net_time_ms,"box_now_cost_ms",&T::box_now_cost_ms,"box_later_cost_ms",&T::box_later_cost_ms,"box_now_advantage_ms",&T::box_now_advantage_ms,"box_later_lap",&T::box_later_lap,"current_position",&T::current_position,"projected_box_position",&T::projected_box_position,"projected_stay_position",&T::projected_stay_position,"projected_later_box_position",&T::projected_later_box_position,"positions_lost",&T::positions_lost,"rivals_boxing",&T::rivals_boxing,"decision_lap",&T::decision_lap,"confidence",&T::confidence,"data_age_s",&T::data_age_s,"position_basis",&T::position_basis,"laps_to_recover",&T::laps_to_recover,"factors",&T::factors);
};
template <> struct glz::meta<tnrp::StrategyWeatherDecision> { using T=tnrp::StrategyWeatherDecision; static constexpr auto value=glz::object("recommendation",&T::recommendation,"target_compound",&T::target_compound,"forecast_weather",&T::forecast_weather,"rain_percentage",&T::rain_percentage,"crossover_lap",&T::crossover_lap,"minutes_until_change",&T::minutes_until_change,"confidence",&T::confidence,"reason",&T::reason,"lap_delta_ms",&T::lap_delta_ms,"set_wear",&T::set_wear); };
template <> struct glz::meta<tnrp::StrategyDecisionRecord> { using T=tnrp::StrategyDecisionRecord; static constexpr auto value=glz::object("event",&T::event,"lap_num",&T::lap_num,"session_time",&T::session_time,"recommendation",&T::recommendation,"reason",&T::reason,"target_idx",&T::target_idx,"target_name",&T::target_name,"start_position",&T::start_position,"projected_position",&T::projected_position,"start_num_pit_stops",&T::start_num_pit_stops,"actual_position",&T::actual_position,"followed",&T::followed,"successful",&T::successful); };
template <> struct glz::meta<tnrp::StrategySnapshotRow> {
    using T=tnrp::StrategySnapshotRow;
    static constexpr auto value=glz::object("type",&T::type,"session_time",&T::session_time,"state",&T::state,"lap_num",&T::lap_num,"total_laps",&T::total_laps,"current_actual_compound",&T::current_actual_compound,"current_visual_compound",&T::current_visual_compound,"current_tyre_age_laps",&T::current_tyre_age_laps,"current_compound_name",&T::current_compound_name,"average_wear",&T::average_wear,"wear_per_lap",&T::wear_per_lap,"limiting_corner",&T::limiting_corner,"limiting_wear",&T::limiting_wear,"limiting_wear_per_lap",&T::limiting_wear_per_lap,"cliff_lap",&T::cliff_lap,"laps_until_cliff",&T::laps_until_cliff,"is_monaco",&T::is_monaco,"confidence",&T::confidence,"data_age_s",&T::data_age_s,"explanation",&T::explanation,"conservative",&T::conservative,"aggressive",&T::aggressive,"call",&T::call,"neutralisation",&T::neutralisation,"weather_strategy",&T::weather_strategy,"decision_history",&T::decision_history,"rivals",&T::rivals,"positions",&T::positions,"wear_fl",&T::wear_fl,"wear_fr",&T::wear_fr,"wear_rl",&T::wear_rl,"wear_rr",&T::wear_rr,"wear_warnings",&T::wear_warnings,"pit_loss_ms",&T::pit_loss_ms,"pit_loss_samples",&T::pit_loss_samples,"red_flag",&T::red_flag);
};
