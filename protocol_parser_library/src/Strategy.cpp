#include "tnrp/Strategy.h"

#include "tnrp/AnyRow.h"
#include "tnrp/Labels.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>

namespace tnrp {

PitLoss pitLossForTrack(int id) {
    // Canonical strategy catalog, migrated from the duplicated UI map assets.
    // Bahrain, Spain, Belgium, Singapore, Austin, Interlagos, Austria and
    // Baku are measured from recorded races: the median green-flag dry stop
    // of the field, in-lap priced at the pace before it and out-lap at the
    // pace after. The game's losses differ from real-world ones by up to 5 s.
    static const std::map<int, PitLoss> values = {
        {0,{8550,10450,21500}}, {2,{7750,9480,19730}}, {3,{9330,11410,23500}},
        {4,{9540,11660,23900}}, {5,{7380,9020,18900}}, {6,{8550,10450,21500}},
        {7,{9450,11550,23500}}, {9,{9000,11000,22500}}, {10,{6740,8250,17100}},
        {11,{8550,10450,21500}}, {12,{11530,14110,28700}}, {13,{7940,9710,20150}},
        {14,{9900,12100,24500}}, {15,{7220,8820,18200}}, {16,{7700,9410,19400}},
        {17,{7160,8750,17800}}, {19,{7200,8800,18500}}, {20,{6830,8360,17500}},
        {26,{9000,11000,22500}}, {27,{11250,13750,27500}}, {29,{10350,12650,25500}},
        {30,{9000,11000,22500}}, {31,{7650,9350,19500}}, {32,{10800,13200,26500}},
        {39,{9450,11550,23500}}, {40,{9450,11550,23500}}, {41,{9000,11000,22500}},
    };
    auto it = values.find(id);
    if (it != values.end()) return it->second;
    PitLoss fallback;
    fallback.estimated = true;
    return fallback;
}

namespace {

struct RawStint {
    std::string name;
    int actual{}, visual{}, lapCount{}, startLap{}, pitLap{-1}, setIdx{-1};
    bool last{};
};
struct RawPlan {
    int stops{};
    bool legal{true};
    std::string legalityReason;
    bool requiresCompoundChange{};
    std::vector<RawStint> stints;
};

std::string tyreName(uint16_t format, int actual) {
    if (actual <= 0) return "—";
    return labelsFor(format).get("tyre.actual." + std::to_string(actual));
}

std::string driverName(const std::optional<ParticipantsRow>& p, int idx) {
    if (p) for (const auto& d : p->drivers) if (d.idx == idx) {
        std::string n = d.name;
        const size_t at = n.find_last_of(" \t");
        if (at != std::string::npos) n = n.substr(at + 1);
        std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c){ return (char)std::toupper(c); });
        return n;
    }
    return "Car " + std::to_string(idx);
}

std::string liveryColor(const std::optional<ParticipantsRow>& p, int idx) {
    if (p) for (const auto& d : p->drivers) if (d.idx == idx) return d.livery_color;
    return {};
}

bool dryVisual(int compound) { return compound == 16 || compound == 17 || compound == 18; }
bool wetActual(int compound) { return compound == 7 || compound == 8; }

// Tyre categories in increasing wetness. Weather codes: 0-2 dry,
// 3 light rain, 4 heavy rain, 5 storm.
constexpr int kSlick = 0, kInter = 1, kFullWet = 2;
int tyreCategory(int actual) { return actual == 8 ? kFullWet : actual == 7 ? kInter : kSlick; }
int weatherCategory(int weather) { return weather >= 4 ? kFullWet : weather == 3 ? kInter : kSlick; }
const char* categoryCompound(int category) {
    return category == kFullWet ? "wet" : category == kInter ? "intermediate" : "slick";
}

int tyreLife(const TyreSet& set) {
    if (set.life_span > 0) return set.life_span;
    return std::max(0, set.usable_life);
}

// Laps a set can run past its life: the game's life is its estimate of
// useful laps, not a hard limit, and a few laps over cost far less than the
// pit loss of another stop.
int lifeTolerance(const TyreSet& set) { return std::max(3, tyreLife(set) * 15 / 100); }

// Fills the race from `pit` to `total` with sets from `pool`, preferred first.
// The stint before `pit` must already end there. Whenever a set can last the
// rest of the race it is taken, the most preferred such set, so no stop is
// spent on a final stint of a few laps.
void appendStints(uint16_t format, RawPlan& out, int pit, int total,
                  const std::vector<TyreSet>& pool) {
    int remaining = total - pit;
    std::vector<bool> used(pool.size());
    while (remaining > 0) {
        int pick = -1;
        for (size_t i = 0; i < pool.size() && pick < 0; ++i)
            if (!used[i] && tyreLife(pool[i]) > 0 &&
                tyreLife(pool[i]) + lifeTolerance(pool[i]) >= remaining) pick = (int)i;
        for (size_t i = 0; i < pool.size() && pick < 0; ++i)
            if (!used[i] && tyreLife(pool[i]) > 0) pick = (int)i;
        if (pick < 0) break;
        used[pick] = true;
        const auto& set = pool[pick];
        int len = std::min(tyreLife(set), remaining);
        if (remaining - len <= lifeTolerance(set)) len = remaining;
        const int next = pit + len;
        const bool last = next >= total;
        out.stints.push_back({tyreName(format,set.actual_compound),set.actual_compound,
                              set.visual_compound,len,pit,last?-1:next,set.idx,last});
        remaining -= len; pit = next;
    }
    if (remaining > 0 && !out.stints.empty()) {
        auto& last = out.stints.back();
        last.lapCount += remaining; last.pitLap = -1; last.last = true;
        out.legal = false;
        out.legalityReason = "insufficient_tyre_life";
    }
    out.stops = std::max(0, (int)out.stints.size() - 1);
}

RawPlan buildPlan(uint16_t format, int lap, int total, int firstPit,
                  int curActual, int curVisual, const std::vector<TyreSet>& pool,
                  int wearLimitLap, int tolerance = 3, bool stopOwed = false) {
    RawPlan out;
    int clamped = std::min(firstPit, total);
    // Tyres that reach their cliff with a few laps left are run to the flag:
    // a stop for those laps costs a whole pit loss. Required stops are added
    // afterwards by enforceMinimumStops. Laps past the game's life are cheap;
    // laps past the wear limit are not, so the flag must come before it.
    // The fitted set gets the same allowance past its life as a planned one.
    // While a stop is still owed (required stops, the compound rule) the
    // wear limit does not decide it: that stop is placed afterwards and
    // relieves the tyres either way. Letting the limit decide made the plan
    // jump between a stop for the last laps and one mid-stint as the wear
    // estimate moved by a lap.
    if (total - clamped <= std::max(3, tolerance) && (stopOwed || total <= wearLimitLap)) clamped = total;
    out.stints.push_back({tyreName(format,curActual),curActual,curVisual,
                          std::max(0,clamped-lap),lap,clamped>=total?-1:clamped,-1,clamped>=total});
    if (clamped >= total) return out;
    appendStints(format, out, clamped, total, pool);
    return out;
}

// Splits the longest stint with another set. A required stop (minimum stops,
// the compound rule) accepts stints of `minLaps` = 2; an optional one asks for
// more, as a stop that leaves two or three laps on a set gains nothing.
RawPlan forceExtra(uint16_t format, RawPlan in, const std::vector<TyreSet>& pool,
                   std::optional<int> requiredDifferentVisual = std::nullopt,
                   bool includeCurrentStint = false, int minLaps = 2,
                   int currentOrigin = -1) {
    if (in.stints.empty()) return in;
    size_t longest = includeCurrentStint ? 0 : (in.stints.size() > 1 ? 1 : 0);
    for (size_t i=longest+1;i<in.stints.size();++i) if (in.stints[i].lapCount>in.stints[longest].lapCount) longest=i;
    RawStint target=in.stints[longest]; if(target.lapCount<std::max(4,minLaps*2)||pool.empty()) return in;
    const int end=target.last?target.startLap+target.lapCount:
        (target.pitLap>=0?target.pitLap:target.startLap+target.lapCount);
    std::set<int> used; for(const auto& s:in.stints) if (s.setIdx >= 0) used.insert(s.setIdx);
    const TyreSet* next=nullptr;
    for(const auto& s:pool) {
        if (used.count(s.idx) || tyreLife(s) <= 0) continue;
        if (requiredDifferentVisual && s.visual_compound == *requiredDifferentVisual) continue;
        next=&s; break;
    }
    if(!next && !requiredDifferentVisual)
        for(const auto& s:pool) if(!used.count(s.idx)&&tyreLife(s)>0){next=&s;break;}
    if(!next) {
        in.legal=false;
        in.legalityReason=requiredDifferentVisual?"no_second_dry_compound":"no_unused_physical_set";
        return in;
    }
    // Halfway through the stint, for two stints of equal length. The stint
    // on the car is halved from when its tyres went on, not from now: from
    // now, the stop slid half a lap later with every lap driven.
    int middle=target.startLap+target.lapCount/2;
    if(longest==0&&includeCurrentStint&&currentOrigin>=0&&currentOrigin<target.startLap)
        middle=currentOrigin+(end-currentOrigin)/2;
    const int split=std::max(target.startLap+minLaps,std::max(middle,end-tyreLife(*next)));
    if(split>end-minLaps){
        // Only a required stop that cannot fit makes the plan illegal.
        if(minLaps<=2){in.legal=false;in.legalityReason="insufficient_extra_set_life";}
        return in;
    }
    RawStint a=target; a.lapCount=split-target.startLap; a.pitLap=split; a.last=false;
    RawStint b{tyreName(format,next->actual_compound),next->actual_compound,next->visual_compound,
               end-split,split,target.pitLap,next->idx,target.last};
    in.stints.erase(in.stints.begin()+(ptrdiff_t)longest);
    in.stints.insert(in.stints.begin()+(ptrdiff_t)longest,b);
    in.stints.insert(in.stints.begin()+(ptrdiff_t)longest,a);
    ++in.stops; return in;
}

void enforceDryCompoundRule(uint16_t format, RawPlan& plan,
                            const std::vector<TyreSet>& pool,
                            const std::set<int>& alreadyUsed) {
    std::set<int> visuals = alreadyUsed;
    for (const auto& stint : plan.stints) if (dryVisual(stint.visual)) visuals.insert(stint.visual);
    if (visuals.size() >= 2) return;
    plan.requiresCompoundChange = true;
    int current = visuals.empty() ? 0 : *visuals.begin();
    // Cheapest first: run a planned stint on the other compound, latest stint
    // first, if a set of it lasts that stint (a few laps over its life, as
    // anywhere else). Only when none does is a stop added for it.
    std::set<int> taken;
    for (const auto& stint : plan.stints) if (stint.setIdx >= 0) taken.insert(stint.setIdx);
    for (size_t i = plan.stints.size(); i-- > 1;) {
        auto& stint = plan.stints[i];
        const TyreSet* swap = nullptr;
        for (const auto& set : pool) {
            if (taken.count(set.idx) || !dryVisual(set.visual_compound) || set.visual_compound == current) continue;
            if (tyreLife(set) + lifeTolerance(set) < stint.lapCount) continue;
            if (!swap || tyreLife(set) > tyreLife(*swap)) swap = &set;
        }
        if (!swap) continue;
        stint.name = tyreName(format, swap->actual_compound);
        stint.actual = swap->actual_compound;
        stint.visual = swap->visual_compound;
        stint.setIdx = swap->idx;
        return;
    }
    plan = forceExtra(format, std::move(plan), pool, current);
    visuals = alreadyUsed;
    for (const auto& stint : plan.stints) if (dryVisual(stint.visual)) visuals.insert(stint.visual);
    if (visuals.size() < 2) {
        plan.legal = false;
        plan.legalityReason = "no_second_dry_compound";
    }
}

void enforceMinimumStops(uint16_t format, RawPlan& plan,
                         const std::vector<TyreSet>& pool, int minimumStops,
                         int currentOrigin = -1) {
    while (plan.stops < minimumStops) {
        const int previousStops = plan.stops;
        plan = forceExtra(format, std::move(plan), pool, std::nullopt, true, 2, currentOrigin);
        if (plan.stops == previousStops) break;
    }
}

const TimingCar* findCar(const TimingRow& t, int idx) {
    for (const auto& c:t.cars) if(c.idx==idx) return &c; return nullptr;
}
const TimingCar* atPosition(const TimingRow& t, int pos) {
    for(const auto& c:t.cars) if(c.result_status==2&&c.position==pos) return &c; return nullptr;
}

bool validRaceLapMs(int lapMs) {
    return lapMs > 0 && lapMs < 600000;
}

// Relative gaps are signed (+ = rival behind). Closing is only meaningful
// while the running order is unchanged; a pass flips the sign.
double closingMs(double previous, double latest) {
    if ((previous < 0.0) != (latest < 0.0)) return 0.0;
    return std::abs(previous) - std::abs(latest);
}

// Partial rows are applied onto existing state; absent keys keep their value.
constexpr glz::opts kPatch{.null_terminated = false, .error_on_unknown_keys = false};

// Pit status alone cannot tell a strategic stop from serving a penalty.
bool penaltyPending(const TimingCar& car) {
    return car.num_dt_pens > 0 || car.num_sg_pens > 0;
}

double medianLapMs(const std::vector<int>& laps) {
    if (laps.empty()) return 0.0;
    std::vector<int> sorted = laps;
    std::sort(sorted.begin(), sorted.end());
    const size_t middle = sorted.size() / 2;
    if (sorted.size() % 2 != 0) return sorted[middle];
    return (sorted[middle - 1] + sorted[middle]) / 2.0;
}

double robustWeightedPace(std::vector<std::pair<int,int>> laps, int currentLap) {
    if (laps.empty()) return 0.0;
    // Two newest laps both outside the outlier band on the same side are a
    // change of conditions (rain arriving, a drying track), not two outliers:
    // the older laps no longer describe the pace, so only those two count.
    if (laps.size() >= 3) {
        std::vector<int> older;
        for (size_t i = 0; i + 2 < laps.size(); ++i) older.push_back(laps[i].second);
        const double reference = medianLapMs(older);
        const auto side = [&](int ms) { return ms > reference * 1.04 ? 1 : ms < reference * .94 ? -1 : 0; };
        const int previous = side(laps[laps.size() - 2].second);
        if (previous != 0 && previous == side(laps.back().second))
            laps.erase(laps.begin(), laps.end() - 2);
    }
    std::vector<int> values;
    values.reserve(laps.size());
    for (const auto& lap : laps) values.push_back(lap.second);
    const double median = medianLapMs(values);
    // Very fast/slow laps are normally invalid laps, traffic or pit transitions.
    const auto inBand = [&](int ms) {
        return validRaceLapMs(ms) && (laps.size() < 3 || (ms >= median * .94 && ms <= median * 1.04));
    };
    // Older laps are carried to the current lap along the stint's own trend:
    // fuel burn makes laps faster, tyre wear slower, and which wins depends
    // on the track and compound. The trend is the median slope between pairs
    // of clean laps, pulled toward a prior while there are few of them, and
    // bounded so one odd lap cannot swing it. Across recorded races wear wins:
    // clean laps in a stint get slower by 0.13 s a lap on average, so the
    // prior is a little under that rather than a fuel-only gain.
    constexpr double kTrendPriorMsPerLap = 80.0;
    double slope = kTrendPriorMsPerLap;
    {
        std::vector<std::pair<int,int>> clean;
        for (const auto& lap : laps) if (inBand(lap.second)) clean.push_back(lap);
        if (clean.size() >= 4 && clean.back().first - clean.front().first >= 3) {
            std::vector<double> slopes;
            for (size_t i = 0; i < clean.size(); ++i)
                for (size_t j = i + 1; j < clean.size(); ++j)
                    if (clean[j].first != clean[i].first)
                        slopes.push_back(double(clean[j].second - clean[i].second) /
                                         (clean[j].first - clean[i].first));
            if (!slopes.empty()) {
                std::nth_element(slopes.begin(), slopes.begin() + slopes.size() / 2, slopes.end());
                const double observed = slopes[slopes.size() / 2];
                const double n = (double)clean.size();
                slope = std::clamp((observed * n + kTrendPriorMsPerLap * 8.0) / (n + 8.0), -150.0, 400.0);
            }
        }
    }
    double weighted = 0.0, weights = 0.0;
    int accepted = 0;
    for (auto it = laps.rbegin(); it != laps.rend(); ++it) {
        if (!inBand(it->second)) continue;
        const double weight = std::pow(.62, accepted++);
        const double normalized = it->second + std::max(0, currentLap - it->first) * slope;
        weighted += normalized * weight;
        weights += weight;
        if (accepted == 5) break;
    }
    return weights > 0.0 ? weighted / weights : median;
}

} // namespace

