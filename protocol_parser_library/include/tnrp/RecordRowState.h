#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <vector>

#include "tnrp/AnyRow.h"
#include "tnrp/RecordRows.h"

namespace tnrp::bin {

// The typed rows a C++ host shows, kept from records (tag 6): a record of the
// followed driver is that row whole, a per-car record (timing, all_status,
// positions) replaces its car in the table, and a per-car record without
// fields removes the car. Seed records restate every car the engine holds in
// one batch, so a batch's seeds of a per-car family replace its whole table.
// Absent fields read as `missing`.
class RecordRowState {
public:
    explicit RecordRowState(RecordMissing missing) : missing_(missing) {}

    void clear() {
        timing_ = {};
        allStatus_ = {};
        positions_ = {};
        latest_ = {};
        allStatusLatest_ = {};
        followed_ = -1;
        seeded_ = 0;
    }

    // Call after each batch's records.
    void endBatch() { seeded_ = 0; }

    // The followed driver's row the record stands for; empty for a per-car
    // record, which updates timing(), allStatus() or positions() instead.
    std::optional<AnyRow> apply(const Record& r) {
        if (r.rowType < latest_.size()) latest_[r.rowType] = r;
        if ((r.flags & kRecordSeed) && recordPerCar(r.rowType) && !(seeded_ & (1u << r.rowType))) {
            seeded_ |= 1u << r.rowType;
            if (r.rowType == 7) timing_.cars.clear();
            if (r.rowType == 9) { allStatus_.cars.clear(); allStatusLatest_ = {}; }
            if (r.rowType == 13) positions_.cars.clear();
        }
        switch (r.rowType) {
            case 1: followed_ = r.carIdx; return AnyRow(telemetryOf(r, missing_));
            case 2: followed_ = r.carIdx; return AnyRow(statusOf(r, missing_));
            case 3: followed_ = r.carIdx; return AnyRow(damageOf(r, missing_));
            case 4: followed_ = r.carIdx; return AnyRow(lapOf(r, missing_));
            case 11: followed_ = r.carIdx; return AnyRow(motionOf(r, missing_));
            case 12: followed_ = r.carIdx; return AnyRow(motionExOf(r, missing_));
            case 7:
                timing_.session_time = r.session_time;
                if (followed_ >= 0) timing_.player_idx = followed_;
                upsert(timing_.cars, r.carIdx,
                       r.present ? std::optional(timingCarOf(r, missing_)) : std::nullopt);
                return std::nullopt;
            case 9:
                allStatus_.session_time = r.session_time;
                if (r.carIdx < kCars) allStatusLatest_[r.carIdx] = r;
                upsert(allStatus_.cars, r.carIdx,
                       r.present ? std::optional(allStatusCarOf(r, missing_)) : std::nullopt);
                return std::nullopt;
            case 13:
                if (followed_ >= 0) positions_.player_idx = followed_;
                upsert(positions_.cars, r.carIdx,
                       r.present ? std::optional(positionCarOf(r, missing_)) : std::nullopt);
                return std::nullopt;
            default:
                return std::nullopt;
        }
    }

    // The followed driver whose rows the records carry; -1 before any.
    int followedDriver() const { return followed_; }
    const TimingRow& timing() const { return timing_; }
    const AllStatusRow& allStatus() const { return allStatus_; }
    const PositionsRow& positions() const { return positions_; }

    // Whether the newest record of a followed family holds the field.
    bool has(uint8_t rowType, std::string_view field) const {
        if (rowType >= latest_.size() || !latest_[rowType]) return false;
        const int index = recordFieldIndex(rowType, field);
        return index >= 0 && latest_[rowType]->has(static_cast<size_t>(index));
    }
    // Whether a car's all_status record holds the field.
    bool carHas(int car, std::string_view field) const {
        if (car < 0 || car >= kCars || !allStatusLatest_[car]) return false;
        const int index = recordFieldIndex(9, field);
        return index >= 0 && allStatusLatest_[car]->has(static_cast<size_t>(index));
    }

private:
    static constexpr int kCars = 24;

    template <class Car>
    static void upsert(std::vector<Car>& cars, int idx, std::optional<Car> car) {
        const auto at = std::lower_bound(cars.begin(), cars.end(), idx,
            [](const Car& c, int i) { return c.idx < i; });
        const bool found = at != cars.end() && at->idx == idx;
        if (!car) {
            if (found) cars.erase(at);
            return;
        }
        if (found) *at = std::move(*car);
        else cars.insert(at, std::move(*car));
    }

    RecordMissing missing_;
    TimingRow timing_;
    AllStatusRow allStatus_;
    PositionsRow positions_;
    std::array<std::optional<Record>, 16> latest_{};
    std::array<std::optional<Record>, kCars> allStatusLatest_{};
    int followed_ = -1;
    // The per-car families whose table this batch's seeds have replaced.
    uint32_t seeded_ = 0;
};

}  // namespace tnrp::bin