StrategyProcessor::StrategyProcessor(uint16_t format):format_(format){}
void StrategyProcessor::setFormat(uint16_t f){ if(f>=2024) format_=f; }
void StrategyProcessor::setTeamColorOverrides(TeamColorOverrides overrides){
    teamColorOverrides_=sanitizeTeamColorOverrides(overrides);
    if(participants_)for(auto&driver:participants_->drivers)
        applyTeamColorToDriver(driver,format_,teamColorOverrides_);
}
void StrategyProcessor::setMinimumStops(int stops){minimumStops_=std::clamp(stops,0,8);}
void StrategyProcessor::reset(){
    lap_.reset();session_.reset();status_.reset();damage_.reset();timing_.reset();participants_.reset();tyreSets_.reset();allStatus_.reset();
    lapTimes_.clear();raceHistory_.reset();completedStops_=0;
    currentStintStart_=0;rivalAhead_=rivalBehind_=-1;
    rivalExperience_.clear();retiredCars_.clear();usedDryVisualCompounds_.clear();usedWetTyres_=false;
    wearHistory_.clear();lastWearLap_=-1;conditionHistory_.clear();
    neutralisationStartLap_=0;neutralisationStartTime_=0;
    frozenNeutralCars_.clear();neutralisationRecommendation_.clear();
    decisionHistory_.clear();
    haveAheadGap_=haveBehindGap_=false;aheadTrend_=behindTrend_=-1;
    aheadGapIdx_=behindGapIdx_=-1;
    playerTaintedLap_=-1;paceStintStartLap_=0;
    preStopPaceMs_=0;preStopDeltas_.clear();
    forecastCardAnchor_={};forecastPlanAnchor_={};
    pitLossSamples_.clear();neutralisedLap_=-1;
    redFlag_=redFlagSawPits_=false;redFlagLap_=0;heldFirstStop_={};heldAttackExtraStop_=false;
    stints_.clear();
}

void StrategyProcessor::rememberPaceLap(int lap, int milliseconds) {
    // Pace is per tyre stint, as for rivals. Earlier-stint laps remain only
    // as a fallback until the first clean lap on the current tyres exists.
    if (lap < paceStintStartLap_) return;
    lapTimes_[lap] = milliseconds;
    lapTimes_.erase(lapTimes_.begin(), lapTimes_.lower_bound(paceStintStartLap_));
    // The estimator uses five accepted samples; retain a small allowance for
    // its outlier filter without copying a full race into every checkpoint.
    while (lapTimes_.size() > 12) lapTimes_.erase(lapTimes_.begin());
}

void StrategyProcessor::completeLap(int nextLap, int milliseconds) {
    if (!session_ || session_->session_type < 15 || session_->session_type > 17) return;
    const int completed = nextLap - 1;
    if (completed <= 0 || completed > session_->total_laps ||
        completed > StrategyRaceHistory::MAX_LAPS) return;
    StrategyRaceHistory::Lap result{completed, std::max(0, milliseconds), {}};
    if (completed > raceHistory_.latestLap() && lap_ && lap_->lap_num == completed) {
        // Capture the last recommendation from the outgoing lap's inputs.
        // This runs for live input AND replay, regardless of page visibility.
        // The internal calculation omits full-race rows and serialization.
        capturingLap_ = true;
        const auto plan = makeSnapshot(false, true);
        capturingLap_ = false;
        const StrategyPlan* plans[] = {&plan.conservative, &plan.aggressive};
        for (size_t i = 0; i < 2; ++i)
            for (const auto& stint : plans[i]->stints)
                for (const auto& row : stint.rows)
                    if (row.lap_num == completed) result.required_base_ms[i] = row.required_ms;
    }
    raceHistory_.complete(result);
}

void StrategyProcessor::observeStint(bool changed) {
    if (!lap_ || !status_ || !session_ || lap_->lap_num <= 0 ||
        status_->tyre_compound <= 0 || session_->session_type < 15 || session_->session_type > 17) return;
    int currentLap = lap_->lap_num;
    if (timing_) if (const auto* player = findCar(*timing_, timing_->player_idx))
        currentLap = std::max(currentLap, player->lap_num);
    if (currentLap > StrategyRaceHistory::MAX_LAPS) return;
    if (stints_.empty()) {
        currentStintStart_ = std::max(1, currentLap - status_->tyre_age_laps);
        stints_.push_back({currentStintStart_, status_->tyre_compound, status_->visual_compound, {}});
    } else if (changed) {
        currentStintStart_ = currentLap;
        paceStintStartLap_ = currentLap;
        StintProgress stint{currentLap, status_->tyre_compound, status_->visual_compound, {}};
        if (currentLap > stints_.back().start_lap) stints_.push_back(stint);
        else stints_.back() = stint;
        // Stint changes describe tyre use. Only the race's reported stop
        // counter satisfies required pit stops; a tyre change alone need not.
    }
}
void StrategyProcessor::commitDecisions(){(void)makeSnapshot(false,true);}

void StrategyProcessor::ingest(const SessionRow& r){
    // The header UID identifies a session exactly (including restarts at the
    // same track and type). Older recordings fall back to track/type changes.
    const bool newSession=session_&&(r.session_uid&&session_->session_uid
        ?*r.session_uid!=*session_->session_uid
        :(session_->track_id!=r.track_id||session_->session_type!=r.session_type)&&lap_&&lap_->lap_num>1);
    if(newSession)reset();
    if(session_&&r.num_red_flag_periods>session_->num_red_flag_periods)startRedFlag();
    if((r.safety_car_status==1||r.safety_car_status==2)&&lap_)neutralisedLap_=lap_->lap_num;
    const int oldStatus=session_?session_->safety_car_status:0;
    if((r.safety_car_status==1||r.safety_car_status==2)&&r.safety_car_status!=oldStatus){
        neutralisationStartLap_=lap_?lap_->lap_num:0;
        neutralisationStartTime_=timing_?timing_->session_time:(status_?status_->session_time:0);
        neutralisationRecommendation_.clear();
        frozenNeutralCars_.clear();
        if(timing_)for(const auto&car:timing_->cars)frozenNeutralCars_.push_back({
            car.idx,car.position,car.lap_num,(double)car.gap_ms,car.pit_status,
            car.num_pit_stops,car.result_status});
    }else if(r.safety_car_status==0&&oldStatus!=0){
        neutralisationStartLap_=0;neutralisationStartTime_=0;
        frozenNeutralCars_.clear();neutralisationRecommendation_.clear();
    }
    session_=r;
    observeStint();
    if(status_){
        const auto forecast=currentSessionForecast(r);
        updateForecastAnchor(forecastCardAnchor_,forecastChange(forecast,false));
        updateForecastAnchor(forecastPlanAnchor_,forecastChange(forecast,true));
    }
    // Session rows arrive at a fixed rate in live and replay alike, so SC/VSC
    // hysteresis advances on inputs rather than on how often a UI polls.
    if(r.safety_car_status==1||r.safety_car_status==2)commitDecisions();
}
void StrategyProcessor::ingest(const StatusRow&r){
    const bool changed=status_&&lap_&&(r.tyre_compound!=status_->tyre_compound||
        r.visual_compound!=status_->visual_compound||r.tyre_age_laps<status_->tyre_age_laps);
    if(changed){
        // Freeze the outgoing stint's expected interval before replacing tyres.
        commitDecisions();
        wearHistory_.clear();lastWearLap_=-1;
        heldFirstStop_={};heldAttackExtraStop_=false;
        // V6 delivers a tyre change as several partial rows; only the first
        // still sees the outgoing stint's laps and set deltas.
        if(lap_->lap_num>paceStintStartLap_||preStopPaceMs_<=0){
            preStopPaceMs_=playerPaceMs();
            preStopDeltas_.clear();
            if(tyreSets_&&std::any_of(tyreSets_->sets.begin(),tyreSets_->sets.end(),[&](const TyreSet&s){
                   return s.fitted&&s.actual_compound==status_->tyre_compound;}))
                for(const auto&s:tyreSets_->sets)
                    if(s.available&&!s.fitted)preStopDeltas_.push_back({s.idx,s.actual_compound,s.lap_delta_ms});
            lapTimes_.clear();
        }
    }
    status_=r;
    if(dryVisual(r.visual_compound))usedDryVisualCompounds_.insert(r.visual_compound);
    if(wetActual(r.tyre_compound))usedWetTyres_=true;
    observeStint(changed);
}
void StrategyProcessor::ingest(const DamageRow&r){damage_=r;}
void StrategyProcessor::ingest(const ParticipantsRow&r){
    participants_=r;
    for(auto&driver:participants_->drivers)
        applyTeamColorToDriver(driver,format_,teamColorOverrides_);
}
int StrategyProcessor::playerIndex() const{
    if(timing_&&timing_->player_idx>=0)return timing_->player_idx;
    if(lap_&&lap_->player_idx>=0)return lap_->player_idx;
    if(status_&&status_->player_idx>=0)return status_->player_idx;
    return -1;
}
void StrategyProcessor::ingest(const TyreSetsRow&r){
    // The game cycles this packet through every car; only the player's sets
    // describe our options. Rows without a car index predate that field.
    if(r.car_idx>=0&&r.car_idx!=playerIndex())return;
    tyreSets_=r;
    // life_span is the laps a set has left and reaches zero on a worn-out set.
    // Only a packet without the field at all may fall back to usable_life.
    if(std::any_of(r.sets.begin(),r.sets.end(),[](const TyreSet&s){return s.life_span>0;}))
        for(auto&s:tyreSets_->sets)if(s.life_span<=0)s.usable_life=0;
    // Deltas are against the fitted set, so they are comparable only while it
    // is the tyre on the car; right after a stop the packet can lag.
    const TyreSet* fitted=nullptr;
    for(const auto&s:r.sets)if(s.fitted){fitted=&s;break;}
    if(!lap_||lap_->lap_num<=0||!status_||!fitted||fitted->actual_compound!=status_->tyre_compound)return;
    // Behind a Safety Car, VSC or red flag the deltas move with the speed of
    // the field, not the track: in dry races the inter delta fell fast enough
    // there to schedule a switch to inters. Those laps give no trend sample
    // (the forecast, the field's stops and the current deltas still count).
    if(redFlag_||neutralisedLap_==lap_->lap_num||
       (session_&&(session_->safety_car_status==1||session_->safety_car_status==2)))return;
    ConditionSample sample{lap_->lap_num,tyreCategory(fitted->actual_compound),{}};
    for(const auto&s:r.sets){
        if(!s.available||s.fitted||tyreLife(s)<=0)continue;
        auto&best=sample.best_delta_ms[tyreCategory(s.actual_compound)];
        if(!best||s.lap_delta_ms<*best)best=s.lap_delta_ms;
    }
    // One sample per lap: the latest packet of the lap stands for it.
    if(!conditionHistory_.empty()&&conditionHistory_.back().lap==sample.lap)conditionHistory_.back()=sample;
    else conditionHistory_.push_back(sample);
    if(conditionHistory_.size()>6)conditionHistory_.erase(conditionHistory_.begin());
}
void StrategyProcessor::ingest(const AllStatusRow&r){
    allStatus_=r;
    for(const auto& car:r.cars){
        auto& experience=rivalExperience_[car.idx];
        if(experience.tyre_age_laps>=0&&
           (car.tyre_compound!=experience.tyre_compound||
            car.visual_compound!=experience.visual_compound||
            car.tyre_age_laps+1<experience.tyre_age_laps)){
            experience.recent_laps.clear();
            // Penalties can be served at a tyre stop; the tyre change makes it strategic.
            if(experience.penalty_visit&&experience.observed_lap>=0&&!redFlag_){
                experience.last_pit_lap=experience.observed_lap;
                experience.penalty_visit=false;
            }
        }
        experience.tyre_age_laps=car.tyre_age_laps;
        experience.tyre_compound=car.tyre_compound;
        experience.visual_compound=car.visual_compound;
    }
}
void StrategyProcessor::ingest(const RaceEventRow&r){
    if(r.code=="SSTA"){reset();return;}
    if(r.code=="RDFL"){startRedFlag();return;}
    if(r.code=="RTMT"&&r.car_idx){
        retiredCars_.insert(*r.car_idx);
        refreshRivals();
    }
}

// The catalogue value is a prior. Clean green-flag stops seen this session
// pull it toward their median, a few samples at a time and never far.
PitLoss StrategyProcessor::calibratedPitLoss() const{
    PitLoss pit=pitLossForTrack(session_?session_->track_id:-1);
    if(pitLossSamples_.size()<2||pit.total_ms<=0)return pit;
    std::vector<double> sorted=pitLossSamples_;
    std::sort(sorted.begin(),sorted.end());
    const size_t mid=sorted.size()/2;
    const double median=sorted.size()%2?sorted[mid]:(sorted[mid-1]+sorted[mid])/2.0;
    const double weight=sorted.size()/(sorted.size()+3.0);
    const double total=std::clamp(pit.total_ms*(1.0-weight)+median*weight,pit.total_ms*.75,pit.total_ms*1.25);
    const double scale=total/pit.total_ms;
    pit.inlap_ms*=scale;pit.outlap_ms*=scale;pit.total_ms=total;
    return pit;
}

// A red flag sends every car to the pit lane and allows a free tyre change.
// Until the player is back on track those visits are not strategic stops,
// the laps are not pace or wear samples, and nothing is called.
void StrategyProcessor::startRedFlag(){
    if(redFlag_)return;
    redFlag_=true;redFlagSawPits_=false;
    redFlagLap_=lap_?lap_->lap_num:0;
    if(lap_)neutralisedLap_=lap_->lap_num;
    neutralisationStartLap_=0;neutralisationStartTime_=0;
    frozenNeutralCars_.clear();neutralisationRecommendation_.clear();
    heldFirstStop_={};
}

float StrategyProcessor::latestInputTime() const{
    return std::max({lap_?lap_->session_time:0.0f,status_?status_->session_time:0.0f,
        damage_?damage_->session_time:0.0f,timing_?timing_->session_time:0.0f,
        tyreSets_?tyreSets_->session_time:0.0f,allStatus_?allStatus_->session_time:0.0f});
}

// The first sample within the hour whose weather wants neither the fitted
// tyre nor the current weather's (the current weather is judged by pace).
// likelyOnly keeps a change the forecast thinks likely: at least an even
// chance of rain to go wetter, at most an even chance to go drier.
const WeatherSample* StrategyProcessor::forecastChange(const std::vector<WeatherSample>& forecast,
                                                       bool likelyOnly) const{
    if(!status_||!session_)return nullptr;
    const int fittedCategory=tyreCategory(status_->tyre_compound);
    const int nowCategory=weatherCategory(session_->weather);
    for(const auto&sample:forecast){
        if(sample.time_offset<=0||sample.time_offset>60)continue;
        const int target=weatherCategory(sample.weather);
        if(target==fittedCategory||target==nowCategory)continue;
        if(likelyOnly&&(target>fittedCategory?sample.rain_percentage<50:sample.rain_percentage>50))continue;
        return &sample;
    }
    return nullptr;
}

void StrategyProcessor::updateForecastAnchor(ForecastAnchor& anchor,const WeatherSample* sample) const{
    if(!sample){anchor={};return;}
    const int target=weatherCategory(sample->weather);
    const float bound=latestInputTime()+sample->time_offset*60.0f;
    // A later offset for the same change is a revised forecast: follow it.
    const bool same=anchor.category==target&&sample->time_offset<=anchor.offset_min;
    anchor={target,sample->time_offset,same?std::min(anchor.change_time,bound):bound};
}

int StrategyProcessor::forecastLapFor(const ForecastAnchor& anchor,const WeatherSample& sample,
                                      double lapDuration,float now) const{
    double untilMs=sample.time_offset*60000.0;
    if(anchor.category==weatherCategory(sample.weather)&&anchor.offset_min==sample.time_offset)
        untilMs=std::max(0.0,(double)(anchor.change_time-now)*1000.0);
    // Counted from the start of the lap in progress, so the lap does not
    // step within a lap as the time left shrinks.
    const double intoLap=lap_?std::clamp((double)lap_->current_lap_ms,0.0,lapDuration):0.0;
    const int lap=lap_?lap_->lap_num:0;
    return lap+std::max(1,(int)std::ceil((untilMs+intoLap)/lapDuration));
}

void StrategyProcessor::refreshRivals(){
    if(!timing_)return;
    const TimingCar* player=findCar(*timing_,timing_->player_idx);
    if(!player||player->position<=0||player->result_status!=2){rivalAhead_=rivalBehind_=-1;return;}
    auto choose=[&](bool ahead,int current){
        int best=-1;double bestScore=12.0;
        for(const auto&car:timing_->cars){
            if(!isRivalThreatCandidate(car.idx,ahead))continue;
            const double score=rivalThreatScore(car.idx,ahead);
            if(score>bestScore){best=car.idx;bestScore=score;}
        }
        if(current>=0){
            if(isRivalThreatCandidate(current,ahead)){
                const double currentScore=rivalThreatScore(current,ahead);
                if(currentScore>=12.0&&(best<0||bestScore<currentScore+8.0))return current;
            }
        }
        return best;
    };
    rivalAhead_=choose(true,rivalAhead_);
    rivalBehind_=choose(false,rivalBehind_);
}

bool StrategyProcessor::isRivalThreatCandidate(int idx,bool ahead) const{
    if(!timing_)return false;
    const auto*player=findCar(*timing_,timing_->player_idx);
    const auto*car=findCar(*timing_,idx);
    if(!player||!car||car->idx==player->idx||player->result_status!=2||
       car->result_status!=2||player->position<=0||car->position<=0||
       retiredCars_.count(idx))return false;
    if(ahead!=(car->position<player->position))return false;

    // Strategy rivals are cars in the player's active race window, not every
    // active car that happened to stop recently. A zero leader delta is usable
    // for P1 only; accepting it for another position makes lapped/pit-cycle
    // cars look exactly alongside the player.
    constexpr int kMaxPositionDelta=3;
    if(std::abs(car->position-player->position)>kMaxPositionDelta)return false;
    if(std::abs(car->lap_num-player->lap_num)>1)return false;
    if((player->position!=1&&player->gap_ms<=0)||(car->position!=1&&car->gap_ms<=0))
        return false;

    const double gap=ahead?(double)player->gap_ms-car->gap_ms:
                             (double)car->gap_ms-player->gap_ms;
    const double pitWindow=calibratedPitLoss().total_ms;
    return gap>=0.0&&gap<=pitWindow*1.25;
}

double StrategyProcessor::rivalPaceMs(int idx) const{
    if(idx<0)return 0.0;
    auto it=rivalExperience_.find(idx);
    if(it!=rivalExperience_.end()){
        if(it->second.pit_status!=0||it->second.tyre_age_laps==0||it->second.tyre_age_laps==1)return 0.0;
        std::vector<std::pair<int,int>> laps;
        for(const auto&sample:it->second.recent_laps)laps.push_back({sample.lap,sample.lap_ms});
        const double experienced=robustWeightedPace(std::move(laps),lap_?lap_->lap_num:0);
        if(experienced>0)return experienced;
    }
    // Do not turn a neutralised or formation lap into the next green-flag target.
    if(session_&&session_->safety_car_status!=0)return 0.0;
    if(timing_){
        const TimingCar* car=findCar(*timing_,idx);
        if(car&&!car->lap_invalid&&car->pit_status==0&&validRaceLapMs(car->last_lap_ms)){
            // A raw last lap that touched the pits, was neutralised or was
            // invalid is no pace, nor is one within two laps of a stop.
            if(it!=rivalExperience_.end()&&(it->second.tainted_lap==car->lap_num-1||
               it->second.last_pit_lap>=car->lap_num-2))return 0.0;
            return car->last_lap_ms;
        }
    }
    return 0.0;
}

double StrategyProcessor::playerPaceMs() const{
    std::vector<std::pair<int,int>> laps;
    for(const auto&lap:lapTimes_)if(validRaceLapMs(lap.second))laps.push_back(lap);
    const double pace=robustWeightedPace(std::move(laps),lap_?lap_->lap_num:0);
    if(pace>0)return pace;
    // A new stint without a clean lap yet: the outgoing tyres' pace plus the
    // game's delta for the set that went on (the best set of the compound
    // until the sets packet shows which one it was).
    if(preStopPaceMs_>0&&status_){
        std::optional<int> delta;
        int fittedIdx=-1;
        if(tyreSets_)for(const auto&s:tyreSets_->sets)
            if(s.fitted&&s.actual_compound==status_->tyre_compound){fittedIdx=s.idx;break;}
        for(const auto&d:preStopDeltas_)if(d.idx==fittedIdx&&d.actual_compound==status_->tyre_compound)delta=d.lap_delta_ms;
        if(!delta)for(const auto&d:preStopDeltas_)
            if(d.actual_compound==status_->tyre_compound&&(!delta||d.lap_delta_ms<*delta))delta=d.lap_delta_ms;
        return std::max(1.0,preStopPaceMs_+delta.value_or(0));
    }
    if(timing_){
        const auto*player=findCar(*timing_,timing_->player_idx);
        if(player&&!player->lap_invalid&&player->pit_status==0&&validRaceLapMs(player->last_lap_ms)&&
           playerTaintedLap_!=player->lap_num-1)return player->last_lap_ms;
    }
    return lap_&&validRaceLapMs(lap_->last_lap_ms)&&playerTaintedLap_!=lap_->lap_num-1?lap_->last_lap_ms:0.0;
}

double StrategyProcessor::rivalThreatScore(int idx,bool ahead) const{
    if(!isRivalThreatCandidate(idx,ahead))return 0.0;
    const auto*player=findCar(*timing_,timing_->player_idx);
    const auto*car=findCar(*timing_,idx);
    const double gap=ahead?(double)player->gap_ms-car->gap_ms:
                             (double)car->gap_ms-player->gap_ms;
    const double pitWindow=calibratedPitLoss().total_ms;
    double score=45.0*std::max(0.0,1.0-gap/std::max(1000.0,pitWindow));
    const double playerPace=playerPaceMs(),rivalPace=rivalPaceMs(idx);
    if(playerPace>0&&rivalPace>0){
        const double opportunity=ahead?playerPace-rivalPace:rivalPace-playerPace;
        score+=std::clamp(-opportunity/55.0,0.0,22.0);
    }
    auto it=rivalExperience_.find(idx);
    if(it!=rivalExperience_.end()){
        const int playerAge=status_?status_->tyre_age_laps:0;
        const int ageEdge=ahead?it->second.tyre_age_laps-playerAge:playerAge-it->second.tyre_age_laps;
        score+=std::clamp(ageEdge*1.8,0.0,14.0);
        if(it->second.recent_laps.size()>=2){
            const auto&last=it->second.recent_laps.back();
            const auto&prev=it->second.recent_laps[it->second.recent_laps.size()-2];
            const double closing=closingMs(prev.relative_gap_ms,last.relative_gap_ms);
            score+=std::clamp(closing/80.0,0.0,15.0);
        }
        if(it->second.last_pit_lap>=0&&lap_&&it->second.last_pit_lap>=lap_->lap_num-1)score+=12.0;
    }
    if(car->pit_status!=0&&!(it!=rivalExperience_.end()&&it->second.penalty_visit))score+=8.0;
    return std::clamp(score,0.0,100.0);
}

void StrategyProcessor::ingest(const TimingRow&r){
    if (const auto* player = findCar(r, r.player_idx)) {
        completeLap(player->lap_num, player->last_lap_ms);
        completedStops_ = std::max(completedStops_, player->num_pit_stops);
    }
    timing_=r;
    const bool neutralised=redFlag_||(session_&&(session_->safety_car_status==1||session_->safety_car_status==2));
    const TimingCar* player=findCar(r,r.player_idx);
    for(const auto& car:r.cars){
        auto& experience=rivalExperience_[car.idx];
        const bool justStopped=experience.observed_lap>=0&&car.num_pit_stops>experience.num_pit_stops;
        const bool enteredPits=experience.observed_lap>=0&&experience.pit_status==0&&car.pit_status!=0;
        // Unserved penalty counters are the only signal that a pit visit is a
        // drive-through/stop-go rather than a strategic tyre stop.
        // A red-flag visit is not a strategic stop either.
        if(enteredPits)experience.penalty_visit=penaltyPending(car)||redFlag_;
        if(enteredPits){
            // The car's clean pace going into the stop, to measure its loss.
            experience.stop_ref_ms=0;
            experience.stop_entry_category=experience.tyre_compound>0?tyreCategory(experience.tyre_compound):-1;
            if(!experience.penalty_visit&&!neutralised&&experience.recent_laps.size()>=2){
                std::vector<int> times;
                for(const auto&sample:experience.recent_laps)times.push_back(sample.lap_ms);
                experience.stop_ref_ms=medianLapMs(times);
            }
        }
        if(justStopped&&!experience.penalty_visit){experience.recent_laps.clear();}
        if((justStopped||enteredPits)&&!experience.penalty_visit)experience.last_pit_lap=car.lap_num;
        if(enteredPits&&!experience.penalty_visit){
            experience.pit_entry_gap_ms.reset();
            const bool gapsValid=player&&(player->position==1||player->gap_ms>0)&&(car.position==1||car.gap_ms>0);
            if(gapsValid)experience.pit_entry_gap_ms=(double)car.gap_ms-player->gap_ms;
        }
        experience.num_pit_stops=car.num_pit_stops;
        experience.pit_status=car.pit_status;
        if(car.pit_status==0)experience.penalty_visit=false;
        if(car.lap_num>experience.observed_lap){
            // Lap 1 includes the standing start and is not representative race pace.
            const int completedLap=car.lap_num-1;
            // Pit loss: the laps that touched the pit lane, less the same
            // number of laps at the car's pace before the stop. Wherever the
            // timing line sits in the pit lane, their sum holds the whole stop.
            if(experience.pit_touched_lap==completedLap&&experience.observed_lap==completedLap){
                if(experience.stop_laps==0)experience.stop_clean=experience.stop_ref_ms>0;
                if(!validRaceLapMs(car.last_lap_ms)||experience.neutral_lap==completedLap||
                   neutralised||car.result_status!=2)experience.stop_clean=false;
                experience.stop_sum_ms+=car.last_lap_ms;++experience.stop_laps;
            }else if(experience.stop_laps>0){
                // Only slick-to-slick stops in the dry: on a wet or drying
                // track lap times move with the conditions, so the pace before
                // the stop no longer prices its laps.
                const bool dryStop=(experience.stop_entry_category<0||experience.stop_entry_category==kSlick)&&
                    (experience.tyre_compound<=0||tyreCategory(experience.tyre_compound)==kSlick)&&
                    session_&&session_->weather<3;
                experience.pending_stop_lap=-1;
                if(experience.stop_clean&&experience.stop_laps<=2&&dryStop){
                    experience.pending_stop_sum_ms=experience.stop_sum_ms;
                    experience.pending_stop_laps=experience.stop_laps;
                    experience.pending_stop_ref_ms=experience.stop_ref_ms;
                    experience.pending_stop_lap=completedLap;
                }
                experience.stop_sum_ms=0;experience.stop_laps=0;experience.stop_clean=false;
            }
            // The first clean lap after the stop prices its out-lap; until
            // then the stop waits, and a stop with no clean lap soon after
            // (a Safety Car, another visit) gives no sample.
            if(experience.pending_stop_lap>=0){
                const bool postClean=completedLap>=experience.pending_stop_lap&&!neutralised&&
                    experience.observed_lap==completedLap&&experience.tainted_lap!=completedLap&&
                    car.result_status==2&&car.pit_status==0&&validRaceLapMs(car.last_lap_ms);
                if(postClean&&session_){
                    const double catalogue=pitLossForTrack(session_->track_id).total_ms;
                    const double reference=(experience.pending_stop_ref_ms+car.last_lap_ms)/2.0;
                    const double loss=experience.pending_stop_sum_ms-experience.pending_stop_laps*reference;
                    // Long repairs, queues and missed laps are not the track's pit loss.
                    if(loss>=catalogue*.6&&loss<=catalogue*1.6){
                        pitLossSamples_.push_back(loss);
                        if(pitLossSamples_.size()>15)pitLossSamples_.erase(pitLossSamples_.begin());
                    }
                    experience.pending_stop_lap=-1;
                }else if(neutralised||completedLap>experience.pending_stop_lap+2){
                    experience.pending_stop_lap=-1;
                }
            }
            const bool settledTyres=experience.tyre_age_laps<0||experience.tyre_age_laps>1;
            // lap_invalid in this row already belongs to the new lap; use the
            // flags latched while the completed lap was being driven.
            const bool cleanLap=experience.observed_lap==completedLap&&
                experience.tainted_lap!=completedLap;
            if(completedLap>=2&&!neutralised&&!justStopped&&settledTyres&&cleanLap&&
               car.result_status==2&&car.pit_status==0&&validRaceLapMs(car.last_lap_ms)){
                const double relative=player?(double)car.gap_ms-player->gap_ms:0.0;
                experience.recent_laps.push_back({completedLap,car.last_lap_ms,relative,
                    car.position,experience.tyre_age_laps});
                if(experience.recent_laps.size()>5)experience.recent_laps.erase(experience.recent_laps.begin());
                // Not driver_status: the game reports "in lap" for every lap
                // driven with a pit request armed, however long before the
                // stop. The pit-lane flags above already drop real in-laps.
                if(car.idx==r.player_idx&&car.driver_status!=3)
                    rememberPaceLap(completedLap,car.last_lap_ms);
            }
            experience.observed_lap=car.lap_num;
        }
        if(car.lap_num>0&&(car.lap_invalid||car.pit_status!=0||neutralised))experience.tainted_lap=car.lap_num;
        if(car.lap_num>0&&car.pit_status!=0)experience.pit_touched_lap=car.lap_num;
        if(car.lap_num>0&&neutralised)experience.neutral_lap=car.lap_num;
    }
    refreshRivals();
    const TimingCar* p=player;
    if(!p){haveAheadGap_=haveBehindGap_=false;return;}
    const TimingCar* a=atPosition(r,p->position-1); const TimingCar* b=atPosition(r,p->position+1);
    // A trend belongs to one car; after a pass it restarts as unknown. The
    // reference only moves when the trend is (re)decided, so gradual changes
    // accumulate instead of vanishing below the per-row threshold.
    auto trend=[](const TimingCar* car,double gap,double& reference,int& idx,bool& have,int& value){
        if(!car){have=false;idx=-1;value=-1;return;}
        if(!have||idx!=car->idx){reference=gap;idx=car->idx;have=true;value=-1;return;}
        if(std::abs(gap-reference)>30){value=gap<reference?1:0;reference=gap;}
    };
    trend(a,a?(double)p->gap_ms-a->gap_ms:0.0,previousAheadGap_,aheadGapIdx_,haveAheadGap_,aheadTrend_);
    trend(b,b?(double)b->gap_ms-p->gap_ms:0.0,previousBehindGap_,behindGapIdx_,haveBehindGap_,behindTrend_);
}
void StrategyProcessor::ingest(const LapRow&r){
    completeLap(r.lap_num,r.last_lap_ms);
    completedStops_=std::max(completedStops_,r.num_pit_stops);
    // The red flag ends for Strategy once the player has been to the pit
    // lane and is out again (or, never seen there, two laps on).
    if(redFlag_){
        if(r.pit_status!=0)redFlagSawPits_=true;
        else if(redFlagSawPits_||r.lap_num>redFlagLap_+1)redFlag_=false;
    }
    const bool neutralised=redFlag_||(session_&&(session_->safety_car_status==1||session_->safety_car_status==2));
    const bool advanced=lap_&&r.lap_num>lap_->lap_num;
    // Judge the completed lap on the flags latched while it was driven; this
    // row's lap_invalid/pit flags already describe the new lap.
    // "In lap" (driver_status 2) is not a reason to drop a lap: it is set
    // while a pit request is armed, which can be many laps before the stop.
    const bool clean=advanced&&r.lap_num==lap_->lap_num+1&&playerTaintedLap_!=lap_->lap_num&&
        r.pit_status==0&&r.driver_status!=3;
    const bool settled=!status_||status_->tyre_age_laps>1;
    // Lap 1 includes the standing start and is not representative race pace.
    if(r.lap_num>2&&validRaceLapMs(r.last_lap_ms)&&!neutralised&&clean&&settled)
        rememberPaceLap(r.lap_num-1,r.last_lap_ms);
    // A lap neutralised for any part of it wears the tyres far less.
    if(r.lap_num>1&&r.lap_num-1>lastWearLap_&&damage_&&status_&&!neutralised&&neutralisedLap_!=r.lap_num-1){
        wearHistory_.push_back({r.lap_num-1,status_->tyre_compound,damage_->tyre_wear_fl,
            damage_->tyre_wear_fr,damage_->tyre_wear_rl,damage_->tyre_wear_rr});
        if(wearHistory_.size()>6)wearHistory_.erase(wearHistory_.begin());
        lastWearLap_=r.lap_num-1;
    }
    lap_=r;observeStint();
    if(r.lap_num>0&&(r.lap_invalid||r.pit_status!=0||neutralised))playerTaintedLap_=r.lap_num;
    if(r.lap_num>0&&neutralised)neutralisedLap_=r.lap_num;
    // Finalize the previous lap's decision with the position at the new lap.
    if(advanced)commitDecisions();
}

void StrategyProcessor::ingestJson(std::string_view json){
    // V6 recordings store a driver's status and damage as separate field
    // families, so playback delivers them as partial rows. Apply those onto the
    // current state: parsed on their own, every absent field reads as zero, and
    // a zero tyre compound holds Strategy in its waiting state.
    if(json.find("\"_v6_type\":")!=std::string_view::npos){
        if(json.find("\"type\":\"status\"")!=std::string_view::npos){
            StatusRow merged=status_.value_or(StatusRow{});
            if(!glz::read<kPatch>(merged,json))ingest(merged);
            return;
        }
        if(json.find("\"type\":\"damage\"")!=std::string_view::npos){
            DamageRow merged=damage_.value_or(DamageRow{});
            if(!glz::read<kPatch>(merged,json))ingest(merged);
            return;
        }
    }
    auto parsed=parseRow(json); if(!parsed)return;
    std::visit([this](const auto&r){
        using T=std::decay_t<decltype(r)>;
        if constexpr(std::is_same_v<T,LapRow>||std::is_same_v<T,SessionRow>||std::is_same_v<T,StatusRow>||
                     std::is_same_v<T,DamageRow>||std::is_same_v<T,TimingRow>||std::is_same_v<T,ParticipantsRow>||
                     std::is_same_v<T,TyreSetsRow>||std::is_same_v<T,AllStatusRow>||std::is_same_v<T,RaceEventRow>) ingest(r);
    },*parsed);
}

StrategySnapshotRow StrategyProcessor::snapshot(){return makeSnapshot(true,false);}

StrategySnapshotRow StrategyProcessor::makeSnapshot(bool includeHistory,bool commit){
    StrategySnapshotRow out;
    // Decision state is evaluated on copies; only a commit writes it back.
    std::string heldRecommendation=neutralisationRecommendation_;
    std::vector<StrategyDecisionRecord> decisions=decisionHistory_;
    std::array<int,2> currentExpected=stints_.empty()?std::array<int,2>{}:stints_.back().expected_laps;
    std::array<int,2> heldStops=heldFirstStop_;
    bool heldExtraStop=heldAttackExtraStop_;
    out.session_time=std::max({lap_?lap_->session_time:0.0f,status_?status_->session_time:0.0f,
        damage_?damage_->session_time:0.0f,timing_?timing_->session_time:0.0f,
        tyreSets_?tyreSets_->session_time:0.0f,allStatus_?allStatus_->session_time:0.0f});
    if(lap_)out.lap_num=lap_->lap_num;if(session_)out.total_laps=session_->total_laps;
    const bool race=session_&&(session_->session_type==15||session_->session_type==16||session_->session_type==17);
    if(!race){out.state="non_race";return out;}
    const bool neutralised=session_&&(session_->safety_car_status==1||session_->safety_car_status==2);
    // Ready as soon as the core rows exist. Early laps need no gate: the pace
    // filters already exclude the standing-start lap, and targets without a
    // pace estimate are reported as unknown rather than guessed.
    if(!lap_||!session_||!status_||!damage_||status_->tyre_compound<=0||session_->total_laps<=0||
       lap_->lap_num<=0){out.state="waiting";return out;}
    out.state="ready";out.current_actual_compound=status_->tyre_compound;out.current_visual_compound=status_->visual_compound;out.current_tyre_age_laps=status_->tyre_age_laps;
    out.current_compound_name=tyreName(format_,status_->tyre_compound);out.is_monaco=session_->track_id==5;
    std::vector<float> sourceTimes{lap_->session_time,status_->session_time,damage_->session_time};
    if(timing_)sourceTimes.push_back(timing_->session_time);
    if(allStatus_)sourceTimes.push_back(allStatus_->session_time);
    out.data_age_s=0;
    for(float source:sourceTimes)out.data_age_s=std::max(out.data_age_s,std::max(0.0,(double)out.session_time-source));
    out.confidence=.96;
    if(!timing_)out.confidence-=.18;
    if(!allStatus_)out.confidence-=.10;
    if(!tyreSets_)out.confidence-=.18;
    out.confidence-=std::min(.25,out.data_age_s*.04);
    out.confidence=std::clamp(out.confidence,.20,.98);
    out.wear_fl=damage_->tyre_wear_fl;out.wear_fr=damage_->tyre_wear_fr;out.wear_rl=damage_->tyre_wear_rl;out.wear_rr=damage_->tyre_wear_rr;
    const double wears[4]={out.wear_fl,out.wear_fr,out.wear_rl,out.wear_rr}; const char* names[4]={"FL","FR","RL","RR"};
    out.average_wear=(wears[0]+wears[1]+wears[2]+wears[3])/4.0;
    auto historicWearRate=[&](int corner){
        double weighted=0,weights=0;int recent=0;
        for(size_t i=wearHistory_.size();i>1;--i){
            const auto&now=wearHistory_[i-1];const auto&before=wearHistory_[i-2];
            if(now.actual_compound!=status_->tyre_compound||before.actual_compound!=status_->tyre_compound)continue;
            // Samples either side of skipped (neutralised) laps span their
            // low wear too: only consecutive laps give a green-flag rate.
            const int laps=now.lap-before.lap;if(laps!=1)continue;
            auto value=[&](const WearSample&s){switch(corner){case 0:return s.fl;case 1:return s.fr;case 2:return s.rl;default:return s.rr;}};
            const double rate=(value(now)-value(before))/laps;
            if(rate<0||rate>12)continue;
            const double weight=std::pow(.65,recent++);weighted+=rate*weight;weights+=weight;
            if(recent==4)break;
        }
        return weights>0?weighted/weights:-1.0;
    };
    double wearRates[4];
    for(int i=0;i<4;++i){
        wearRates[i]=historicWearRate(i);
        if(wearRates[i]<0)wearRates[i]=status_->tyre_age_laps>0?wears[i]/status_->tyre_age_laps:2.0;
    }
    out.wear_per_lap=(wearRates[0]+wearRates[1]+wearRates[2]+wearRates[3])/4.0;
    const double cliff=(status_->visual_compound==16||status_->visual_compound==17||status_->visual_compound==18)?80.0:70.0;
    int limit=0;double best=1e9;
    for(int i=0;i<4;++i){double left=(cliff-wears[i])/std::max(.01,wearRates[i]);if(left<best){best=left;limit=i;}}
    out.limiting_corner=names[limit];out.limiting_wear=wears[limit];out.limiting_wear_per_lap=std::max(.01,wearRates[limit]);
    out.laps_until_cliff=std::max(0,(int)std::floor((cliff-out.limiting_wear)/out.limiting_wear_per_lap));
    // The lap the limiting tyre is worn out on its own wear rate, with a lap
    // of grace: a stint may pass the game's life but not this.
    const int wearLimitLap=out.lap_num+out.laps_until_cliff+1;
    // The wear cliff is where a tyre is finished, not where a stint should
    // end, and on new tyres it extrapolates a lap or two of wear to the whole
    // race. The game's own life for the fitted set is what every planned stint
    // is sized by, so the current stint is held to it too, counted from when
    // the set went on.
    // life_span is the game's laps left on a set and follows its wear, so
    // the fitted set's own figure also covers a set that went on used. A
    // packet without it falls back to the compound's life less the tyre age.
    int fittedLife=0,fittedLeft=-1;
    if(tyreSets_)for(const auto&s:tyreSets_->sets){
        if(!s.fitted||s.actual_compound!=status_->tyre_compound)continue;
        fittedLife=std::max(s.usable_life,s.life_span);
        const bool packetHasLife=std::any_of(tyreSets_->sets.begin(),tyreSets_->sets.end(),
            [](const TyreSet&set){return set.life_span>0;});
        if(packetHasLife)fittedLeft=std::max(0,s.life_span);
        else if(fittedLife>0)fittedLeft=std::max(0,fittedLife-std::max(0,status_->tyre_age_laps));
        break;
    }
    if(fittedLeft>=0)out.laps_until_cliff=std::min(out.laps_until_cliff,fittedLeft);
    out.cliff_lap=out.lap_num+out.laps_until_cliff;
    const PitLoss pit=calibratedPitLoss();
    out.pit_loss_ms=pit.total_ms;out.pit_loss_samples=(int)pitLossSamples_.size();
    out.red_flag=redFlag_;
    if(pit.estimated)out.confidence=std::clamp(out.confidence-.08,.20,.98);
    // A stop under a Safety Car costs a share of the green-flag loss: the
    // pit lane is no slower, the field on track is. Measured from the field's
    // stops in a recorded race: 12.1 s against 19.3 s green at Interlagos, so
    // 60%; a fixed 10 s saving overstated it on short pit lanes. A VSC keeps
    // the 10 s rule until stops under one are measured, but never saves more
    // than a Safety Car: it slows the field less and does not bunch it.
    constexpr double kSafetyCarShare=0.6;
    const double effectivePitLoss=!neutralised?pit.total_ms:
        session_->safety_car_status==1?pit.total_ms*kSafetyCarShare:
        std::max(pit.total_ms-10000.0,pit.total_ms*kSafetyCarShare);

    // Condition changes follow pace, not the weather label: the game's per-set
    // lap delta (vs the fitted set) already reflects how wet the track is. Each
    // other tyre category is judged by its least-worn available set (a new set
    // whenever one exists), and a switch is worthwhile only when that gain,
    // held for the rest of the race, repays the stop.
    const int fittedCategory=tyreCategory(status_->tyre_compound);
    const int remainingRaceLaps=std::max(0,out.total_laps-out.lap_num);
    // Right after a stop the sets packet can still mark the old tyres as
    // fitted; its deltas are then relative to the wrong set, so ignore them.
    const bool setDeltasCurrent=tyreSets_&&std::any_of(tyreSets_->sets.begin(),tyreSets_->sets.end(),
        [&](const TyreSet&s){return s.fitted&&s.actual_compound==status_->tyre_compound;});
    auto representativeSet=[&](int category)->const TyreSet*{
        const TyreSet* chosen=nullptr;
        if(setDeltasCurrent)for(const auto&s:tyreSets_->sets){
            if(!s.available||s.fitted||tyreLife(s)<=0||tyreCategory(s.actual_compound)!=category)continue;
            if(!chosen||s.wear<chosen->wear||(s.wear==chosen->wear&&s.lap_delta_ms<chosen->lap_delta_ms))chosen=&s;
        }
        return chosen;
    };
    constexpr double kMinConditionGainMs=250.0;
    auto conditionSwitchWorthwhile=[&](const TyreSet& set){
        const double gain=-(double)set.lap_delta_ms;
        return gain>=kMinConditionGainMs&&remainingRaceLaps>0&&gain*remainingRaceLaps>=effectivePitLoss;
    };
    int switchCategory=-1;const TyreSet* switchSet=nullptr;
    for(int category:{kSlick,kInter,kFullWet}){
        if(category==fittedCategory)continue;
        const TyreSet* set=representativeSet(category);
        if(set&&conditionSwitchWorthwhile(*set)&&(!switchSet||set->lap_delta_ms<switchSet->lap_delta_ms)){
            switchCategory=category;switchSet=set;
        }
    }

    // Without a switch that pays now, schedule the next one, so the plans
    // carry the stop and the tyres after it instead of running the fitted
    // type to the flag. The forecast gives the lap conditions change; the
    // fall of the game's own delta for that tyre type can bring it forward,
    // as a track dries faster than any forecast says; rivals already on those
    // tyres bring it to the next lap. Only for a type the player has a set of.
    const double playerLap=playerPaceMs();
    // Only this session's forecast: the packet also carries other sessions'
    // blocks, whose rain would otherwise be called for this race.
    const std::vector<WeatherSample> forecast=currentSessionForecast(*session_);
    const int nowCategory=weatherCategory(session_->weather);
    const double lapDuration=playerLap>0?playerLap:90000.0;
    // The first sample within the hour whose weather wants neither the fitted
    // tyre nor the current weather's (the current weather is judged by pace).
    // Offsets are minutes from the packet; m_weather sets the category, while
    // m_rainPercentage is only the chance of rain and scales confidence.
    const WeatherSample* forecastSample=forecastChange(forecast,false);
    int forecastCategory=-1,forecastLap=0;
    if(forecastSample){
        forecastCategory=weatherCategory(forecastSample->weather);
        forecastLap=std::min(out.total_laps,forecastLapFor(forecastCardAnchor_,*forecastSample,lapDuration,out.session_time));
    }
    // Plans stop only for a change the forecast thinks likely. A long dry
    // spell otherwise keeps a low-chance shower at the far end of the hour,
    // and the plans would chase it lap after lap.
    const WeatherSample* scheduleSample=forecastChange(forecast,true);
    int scheduleLap=0;
    if(scheduleSample)
        scheduleLap=std::min(out.total_laps,forecastLapFor(forecastPlanAnchor_,*scheduleSample,lapDuration,out.session_time));
    auto forecastReason=[&](int target){
        const bool wetter=target>fittedCategory;
        return fittedCategory==kSlick?"rain_crossover_forecast":
            target==kSlick?"dry_crossover_forecast":
            wetter?"heavier_rain_forecast":"lighter_rain_forecast";
    };
    // A forecast schedules a stop only if the change lasts: a later sample in
    // the hour back in the fitted tyre's weather would be one stop for a shower.
    bool forecastHolds=scheduleSample!=nullptr;
    if(forecastHolds)for(const auto&sample:forecast)
        if(sample.time_offset>scheduleSample->time_offset&&sample.time_offset<=60&&
           weatherCategory(sample.weather)==fittedCategory)forecastHolds=false;
    // Laps until a type's delta passes the switch threshold at its latest
    // fall per lap. Drying accelerates, so the last step leads, not the mean.
    // The fall is measured against the best spare of the fitted type where
    // there is one. Deltas are relative to the fitted set, so as it wears
    // every spare's delta falls, the other type's too: worn slicks on a dry
    // track read as a track getting wetter (a dry Singapore race scheduled
    // inters from lap 4). Against a spare that wear cancels and only the
    // track is left. When it crosses is still judged on the tyres fitted.
    auto trendLaps=[&](int category)->std::optional<int>{
        std::vector<std::pair<int,int>> points,relative;
        for(const auto&sample:conditionHistory_){
            if(sample.fitted_category!=fittedCategory||!sample.best_delta_ms[category]||sample.lap<out.lap_num-3)continue;
            points.push_back({sample.lap,*sample.best_delta_ms[category]});
            if(const auto&spare=sample.best_delta_ms[fittedCategory])
                relative.push_back({sample.lap,*sample.best_delta_ms[category]-*spare});
        }
        if(points.size()<2)return std::nullopt;
        const auto&prev=points[points.size()-2];const auto&last=points.back();
        // Already past the threshold: the pace check above owns that call.
        if(last.second<=-kMinConditionGainMs||last.first<=prev.first)return std::nullopt;
        double slope=double(last.second-prev.second)/(last.first-prev.first);
        if(relative.size()>=2&&relative.back().first==last.first&&relative[relative.size()-2].first==prev.first)
            slope=double(relative.back().second-relative[relative.size()-2].second)/(last.first-prev.first);
        if(slope>-100.0)return std::nullopt;
        const double toGo=(last.second+kMinConditionGainMs)/(-slope);
        if(toGo>8.0)return std::nullopt;
        return std::max(1,(int)std::ceil(toGo));
    };
    auto hasSetFor=[&](int category){
        return tyreSets_&&std::any_of(tyreSets_->sets.begin(),tyreSets_->sets.end(),[&](const TyreSet&s){
            return s.available&&!s.fitted&&tyreLife(s)>0&&tyreCategory(s.actual_compound)==category;});
    };
    int scheduledCategory=-1,scheduledLap=0;std::string scheduledReason;
    if(!switchSet){
        auto consider=[&](int category,int lap,std::string reason){
            if(category<0||category==fittedCategory||!hasSetFor(category))return;
            // The first signal picks the tyre type; later ones may only bring it forward.
            if(scheduledCategory>=0&&category!=scheduledCategory)return;
            lap=std::max(lap,out.lap_num+1);
            // A switch with two laps or fewer to go never repays the stop.
            if(lap>=out.total_laps-2)return;
            if(scheduledCategory<0||lap<scheduledLap){
                scheduledCategory=category;scheduledLap=lap;scheduledReason=std::move(reason);
            }
        };
        if(forecastHolds){
            const int category=weatherCategory(scheduleSample->weather);
            consider(category,scheduleLap,forecastReason(category));
        }
        for(int category:{kSlick,kInter,kFullWet})
            if(category!=fittedCategory)if(auto laps=trendLaps(category))
                consider(category,out.lap_num+*laps,"conditions_trend");
        // Rivals who have just pitted onto another tyre type have judged the
        // crossover: three of them, and a sixth of the running field, is the
        // field moving rather than a gamble. Cars that simply stayed out on
        // that type have judged nothing.
        {
            int running=0;std::array<int,3> switched{};
            for(const auto&[idx,experience]:rivalExperience_){
                if(idx==playerIndex()||retiredCars_.count(idx)||experience.tyre_compound<=0)continue;
                ++running;
                if(experience.last_pit_lap>=out.lap_num-2&&experience.last_pit_lap>0)
                    ++switched[tyreCategory(experience.tyre_compound)];
            }
            for(int category:{kSlick,kInter,kFullWet})
                if(category!=fittedCategory&&switched[category]>=3&&switched[category]*6>=running)
                    consider(category,out.lap_num+1,"rivals_switched");
        }
    }
    // Without tyre-set data only the weather label is available.
    const int planCategory=switchSet?switchCategory:fittedCategory;
    // A race in which wet-weather tyres are used waives the two-dry-compound
    // rule, so a planned switch onto or off them makes it a wet race.
    const bool wet=usedWetTyres_||(tyreSets_?planCategory!=kSlick||(scheduledCategory>=0&&scheduledCategory!=kSlick):
        session_->weather>=3||wetActual(status_->tyre_compound));
    std::vector<TyreSet> scheduledCons,scheduledAgg;
    if(scheduledCategory>=0)for(const auto&s:tyreSets_->sets)
        if(s.available&&!s.fitted&&tyreLife(s)>0&&tyreCategory(s.actual_compound)==scheduledCategory)
            scheduledCons.push_back(s);
    scheduledAgg=scheduledCons;
    std::sort(scheduledCons.begin(),scheduledCons.end(),[](auto&a,auto&b){return tyreLife(a)>tyreLife(b);});
    std::sort(scheduledAgg.begin(),scheduledAgg.end(),[](auto&a,auto&b){return a.lap_delta_ms<b.lap_delta_ms;});
    // Until conditions change, the game's deltas for the new type describe
    // today's track. After the switch the best of them is taken to match
    // today's pace, and the rest keep their gap to it.
    const double scheduledBestDelta=scheduledAgg.empty()?0.0:scheduledAgg.front().lap_delta_ms;
    std::vector<TyreSet> base;
    if(tyreSets_)for(const auto&s:tyreSets_->sets)
        if(s.available&&!s.fitted&&tyreLife(s)>0&&tyreCategory(s.actual_compound)==planCategory)
            base.push_back(s);
    auto cons=base,agg=base;
    // Ties are broken the same way every time (the other key, then the set
    // index), so two sets of equal life or pace never swap places between
    // packets and swing the gain the plans are priced on.
    std::sort(cons.begin(),cons.end(),[](auto&a,auto&b){
        if(tyreLife(a)!=tyreLife(b))return tyreLife(a)>tyreLife(b);
        if(a.lap_delta_ms!=b.lap_delta_ms)return a.lap_delta_ms<b.lap_delta_ms;
        return a.idx<b.idx;});
    std::sort(agg.begin(),agg.end(),[](auto&a,auto&b){
        if(a.lap_delta_ms!=b.lap_delta_ms)return a.lap_delta_ms<b.lap_delta_ms;
        if(tyreLife(a)!=tyreLife(b))return tyreLife(a)>tyreLife(b);
        return a.idx<b.idx;});
    const TyreSet* fitted=nullptr;
    if(tyreSets_)for(const auto&s:tyreSets_->sets)if(s.fitted){fitted=&s;break;}
    // The fitted set may be refitted later, but only with the life left after
    // the current stint has run on it.
    auto futureWith=[&](std::vector<TyreSet> pool,int currentStintLaps){
        if(setDeltasCurrent&&fitted&&fitted->available&&tyreCategory(fitted->actual_compound)==planCategory){
            const int remaining=tyreLife(*fitted)-std::max(0,currentStintLaps);
            if(remaining>2){
                TyreSet later=*fitted;
                later.fitted=false;later.life_span=remaining;later.usable_life=remaining;
                pool.push_back(later);
            }
        }
        return pool;
    };

    // Right after a stop the sets packet can still mark the tyres that came
    // off as fitted: its deltas are then against those, and the set now on
    // the car looks like a spare. No fresh-tyre gain is read from it until it
    // catches up, or a stop just made is planned again for the next lap.
    const double fittedDelta=setDeltasCurrent&&fitted?fitted->lap_delta_ms:0.0;
    // Defend's gain is that of the set its plan fits next: the first that
    // lasts from the cliff to the flag, as appendStints picks it, else the
    // longest-lived. Not simply the longest-lived set, whose pace can be far
    // from the one actually planned.
    const TyreSet* consNext=cons.empty()?nullptr:&cons.front();
    for(const auto&set:cons)
        if(tyreLife(set)+lifeTolerance(set)>=out.total_laps-out.cliff_lap){consNext=&set;break;}
    const double conservativeFresh=setDeltasCurrent&&consNext?std::max(0.0,fittedDelta-consNext->lap_delta_ms):0.0;
    const double fresh=setDeltasCurrent&&!agg.empty()?std::max(0.0,fittedDelta-agg.front().lap_delta_ms):0.0;
    const TimingCar* player=timing_?findCar(*timing_,timing_->player_idx):nullptr;
    auto experienceFor=[&](int idx)->const RivalExperience*{
        auto it=rivalExperience_.find(idx);
        return it==rivalExperience_.end()?nullptr:&it->second;
    };
    const auto*playerExperience=player?experienceFor(player->idx):nullptr;
    const bool playerRecentlyStopped=(playerExperience&&
        playerExperience->last_pit_lap>=out.lap_num-1)||
        (stints_.size()>1&&currentStintStart_>=out.lap_num-1);
    const bool pitCallActionable=player&&player->pit_status==0&&
        status_->tyre_age_laps>1&&!playerRecentlyStopped;
    auto rivalStartedUnmatchedStop=[&](int idx){
        if(!pitCallActionable||idx<0)return false;
        const auto*rival=findCar(*timing_,idx);
        const auto*experience=experienceFor(idx);
        if(!rival||!experience||experience->last_pit_lap<out.lap_num-1)return false;
        // Stop counts differ legitimately between strategies; what matters is
        // whether the player has stopped since this rival's strategic stop.
        // A stop within a few laps of the rival's, before or after it, is
        // the same pit cycle and already answers it. A stint that began after
        // lap 1 implies a stop even when the app did not see it.
        constexpr int kPitCycleLaps=5;
        const int playerLastStop=std::max(playerExperience?playerExperience->last_pit_lap:-1,
            stints_.size()>1||currentStintStart_>1?currentStintStart_:-1);
        return playerLastStop<experience->last_pit_lap-kPitCycleLaps;
    };
    // A stop by the car behind threatens an undercut only from close range.
    // Judged on the gap as it pitted: afterwards it includes the pit loss.
    constexpr double kCoverGapMs=5000.0;
    auto rivalStopNeedsCover=[&](int idx){
        if(!rivalStartedUnmatchedStop(idx))return false;
        const auto*experience=experienceFor(idx);
        return !experience->pit_entry_gap_ms||
            (*experience->pit_entry_gap_ms>0&&*experience->pit_entry_gap_ms<=kCoverGapMs);
    };
    const double aheadPace=rivalPaceMs(rivalAhead_);
    const double behindPace=rivalPaceMs(rivalBehind_);
    const double defensivePace=behindPace>0?behindPace:aheadPace;
    // Gaps to the two rivals (negative = unknown), for the current stint's
    // targets: a gap is time in hand, or time to find, over the laps left.
    double gapBehindMs=-1.0,gapAheadMs=-1.0;
    if(player&&timing_){
        if(const auto*b=findCar(*timing_,rivalBehind_))gapBehindMs=(double)b->gap_ms-player->gap_ms;
        if(const auto*a=findCar(*timing_,rivalAhead_))gapAheadMs=(double)player->gap_ms-a->gap_ms;
    }
    double attackingPace=0.0;
    if(aheadPace>0&&behindPace>0)attackingPace=std::min(aheadPace,behindPace);
    else attackingPace=std::max(aheadPace,behindPace);

    // A pace-justified switch is called now. Otherwise the scheduled switch,
    // or failing that the forecast, gives the heads-up.
    if(!forecast.empty()||switchSet||scheduledCategory>=0){
        const int nowRain=forecast.empty()?0:forecast.front().rain_percentage;
        StrategyWeatherDecision weather;
        weather.recommendation=fittedCategory==kSlick?"stay_dry":"stay_wet";
        weather.target_compound=categoryCompound(fittedCategory);
        weather.reason="no_crossover_forecast";
        weather.forecast_weather=session_->weather;weather.rain_percentage=nowRain;
        auto describeSet=[&](const TyreSet* set){
            if(!set)return;
            weather.lap_delta_ms=set->lap_delta_ms;weather.set_wear=set->wear;
        };
        auto prepare=[&](int target){
            return target==kSlick?"prepare_slicks":target==kInter?"prepare_intermediates":"prepare_wets";
        };
        double likelihood=1.0;
        bool forecastCall=false;
        if(switchSet){
            weather.recommendation=prepare(switchCategory);
            weather.target_compound=categoryCompound(switchCategory);
            weather.reason="faster_tyre_available";
            weather.crossover_lap=out.lap_num;
            describeSet(switchSet);
        }else{
            if(forecastSample){
                const int target=forecastCategory;
                weather.forecast_weather=forecastSample->weather;weather.rain_percentage=forecastSample->rain_percentage;
                weather.minutes_until_change=forecastSample->time_offset;
                weather.crossover_lap=forecastLap;
                weather.recommendation=prepare(target);
                weather.target_compound=categoryCompound(target);
                weather.reason=forecastReason(target);
                const double chance=std::clamp(forecastSample->rain_percentage/100.0,0.0,1.0);
                likelihood=std::max(.35,target>fittedCategory?chance:1.0-chance);
                describeSet(representativeSet(target));
                forecastCall=true;
            }
            // The plans' scheduled switch leads when it comes from what the
            // track and the field are doing rather than the forecast alone.
            if(scheduledCategory>=0&&(!forecastCall||scheduledCategory!=forecastCategory||scheduledLap<forecastLap)){
                weather.recommendation=prepare(scheduledCategory);
                weather.target_compound=categoryCompound(scheduledCategory);
                weather.crossover_lap=scheduledLap;
                weather.reason=scheduledReason;
                if(scheduledReason=="conditions_trend"||scheduledReason=="rivals_switched"){
                    weather.minutes_until_change=std::max(0,(int)std::round((scheduledLap-out.lap_num)*lapDuration/60000.0));
                    likelihood=scheduledReason=="rivals_switched"?.95:.9;
                }
                describeSet(representativeSet(scheduledCategory));
                forecastCall=true;
            }
            // The weather now suggests other tyres, but pace says stay.
            if(!forecastCall&&nowCategory!=fittedCategory){
                const TyreSet* alternative=representativeSet(nowCategory);
                weather.reason=!alternative?"no_set_for_conditions":
                    alternative->lap_delta_ms>=0?"current_tyre_still_faster":"switch_not_worth_pit_loss";
                describeSet(alternative);
            }
        }
        // Pace calls come from observed game deltas; forecasts lose confidence
        // with accuracy, horizon and rain chance.
        weather.confidence=switchSet?.90:(session_->forecast_accuracy==0 ? .86 : .62)*
            std::max(.45,1.0-weather.minutes_until_change/90.0)*likelihood;
        out.weather_strategy=weather;
    }

    if(neutralised&&!redFlag_&&player&&timing_){
        std::vector<NeutralCarState> basis=frozenNeutralCars_;
        if(basis.empty())for(const auto&car:timing_->cars)basis.push_back({car.idx,car.position,car.lap_num,
            (double)car.gap_ms,car.pit_status,car.num_pit_stops,car.result_status});
        const auto playerBasis=std::find_if(basis.begin(),basis.end(),[&](const auto&car){return car.idx==player->idx;});
        const double playerGap=playerBasis!=basis.end()?playerBasis->gap_ms:player->gap_ms;
        const int playerLapNum=playerBasis!=basis.end()?playerBasis->lap_num:player->lap_num;
        const int playerPosition=playerBasis!=basis.end()&&playerBasis->position>0?playerBasis->position:player->position;
        const bool playerGapValid=playerPosition==1||playerGap>0;
        const double lapWindow=playerLap>0?playerLap:90000.0;
        int rivalsBoxing=0;double queueLoss=0;
        auto teamFor=[&](int idx){if(participants_)for(const auto&driver:participants_->drivers)if(driver.idx==idx)return driver.team_id;return -1;};
        const int playerTeam=teamFor(player->idx);
        for(const auto&car:timing_->cars){
            if(car.idx==player->idx||car.result_status!=2||car.pit_status==0)continue;
            ++rivalsBoxing;queueLoss+=350.0;
            if(playerTeam>=0&&teamFor(car.idx)==playerTeam)queueLoss+=2500.0;
        }
        queueLoss=std::min(queueLoss,5000.0);
        auto projectedPosition=[&](double playerCost){
            int position=1;
            for(const auto&car:basis){
                if(car.idx==player->idx||car.result_status!=2||car.position<=0||retiredCars_.count(car.idx))continue;
                // Leader deltas order cars within one racing lap. Lap numbers
                // alone mislabel a car that has just crossed the line, so they
                // only rule out cars that are genuinely a lap or more apart;
                // those keep their race order whatever either car does.
                const double interval=car.gap_ms-playerGap;
                const bool gapValid=playerGapValid&&(car.position==1||car.gap_ms>0);
                const bool contested=gapValid&&std::abs(car.lap_num-playerLapNum)<=1&&
                    std::abs(interval)<lapWindow;
                if(!contested){if(car.position<playerPosition)++position;continue;}
                double rivalCost=0;
                const auto live=findCar(*timing_,car.idx);
                auto exp=rivalExperience_.find(car.idx);
                const bool boxing=(live&&live->pit_status!=0&&
                        !(exp!=rivalExperience_.end()&&exp->second.penalty_visit))||
                    (neutralisationStartLap_>0&&exp!=rivalExperience_.end()&&
                     exp->second.last_pit_lap>=neutralisationStartLap_);
                // A rival's stop under the same neutralisation costs what ours does.
                if(boxing)rivalCost=effectivePitLoss;
                if(car.gap_ms+rivalCost<playerGap+playerCost)++position;
            }
            return position;
        };
        const int remainingLaps=std::max(0,out.total_laps-out.lap_num);
        const int usefulFreshLaps=!agg.empty()?std::min(remainingLaps,tyreLife(agg.front())):0;
        const double recoverable=fresh*usefulFreshLaps;
        const int waitLaps=std::clamp(out.laps_until_cliff-1,1,3);
        const double degradationCost=waitLaps*std::max(0.0,out.limiting_wear_per_lap-1.0)*120.0;
        const double boxNowCost=effectivePitLoss+queueLoss-recoverable;
        const double boxLaterRecoverable=fresh*std::max(0,usefulFreshLaps-waitLaps);
        const double boxLaterCost=pit.total_ms+degradationCost-boxLaterRecoverable;
        const double advantage=boxLaterCost-boxNowCost;
        const int boxPosition=projectedPosition(effectivePitLoss+queueLoss);
        const int stayPosition=projectedPosition(0);
        const int laterPosition=projectedPosition(pit.total_ms);
        // Tyres at the cliff only force a stop if the race outlasts them.
        const bool stopDue=out.laps_until_cliff<=2&&remainingLaps>out.laps_until_cliff;
        // Required stops = 0 disables the compound rule, as for the plans.
        const bool dryCompoundRequired=minimumStops_>0&&!wet&&usedDryVisualCompounds_.size()<2&&
            std::any_of(agg.begin(),agg.end(),[&](const auto&set){return set.visual_compound!=status_->visual_compound;});
        // A stop is still owed when the rules or the tyres demand one before
        // the flag. Only then is "later" a real alternative to compare with;
        // otherwise boxing is compared with not stopping at all.
        const int lifeSlack=std::max(3,fittedLife*15/100);
        const bool tyresReachFlag=out.laps_until_cliff+lifeSlack>=remainingLaps;
        const bool stopOwed=minimumStops_-completedStops_>0||dryCompoundRequired||!tyresReachFlag;
        // The position frozen at deployment: the live one moves with the stop.
        const bool freeStop=boxPosition<=playerPosition&&remainingLaps>=3;
        // A change of tyre type the plans already schedule a few laps on is
        // cheaper taken now: the new tyres' deficit until the planned lap
        // (their game delta on today's track, each lap early) against what
        // the neutralisation takes off the stop.
        // A tyre type that is faster already is boxed for by both plans.
        bool switchDue=switchSet!=nullptr;
        if(!switchDue&&scheduledCategory>=0&&!scheduledCons.empty()&&scheduledLap>out.lap_num){
            if(const TyreSet* next=representativeSet(scheduledCategory)){
                const int early=std::max(0,scheduledLap-(out.lap_num+1));
                const double earlyCost=std::max(0.0,(double)next->lap_delta_ms)*early;
                switchDue=earlyCost<pit.total_ms-effectivePitLoss;
            }
        }
        const bool canBox=(!agg.empty()||switchDue)&&remainingLaps>0;
        const double netGain=recoverable-effectivePitLoss-queueLoss;
        // The stop this period called for has been made once the stop count
        // passes its value at deployment, or new tyres went on since.
        const int stopsAtDeployment=playerBasis!=basis.end()&&!frozenNeutralCars_.empty()?
            playerBasis->num_pit_stops:-1;
        const bool stoppedThisPeriod=(stopsAtDeployment>=0&&player->num_pit_stops>stopsAtDeployment)||
            (neutralisationStartLap_>0&&stints_.size()>1&&currentStintStart_>=neutralisationStartLap_);
        // One stop is owed and no set would reach the flag from here, but the
        // fitted tyres last until one can: boxing now buys a second stop.
        int bestReach=0;
        for(const auto&set:agg)bestReach=std::max(bestReach,tyreLife(set)+lifeTolerance(set));
        const bool boxAddsStop=stopOwed&&!stopDue&&minimumStops_-completedStops_<=1&&
            bestReach<remainingLaps&&out.laps_until_cliff+lifeSlack>=remainingLaps-bestReach;
        bool proposedBox=false;
        std::string reason;
        if(stoppedThisPeriod)reason="stop_completed";
        else if(!canBox)reason="no_usable_set";
        else if(boxAddsStop&&!switchDue&&!freeStop&&netGain<=750.0)reason="box_now_adds_a_stop";
        else if(switchDue){proposedBox=true;reason="conditions_change_due";}
        else if(stopOwed){
            proposedBox=true;
            reason=stopDue?"tyres_at_cliff":!tyresReachFlag?"tyres_cannot_finish":
                dryCompoundRequired?"mandatory_compound_change":
                freeStop?"free_stop":"box_now_beats_box_later";
        }else if(freeStop){proposedBox=true;reason="free_stop";}
        else if(netGain>750.0){proposedBox=true;reason="fresh_tyres_repay_stop";}
        else reason="protect_track_position";
        const std::string proposed=proposedBox?"box":"stay_out";
        if(heldRecommendation.empty())heldRecommendation=proposed;
        else if(proposed!=heldRecommendation){
            const bool strongSwitch=stoppedThisPeriod||!canBox||(boxAddsStop&&!switchDue)||
                (proposed=="box"&&(stopOwed||switchDue||freeStop||netGain>1500.0))||
                (proposed=="stay_out"&&netGain<-1500.0);
            if(strongSwitch)heldRecommendation=proposed;
            else reason="decision_held_by_hysteresis";
        }
        std::optional<int> lapsToRecover;
        if(fresh>0)lapsToRecover=(int)std::ceil(effectivePitLoss/fresh);
        StrategyNeutralisation decision;
        decision.kind=session_->safety_car_status==1?"safety_car":"virtual_safety_car";
        decision.recommendation=heldRecommendation;decision.reason=reason;
        decision.normal_pit_loss_ms=pit.total_ms;decision.effective_pit_loss_ms=effectivePitLoss;
        decision.queue_loss_ms=queueLoss;decision.recoverable_time_ms=recoverable;
        decision.net_time_ms=recoverable-effectivePitLoss-queueLoss;
        decision.box_now_cost_ms=boxNowCost;decision.box_later_cost_ms=boxLaterCost;
        decision.box_now_advantage_ms=advantage;decision.box_later_lap=std::min(out.total_laps,out.lap_num+waitLaps);
        decision.current_position=player->position;
        decision.projected_box_position=boxPosition;decision.projected_stay_position=stayPosition;
        decision.projected_later_box_position=laterPosition;
        decision.positions_lost=std::max(0,boxPosition-player->position);
        decision.rivals_boxing=rivalsBoxing;
        decision.decision_lap=neutralisationStartLap_>0?neutralisationStartLap_:out.lap_num;
        decision.data_age_s=out.data_age_s;decision.position_basis="deployment_gaps";
        decision.confidence=std::clamp(out.confidence-(frozenNeutralCars_.empty() ? .12 : 0.0),.20,.98);
        decision.laps_to_recover=lapsToRecover;
        {
            char text[64];
            std::snprintf(text,sizeof text,"%s pit loss reduced by %.1f seconds",
                session_->safety_car_status==1?"SC":"VSC",(pit.total_ms-effectivePitLoss)/1000.0);
            decision.factors.push_back({"pit_loss_discount",text,effectivePitLoss-pit.total_ms});
        }
        decision.factors.push_back({"pit_queue","Estimated pit-lane and team stacking delay",queueLoss});
        decision.factors.push_back({"fresh_tyre_gain","Estimated remaining fresh-tyre gain",-recoverable});
        decision.factors.push_back({"delay_cost","Cost of waiting for the planned stop",boxLaterCost-boxNowCost});
        out.neutralisation=std::move(decision);
    }

    int first=(conservativeFresh>500&&conservativeFresh*out.laps_until_cliff>effectivePitLoss)
        ?std::max(out.lap_num+1,out.lap_num+(int)std::ceil(effectivePitLoss/conservativeFresh))
        :out.cliff_lap;
    // The tyre estimates move a lap either way from one lap to the next;
    // a stop already planned only moves for a change of two laps or more.
    auto steady=[&](size_t plan,int value){
        int&held=heldStops[plan];
        if(held>out.lap_num&&value>out.lap_num&&std::abs(value-held)<=1)return held;
        held=value;
        return value;
    };
    first=steady(0,first);
    // A stop placed by tyre life may let the fitted set run to the flag a
    // few laps past it; a stop forced below (red flag, cover, SC/VSC box,
    // a faster tyre type) is taken where it is.
    const int lifeRunOn=std::max(3,fittedLife*15/100);
    const int naturalFirst=first;
    // Under a red flag the tyre change is free: a stop still to come is taken now.
    const auto freeChange=[&](int planned){
        return redFlag_&&out.total_laps-planned>3?out.lap_num+1:planned;
    };
    first=freeChange(first);
    if(rivalStopNeedsCover(rivalBehind_))
        first=out.lap_num+1;
    if(out.neutralisation&&out.neutralisation->recommendation=="box")first=out.lap_num+1;
    if(switchSet)first=out.lap_num+1;
    const int completedStops=completedStops_;
    // A stop the rules still demand: required stops not yet made, or only
    // one dry compound used so far when the compound rule applies.
    const bool stopStillOwed=minimumStops_-completedStops>0||
        (!wet&&minimumStops_>0&&usedDryVisualCompounds_.size()<2);
    const bool consByLife=first==naturalFirst&&first>=out.cliff_lap-1;
    RawPlan cp=buildPlan(format_,out.lap_num,out.total_laps,first,status_->tyre_compound,status_->visual_compound,cons,wearLimitLap,
                         consByLife?lifeRunOn:3,consByLife&&stopStillOwed);
    auto futureCons=futureWith(cons,cp.stints.front().lapCount);
    enforceMinimumStops(format_,cp,futureCons,std::max(0,minimumStops_-completedStops),currentStintStart_);
    const int aggLeft=std::max(0,(int)std::floor((cliff-out.limiting_wear)/(out.limiting_wear_per_lap*1.2)));
    // Attack pushes, wearing the tyres about a fifth faster: its life too.
    int aggCliff=std::min(out.cliff_lap,out.lap_num+aggLeft);
    if(fittedLeft>=0)aggCliff=std::min(aggCliff,out.lap_num+(int)std::floor(fittedLeft/1.2));
    // The economic stop puts the fastest set on for the rest of the race, as
    // soon as it can last that long; only worth it if that set's gain over the
    // fitted one, held to the flag, repays the stop.
    int econ=!agg.empty()?std::max(out.lap_num+1,out.total_laps-tyreLife(agg.front())):aggCliff;
    // That gain is not held: a faster compound also wears out sooner, and
    // gives its advantage back lap by lap. What a compound loses per lap of
    // life is read off the game's own deltas where the player has two sets of
    // it at different stages of life (the fitted set counts); otherwise a
    // typical loss over the compound's life is assumed.
    auto lossPerLap=[&](int compound,int usableLife){
        const TyreSet* newest=nullptr;const TyreSet* oldest=nullptr;
        if(setDeltasCurrent)for(const auto&s:tyreSets_->sets){
            if(s.actual_compound!=compound||s.life_span<=0)continue;
            if(!newest||s.life_span>newest->life_span)newest=&s;
            if(!oldest||s.life_span<oldest->life_span)oldest=&s;
        }
        if(newest&&oldest&&newest->life_span-oldest->life_span>=3){
            const double rate=double(oldest->lap_delta_ms-newest->lap_delta_ms)/(newest->life_span-oldest->life_span);
            if(rate>0)return std::clamp(rate,5.0,400.0);
        }
        return 2500.0/std::max(1,usableLife);
    };
    const double fittedLossPerLap=lossPerLap(status_->tyre_compound,fittedLife);
    auto gainToFlag=[&](const TyreSet&set,int laps){
        if(!setDeltasCurrent)return 0.0;
        const double fade=lossPerLap(set.actual_compound,std::max(set.usable_life,set.life_span))-fittedLossPerLap;
        return (fittedDelta-set.lap_delta_ms)*laps-fade*laps*(laps-1)/2.0;
    };
    if(agg.empty()||gainToFlag(agg.front(),out.total_laps-econ)<pit.total_ms)econ=aggCliff;
    const int aggNatural=steady(1,std::min(aggCliff,econ));
    int aggressiveFirst=freeChange(aggNatural);
    if(rivalStartedUnmatchedStop(rivalAhead_)&&out.laps_until_cliff>2)
        aggressiveFirst=std::max(aggressiveFirst,out.lap_num+2);
    if(out.neutralisation&&out.neutralisation->recommendation=="box")aggressiveFirst=out.lap_num+1;
    if(switchSet)aggressiveFirst=out.lap_num+1;
    // Attack's economic stop is chosen for the set it puts on, so only its
    // life-limited stop runs on to the flag.
    const bool aggByLife=aggressiveFirst==aggNatural&&aggNatural==aggCliff&&econ>=aggCliff;
    RawPlan ap=buildPlan(format_,out.lap_num,out.total_laps,aggressiveFirst,status_->tyre_compound,status_->visual_compound,agg,
                         out.lap_num+aggLeft+1,aggByLife?std::max(3,(int)std::floor(lifeRunOn/1.2)):3,
                         aggByLife&&stopStillOwed);
    auto futureAgg=futureWith(agg,ap.stints.front().lapCount);
    if(ap.stops<=cp.stops&&!ap.stints.empty()){
        // An extra stop attacks only if fresh tyres win it back. Their gain
        // grows with the age of the tyres they replace, at what the stint's
        // own compound loses per lap (not the gap to a faster compound, which
        // is no sign of wear); splitting a stint of L laps in half then
        // recovers about rate*(L/2)^2. Short stints are not worth a stop.
        size_t longest=ap.stints.size()>1?1:0;
        for(size_t i=longest+1;i<ap.stints.size();++i)
            if(ap.stints[i].lapCount>ap.stints[longest].lapCount)longest=i;
        int stintLife=fittedLife;
        for(const auto&set:futureAgg)if(set.idx==ap.stints[longest].setIdx)
            stintLife=std::max(set.usable_life,set.life_span);
        const double rate=lossPerLap(ap.stints[longest].actual,stintLife);
        const double half=ap.stints[longest].lapCount/2.0;
        const double margin=heldExtraStop?0.85:1.15;
        const int before=ap.stops;
        if(rate*half*half>=pit.total_ms*margin)ap=forceExtra(format_,ap,futureAgg,std::nullopt,false,4);
        heldExtraStop=ap.stops>before;
    }else heldExtraStop=false;
    // The required stops bind Attack as they bind Defend. Its extra stop is
    // the optional one above, kept only when fresh tyres repay it: demanding
    // one regardless re-planned a stop two laps ahead on every lap.
    if(minimumStops_>0)enforceMinimumStops(format_,ap,futureAgg,std::max(0,minimumStops_-completedStops),currentStintStart_);
    if(!wet&&minimumStops_>0){enforceDryCompoundRule(format_,cp,futureCons,usedDryVisualCompounds_);enforceDryCompoundRule(format_,ap,futureAgg,usedDryVisualCompounds_);}

    // A scheduled switch replaces both plans: the fitted type runs to the
    // switch lap, stopping before it only if the tyres will not last, and the
    // new type's sets run from there to the flag. Defend stops on the switch
    // lap; Attack a lap earlier, to have the new tyres first. Under a Safety
    // Car or VSC that calls the box, both take the cheap stop for the switch.
    if(scheduledCategory>=0&&!scheduledCons.empty()){
        auto scheduledPlan=[&](int switchLap,int cliffLap,const std::vector<TyreSet>&now,const std::vector<TyreSet>&later){
            // Tyres a few laps short of the switch are run to it, as past their
            // life anywhere else: a stop for a set that would do only those
            // laps before the conditions change costs more than they lose.
            const int tolerance=std::max(3,fittedLife*15/100);
            const int firstPit=cliffLap<switchLap-tolerance?std::max(out.lap_num+1,cliffLap):switchLap;
            RawPlan plan=buildPlan(format_,out.lap_num,switchLap,firstPit,
                                   status_->tyre_compound,status_->visual_compound,now,wearLimitLap);
            auto&bridge=plan.stints.back();
            bridge.last=false;bridge.pitLap=switchLap;
            appendStints(format_,plan,switchLap,out.total_laps,later);
            return plan;
        };
        const bool boxNow=out.neutralisation&&out.neutralisation->recommendation=="box";
        const int defendLap=boxNow?out.lap_num+1:scheduledLap;
        const int attackLap=boxNow?out.lap_num+1:std::max(out.lap_num+1,scheduledLap-1);
        cp=scheduledPlan(defendLap,out.cliff_lap,cons,scheduledCons);
        // Before a change of conditions Attack has nothing to push for on the
        // fitted tyres, so both plans run them to the same limit.
        ap=scheduledPlan(attackLap,out.cliff_lap,agg,scheduledAgg);
        enforceMinimumStops(format_,cp,scheduledCons,std::max(0,minimumStops_-completedStops),currentStintStart_);
        enforceMinimumStops(format_,ap,scheduledAgg,std::max(0,minimumStops_-completedStops),currentStintStart_);
        futureCons.insert(futureCons.end(),scheduledCons.begin(),scheduledCons.end());
        futureAgg.insert(futureAgg.end(),scheduledAgg.begin(),scheduledAgg.end());
    }

    const auto completedLaps=includeHistory?raceHistory_.laps():
        std::array<const StrategyRaceHistory::Lap*,StrategyRaceHistory::MAX_LAPS+1>{};
    auto display=[&](const RawPlan& raw,bool aggressive){
        const size_t planIndex=aggressive?1:0;
        StrategyPlan plan;
        plan.stops=raw.stops;
        plan.mode=aggressive?"attacking":"defensive";
        plan.target_idx=aggressive?rivalAhead_:rivalBehind_;
        plan.target_name=plan.target_idx>=0?driverName(participants_,plan.target_idx):"No active rival";
        plan.reason=plan.target_idx>=0?(aggressive?"close_or_pass_scored_rival":"protect_from_scored_rival"):
            "manage_tyre_life_and_race_distance";
        plan.confidence=out.confidence;
        plan.legal=raw.legal;plan.legality_reason=raw.legalityReason;
        plan.requires_compound_change=raw.requiresCompoundChange;
        const int opening=currentStintStart_>0?currentStintStart_:std::max(1,out.lap_num-status_->tyre_age_laps);
        // The attacking plan must repay only the stops it adds over the
        // defensive plan, spread across the laps left to do it in.
        const int extraStops=std::max(0,ap.stops-cp.stops);
        const double offset=aggressive&&extraStops>0?
            extraStops*pit.total_ms/std::max(1,out.total_laps-out.lap_num):0;
        const double rivalTarget=aggressive?attackingPace:defensivePace;
        const auto& availableSets=aggressive?futureAgg:futureCons;
        auto targetFor=[&](const RawStint&s,size_t i){
            if(!validRaceLapMs((int)playerLap))return 0.0;
            if(i==0){
                // Staying ahead of the car behind allows its pace plus the
                // gap spread over the laps left in the stint; catching the car
                // ahead needs its pace less that share. At most a second a
                // lap either way, and never slower than the player's own pace.
                const int end=s.last?out.total_laps:s.pitLap;
                const int lapsLeft=std::max(1,end-out.lap_num+1);
                const auto share=[&](double gap){return gap>0?std::min(1000.0,gap/lapsLeft):0.0;};
                const double defend=behindPace>0?behindPace+share(gapBehindMs):aheadPace;
                double target=defend;
                if(aggressive&&aheadPace>0){
                    target=aheadPace-share(gapAheadMs);
                    if(behindPace>0)target=std::min(target,defend);
                }
                target=target>0?std::min(target,playerLap):playerLap;
                return std::max(60000.0,target-offset);
            }
            for(const auto&set:availableSets)if((s.setIdx>=0&&set.idx==s.setIdx)||
                                      (s.setIdx<0&&set.actual_compound==s.actual)){
                const double reference=scheduledCategory>=0&&
                    tyreCategory(set.actual_compound)==scheduledCategory?scheduledBestDelta:fittedDelta;
                double estimate=playerLap+set.lap_delta_ms-reference-offset;
                if(rivalTarget>0)estimate=std::min(estimate,rivalTarget-offset);
                return std::max(60000.0,estimate);
            }
            return 0.0;
        };
        if(!stints_.empty()&&!raw.stints.empty()){
            int end=raw.stints[0].last?out.total_laps:raw.stints[0].pitLap;
            currentExpected[planIndex]=std::max(1,end-opening+1);
        }
        double raceCum=0;
        auto rows=[&](int start,int end,double req,bool post,bool pre){
            std::vector<StrategyLapTarget> values;
            double cum=0;
            const int first=includeHistory?start:std::max(start,out.lap_num);
            const int last=includeHistory?end:std::min(end,out.lap_num);
            for(int n=first;n>0&&n<=last&&n<=StrategyRaceHistory::MAX_LAPS;++n){
                double lapBase=req;
                const auto* completed=completedLaps[n];
                if(n<out.lap_num)lapBase=completed?completed->required_base_ms[planIndex]:0.0;
                StrategyLapTarget row;
                row.lap_num=n;
                row.required_ms=lapBase>0?lapBase+(includeHistory&&post&&n==start?pit.outlap_ms:0)+
                    (includeHistory&&pre&&n==end?pit.inlap_ms+pit.stationary_ms():0):0;
                if(n<out.lap_num&&completed&&completed->actual_ms>0){
                    row.has_actual=true;
                    row.actual_ms=completed->actual_ms;
                    if(row.required_ms>0){
                        row.delta_lap_ms=row.actual_ms-row.required_ms;
                        cum+=row.delta_lap_ms;
                        raceCum+=row.delta_lap_ms;
                    }
                    row.delta_stint_ms=cum;
                    row.delta_total_ms=raceCum;
                }
                values.push_back(row);
            }
            return values;
        };
        for(size_t k=0;includeHistory&&k+1<stints_.size();++k){
            const auto&ps=stints_[k];
            int end=stints_[k+1].start_lap-1;
            if(end<ps.start_lap)continue;
            StrategyStint stint;
            stint.compound_name=tyreName(format_,ps.actual_compound);stint.actual_compound=ps.actual_compound;
            stint.visual_compound=ps.visual_compound;stint.stint_number=(int)plan.stints.size()+1;
            stint.start_lap=ps.start_lap;stint.end_lap=end;
            stint.expected_laps=ps.expected_laps[planIndex]>0?ps.expected_laps[planIndex]:end-ps.start_lap+1;
            stint.actual_laps=end-ps.start_lap+1;
            stint.rows=rows(stint.start_lap,stint.end_lap,0,k>0,true);
            plan.stints.push_back(std::move(stint));
        }
        const bool pitted=completedStops_>0;
        for(size_t i=0;i<raw.stints.size();++i){
            const auto&rs=raw.stints[i];
            StrategyStint stint;
            stint.compound_name=rs.name;stint.actual_compound=rs.actual;stint.visual_compound=rs.visual;
            stint.stint_number=(int)plan.stints.size()+1;
            // Adjacent stints must partition the race; the pit lap belongs to
            // the outgoing stint and must not be displayed/count toward Δ twice.
            stint.start_lap=i==0?opening:rs.startLap+1;
            stint.end_lap=rs.last?out.total_laps:rs.pitLap;
            stint.expected_laps=i==0?std::max(1,stint.end_lap-stint.start_lap+1):rs.lapCount;
            stint.is_last=rs.last;
            const double target=targetFor(rs,i);
            stint.rows=rows(stint.start_lap,stint.end_lap,target,i==0?pitted:true,!rs.last);
            for(const auto&row:stint.rows)if(row.has_actual)++stint.actual_laps;
            plan.stints.push_back(std::move(stint));
        }
        return plan;
    };
    out.conservative=display(cp,false);
    out.aggressive=display(ap,true);
    out.explanation.push_back({"recent_degradation","Cliff uses recent completed-lap wear deltas when available",
        out.limiting_wear_per_lap});
    if(rivalBehind_>=0)out.explanation.push_back({"defensive_rival","Defensive plan targets the highest scored car behind",
        rivalThreatScore(rivalBehind_,false)});
    if(rivalAhead_>=0)out.explanation.push_back({"attacking_rival","Attacking plan targets the highest scored car ahead",
        rivalThreatScore(rivalAhead_,true)});
    if(!cp.legal||!ap.legal)out.explanation.push_back({"tyre_legality","Available physical tyre sets cannot form a fully legal plan",0});
    if(pit.estimated)out.explanation.push_back({"pit_loss_estimated","Track pit loss is not catalogued; using a generic estimate",pit.total_ms});
    if(out.data_age_s>2.0)out.explanation.push_back({"stale_data","One or more strategy inputs are stale",out.data_age_s*1000.0});

    // Warnings: same thresholds and priority ordering as the two former UIs.
    const double left=(wears[0]+wears[2])/2,right=(wears[1]+wears[3])/2,front=(wears[0]+wears[1])/2,rear=(wears[2]+wears[3])/2,maxw=*std::max_element(wears,wears+4),diag=(wears[0]+wears[3]-wears[1]-wears[2])/2,rearImb=wears[2]-wears[3];
    struct W{std::string t,s;int p;};std::vector<W>w;
    if(maxw>out.average_wear+22){int i=(int)(std::max_element(wears,wears+4)-wears);w.push_back({std::string(names[i])+" wear far above average","danger",0});}
    auto sorted=std::vector<double>(wears,wears+4);std::sort(sorted.begin(),sorted.end(),std::greater<double>());if(maxw-sorted[1]>10){int i=(int)(std::max_element(wears,wears+4)-wears);const char* titles[]={"Front-left is the limiting tyre","Front-right is the limiting tyre","Rear-left is the limiting tyre","Rear-right is the limiting tyre"};w.push_back({titles[i],"danger",1});}
    if(std::abs(diag)>8)w.push_back({diag>0?"Front-left and rear-right wearing faster":"Front-right and rear-left wearing faster","warning",2});
    if(rear>front&&std::abs(rearImb)>8)w.push_back({rearImb>0?"Rear-left wearing faster than rear-right":"Rear-right wearing faster than rear-left","warning",2});
    if(std::abs(front-rear)>8)w.push_back({front>rear?"Front tyres wearing faster":"Rear tyres wearing faster","caution",3});
    if(std::abs(right-left)>5)w.push_back({right>left?"Right tyres wearing faster":"Left tyres wearing faster","caution",3});
    std::stable_sort(w.begin(),w.end(),[](auto&a,auto&b){return a.p<b.p;});if(w.size()>2)w.resize(2);for(auto&x:w)out.wear_warnings.push_back({x.t,x.s,x.p});

    if(player&&timing_){
        std::vector<const TimingCar*> ahead,behind;for(const auto&c:timing_->cars)if(c.result_status==2&&c.position>0&&!retiredCars_.count(c.idx)){if(c.position<player->position)ahead.push_back(&c);else if(c.position>player->position)behind.push_back(&c);}std::sort(ahead.begin(),ahead.end(),[](auto*a,auto*b){return a->position>b->position;});std::sort(behind.begin(),behind.end(),[](auto*a,auto*b){return a->position<b->position;});
        const int ac=std::min(3,(int)ahead.size()),bc=std::min(3,(int)behind.size());ahead.resize(std::min((int)ahead.size(),ac+std::max(0,3-bc)));behind.resize(std::min((int)behind.size(),bc+std::max(0,3-ac)));std::reverse(ahead.begin(),ahead.end());
        auto addPos=[&](const TimingCar&c,std::string role,bool immediate){double gap=role=="ahead"?player->gap_ms-c.gap_ms:role=="behind"?c.gap_ms-player->gap_ms:0;int trend=immediate?(role=="ahead"?aheadTrend_:role=="behind"?behindTrend_:-1):-1;out.positions.push_back({c.idx,driverName(participants_,c.idx),liveryColor(participants_,c.idx),role,c.position,c.pit_status,c.num_pit_stops,gap,trend,immediate});};
        for(size_t i=0;i<ahead.size();++i)addPos(*ahead[i],"ahead",i+1==ahead.size());addPos(*player,"player",false);for(size_t i=0;i<behind.size();++i)addPos(*behind[i],"behind",i==0);
        auto addRival=[&](int idx,const char*dir){
            if(idx<0)return;const auto*c=findCar(*timing_,idx);
            if(!c||c->result_status!=2||retiredCars_.count(idx))return;
            const bool isAhead=std::string(dir)=="ahead";
            StrategyRival rival;
            rival.idx=idx;rival.name=driverName(participants_,idx);rival.direction=dir;
            rival.position=c->position;rival.result_status=c->result_status;
            rival.gap_ms=isAhead?player->gap_ms-c->gap_ms:c->gap_ms-player->gap_ms;
            rival.threat_score=rivalThreatScore(idx,isAhead);rival.pace_ms=rivalPaceMs(idx);
            rival.pace_delta_ms=rival.pace_ms>0&&playerLap>0?rival.pace_ms-playerLap:0;
            if(auto it=rivalExperience_.find(idx);it!=rivalExperience_.end()){
                const auto&experience=it->second;
                rival.tyre_age_laps=std::max(0,experience.tyre_age_laps);
                rival.actual_compound=experience.tyre_compound;rival.visual_compound=experience.visual_compound;
                rival.last_pit_lap=experience.last_pit_lap;
                if(experience.recent_laps.size()>=2){
                    const auto&last=experience.recent_laps.back();
                    const auto&previous=experience.recent_laps[experience.recent_laps.size()-2];
                    rival.closing_ms_per_lap=closingMs(previous.relative_gap_ms,last.relative_gap_ms);
                }
                if(isAhead?rivalStartedUnmatchedStop(idx):rivalStopNeedsCover(idx))
                    rival.pit_reaction=isAhead?"extend_for_overcut":"cover_stop";
            }
            out.rivals.push_back(std::move(rival));
        };addRival(rivalAhead_,"ahead");addRival(rivalBehind_,"behind");
        auto age=[&](int idx){auto it=rivalExperience_.find(idx);return it==rivalExperience_.end()?0:std::max(0,it->second.tyre_age_laps);};
        if(!neutralised&&!redFlag_){
            if(const auto*b=findCar(*timing_,rivalBehind_);b&&
               rivalStopNeedsCover(b->idx)&&out.laps_until_cliff>1){
                const double gap=b->gap_ms-player->gap_ms;
                out.call=StrategyCall{"cover",b->idx,driverName(participants_,b->idx),gap,
                    1,"rival_behind_has_pitted",out.lap_num};
            }
            if(!out.call)if(const auto*a=findCar(*timing_,rivalAhead_);a&&
               rivalStartedUnmatchedStop(a->idx)&&out.laps_until_cliff>2){
                const double gap=player->gap_ms-a->gap_ms;
                out.call=StrategyCall{"overcut",a->idx,driverName(participants_,a->idx),gap,
                    1,"rival_ahead_has_pitted",out.lap_num};
            }
            if(!out.call&&pitCallActionable)if(const auto*a=findCar(*timing_,rivalAhead_)){
                double gap=player->gap_ms-a->gap_ms;
                // Both cars pay the pit loss, so the undercut has only the gap
                // to make up, at the fresh tyres' gain per lap, before the
                // rival answers. It needs a stop still in the plan, and a
                // rival on used tyres who has not just stopped.
                int cross=fresh>0?(int)std::ceil(gap/fresh):999;
                const int rivalAge=age(a->idx);
                // An undercut brings the next planned stop forward a few laps;
                // it is not a stop twenty laps early that the plan cannot
                // carry. The stop must be near, and the fresh set must last
                // the stint after it from here.
                constexpr int kUndercutWindowLaps=8;
                bool stopNear=false;
                for(const RawPlan* plan:{&cp,&ap}){
                    if(plan->stints.size()<2||plan->stints.front().last)continue;
                    const int stop=plan->stints.front().pitLap;
                    const auto&after=plan->stints[1];
                    const int afterEnd=after.last?out.total_laps:after.pitLap;
                    if(stop-out.lap_num<=kUndercutWindowLaps&&!agg.empty()&&
                       afterEnd-out.lap_num<=tyreLife(agg.front())+lifeTolerance(agg.front()))stopNear=true;
                }
                if(gap>0&&gap<5000&&fresh>200&&cross<=3&&stopNear&&
                   rivalAge>=5&&rivalAge>=status_->tyre_age_laps-2)
                    out.call=StrategyCall{"undercut",a->idx,driverName(participants_,a->idx),gap,cross,
                        "fresh_tyre_crossover_before_rival",out.lap_num};
            }
        }
    }

    // Finalize past records once. Current-lap records remain live, then become
    // immutable when the next lap starts, which keeps playback/seek history stable.
    for(auto&record:decisions)if(!record.actual_position&&out.lap_num>record.lap_num&&player){
        if(record.event=="neutralisation"){
            const bool stopped=player->num_pit_stops>record.start_num_pit_stops;
            if(!stopped&&neutralised&&out.lap_num<=record.lap_num+1)continue;
            record.actual_position=player->position;
            record.followed=record.recommendation=="box"?stopped:!stopped;
            if(*record.followed)record.successful=player->position<=record.projected_position;
        }else{
            record.actual_position=player->position;
            const auto* actual=raceHistory_.find(record.lap_num);
            const double required=actual?actual->required_base_ms[record.recommendation=="attack"?1:0]:0;
            if(actual&&actual->actual_ms>0&&required>0){
                record.followed=actual->actual_ms<=required*1.01;
                record.successful=*record.followed||player->position<=record.start_position;
            }
        }
    }
    if(player){
        auto upsert=[&](StrategyDecisionRecord record){
            auto existing=std::find_if(decisions.begin(),decisions.end(),[&](const auto&value){
                return value.event==record.event&&value.lap_num==record.lap_num;});
            if(existing==decisions.end())decisions.push_back(std::move(record));
            else if(!existing->actual_position){
                // Allow the current recommendation to evolve, but keep the
                // original position/stop baseline used to evaluate it later.
                existing->recommendation=std::move(record.recommendation);
                existing->reason=std::move(record.reason);
                existing->target_idx=record.target_idx;
                existing->target_name=std::move(record.target_name);
                existing->projected_position=record.projected_position;
            }
        };
        StrategyDecisionRecord lapDecision;
        lapDecision.event="lap_plan";lapDecision.lap_num=out.lap_num;lapDecision.session_time=out.session_time;
        lapDecision.recommendation=out.call&&(out.call->kind=="undercut"||out.call->kind=="overcut")?"attack":"defend";
        lapDecision.reason=out.call?out.call->reason:"rival_adjusted_plan";
        lapDecision.target_idx=lapDecision.recommendation=="attack"?rivalAhead_:rivalBehind_;
        lapDecision.target_name=lapDecision.target_idx>=0?driverName(participants_,lapDecision.target_idx):"";
        lapDecision.start_position=player->position;lapDecision.projected_position=player->position;
        lapDecision.start_num_pit_stops=player->num_pit_stops;upsert(std::move(lapDecision));
        if(out.neutralisation){
            StrategyDecisionRecord neutral;
            neutral.event="neutralisation";neutral.lap_num=out.neutralisation->decision_lap;
            neutral.session_time=neutralisationStartTime_;neutral.recommendation=out.neutralisation->recommendation;
            neutral.reason=out.neutralisation->reason;neutral.start_position=out.neutralisation->current_position;
            neutral.projected_position=neutral.recommendation=="box"?out.neutralisation->projected_box_position:
                out.neutralisation->projected_stay_position;
            neutral.start_num_pit_stops=player->num_pit_stops;upsert(std::move(neutral));
        }
    }
    if(commit){
        neutralisationRecommendation_=heldRecommendation;
        decisionHistory_=decisions;
        if(!capturingLap_){heldFirstStop_=heldStops;heldAttackExtraStop_=heldExtraStop;}
        if(!stints_.empty())stints_.back().expected_laps=currentExpected;
    }
    out.decision_history=std::move(decisions);
    return out;
}

std::string StrategyProcessor::snapshotJson(){return writeJson(snapshot());}

StrategyProcessor::MemoryStats StrategyProcessor::memoryStats() const {
    MemoryStats stats;
    const auto stringCapacity = [](const std::string& value) {
        return value.capacity() + 1;
    };
    const auto mapCapacity = [](const auto& values) {
        using Value = typename std::decay_t<decltype(values)>::value_type;
        // std::map does not expose node allocation size. Include the stored
        // value plus a conservative three-pointer tree-node estimate.
        return values.size() * (sizeof(Value) + 3 * sizeof(void*));
    };
    const auto setCapacity = [](const auto& values) {
        using Value = typename std::decay_t<decltype(values)>::value_type;
        return values.size() * (sizeof(Value) + 3 * sizeof(void*));
    };

    const auto addBaseStrings = [&](const auto& row) {
        stats.stringCapacityBytes += stringCapacity(row.type);
        if constexpr (requires { row.ts; })
            stats.stringCapacityBytes += stringCapacity(row.ts);
    };
    if (lap_) addBaseStrings(*lap_);
    if (status_) addBaseStrings(*status_);
    if (damage_) addBaseStrings(*damage_);
    if (timing_) {
        addBaseStrings(*timing_);
        stats.cachedInputCapacityBytes += timing_->cars.capacity() * sizeof(TimingCar);
    }
    if (session_) {
        addBaseStrings(*session_);
        stats.cachedInputCapacityBytes +=
            session_->marshal_zones.capacity() * sizeof(MarshalZone) +
            session_->weather_forecast_samples.capacity() * sizeof(WeatherSample);
    }
    if (participants_) {
        stats.stringCapacityBytes += stringCapacity(participants_->type);
        stats.cachedInputCapacityBytes += participants_->drivers.capacity() * sizeof(Driver);
        for (const auto& driver : participants_->drivers)
            stats.stringCapacityBytes += stringCapacity(driver.name) +
                stringCapacity(driver.livery_color);
    }
    if (tyreSets_) {
        addBaseStrings(*tyreSets_);
        stats.cachedInputCapacityBytes += tyreSets_->sets.capacity() * sizeof(TyreSet);
    }
    if (allStatus_) {
        addBaseStrings(*allStatus_);
        stats.cachedInputCapacityBytes += allStatus_->cars.capacity() * sizeof(AllStatusCar);
    }

    stats.lapTimeEntries = lapTimes_.size();
    stats.rivalEntries = rivalExperience_.size();
    stats.wearHistoryEntries = wearHistory_.size();
    stats.frozenNeutralCarEntries = frozenNeutralCars_.size();
    stats.decisionHistoryEntries = decisionHistory_.size();
    stats.conservativePastEntries = stints_.size();
    stats.aggressivePastEntries = stints_.size();
    stats.requiredLapEntries = raceHistory_.size() * 2;
    stats.displayLapEntries = raceHistory_.size();
    stats.displayHistoryBytes = raceHistory_.retainedBytes();

    stats.containerCapacityBytes += mapCapacity(lapTimes_) +
        mapCapacity(rivalExperience_) + setCapacity(retiredCars_) +
        setCapacity(usedDryVisualCompounds_) +
        wearHistory_.capacity() * sizeof(WearSample) +
        conditionHistory_.capacity() * sizeof(ConditionSample) +
        preStopDeltas_.capacity() * sizeof(PreStopDelta) +
        pitLossSamples_.capacity() * sizeof(double) +
        frozenNeutralCars_.capacity() * sizeof(NeutralCarState) +
        decisionHistory_.capacity() * sizeof(StrategyDecisionRecord) +
        stints_.capacity() * sizeof(StintProgress);
    for (const auto& [_, experience] : rivalExperience_) {
        stats.rivalRecentLapEntries += experience.recent_laps.size();
        stats.containerCapacityBytes +=
            experience.recent_laps.capacity() * sizeof(RivalLapSample);
    }
    for (const auto& record : decisionHistory_)
        stats.stringCapacityBytes += stringCapacity(record.event) +
            stringCapacity(record.recommendation) + stringCapacity(record.reason) +
            stringCapacity(record.target_name);
    stats.stringCapacityBytes += stringCapacity(neutralisationRecommendation_);
    for (const auto& [_, byTeam] : teamColorOverrides_) {
        stats.containerCapacityBytes += mapCapacity(byTeam);
        for (const auto& [teamId, color] : byTeam) {
            (void)teamId;
            stats.stringCapacityBytes += stringCapacity(color);
        }
    }
    stats.containerCapacityBytes += mapCapacity(teamColorOverrides_);

    stats.retainedBytes = stats.cachedInputCapacityBytes +
        stats.containerCapacityBytes + stats.stringCapacityBytes + stats.displayHistoryBytes;
    return stats;
}

} // namespace tnrp
