#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "tnrp/BinaryRows.h"

namespace tnrp {

// Merges TNRD V6 field samples into complete records (tnrp/BinaryRows.h, tag 6),
// so hosts receive whole rows instead of patches to merge themselves.
//
// A sample overwrites the fields it carries in every row it feeds (type 7's
// drs_allowed feeds status, its drs and slm feed telemetry); an available:false
// sample withdraws all of its V6 type's fields there. The samples of one
// session time make one record per touched row and car, emitted when a sample
// of another time arrives or at flush(). Every car's timing, all_status and
// positions are assembled; the other families only for the followed driver.
class RecordAssembler {
public:
    static constexpr int kMaxCars = 32;

    struct Field {
        std::string_view name;
        double value{};
    };

    RecordAssembler() : entries_(kSlots * kMaxCars) { clear(); }

    // A new driver drops the followed families' state: their next records
    // hold only what is applied from then on (the engine seeds them).
    void setFollowedDriver(int car) {
        if (car == followed_) return;
        followed_ = car;
        const auto followedFamily = [](size_t slot) { return !bin::recordPerCar(bin::kRecordRowTypes[slot]); };
        std::erase_if(pending_, [&](uint16_t index) {
            if (!followedFamily(index / kMaxCars)) return false;
            entries_[index].pending = false;
            return true;
        });
        for (size_t slot = 0; slot < kSlots; ++slot) {
            if (!followedFamily(slot)) continue;
            for (int c = 0; c < kMaxCars; ++c) {
                entry(slot, c).record.present = 0;
                entry(slot, c).record.flags = 0;
            }
        }
        if (pending_.empty()) hasPending_ = false;
    }
    int followedDriver() const { return followed_; }

    // One sample of `v6Type` for `car` at `time`. `emit` receives the records
    // of the time before it, when `time` moves on. `flags` (kRecordSeed) is
    // carried by the records this sample touches.
    template <class Emit>
    void apply(uint8_t v6Type, int car, float time, bool withdrawn,
               std::span<const Field> fields, Emit&& emit, uint8_t flags = 0) {
        if (car < 0 || car >= kMaxCars) return;
        if (hasPending_ && time != pendingTime_) flush(emit);
        for (const Target& target : targets(v6Type)) {
            const uint8_t rowType = bin::kRecordRowTypes[target.slot];
            if (!bin::recordPerCar(rowType) && car != followed_) continue;
            Entry& e = entry(target.slot, car);
            bool touched = false;
            if (withdrawn) {
                e.record.present &= ~target.fieldMask;
                touched = true;
            }
            const auto names = bin::recordFields(rowType);
            for (const Field& field : fields) {
                for (uint64_t bits = target.fieldMask; bits; bits &= bits - 1) {
                    const size_t index = static_cast<size_t>(std::countr_zero(bits));
                    if (names[index].name != field.name) continue;
                    e.record.set(index, field.value);
                    touched = true;
                    break;
                }
            }
            if (!touched) continue;
            e.record.flags |= flags;
            if (!e.pending) {
                e.pending = true;
                pending_.push_back(static_cast<uint16_t>(target.slot * kMaxCars + car));
            }
            pendingTime_ = time;
            hasPending_ = true;
        }
    }

    // A complete row (live, V1-V5 recordings): `full` replaces the whole state
    // of its row and car, so a field it lacks is absent afterwards.
    template <class Emit>
    void replace(const bin::Record& full, Emit&& emit, uint8_t flags = 0) {
        const int slot = slotOf(full.rowType);
        const int car = full.carIdx;
        if (slot < 0 || car >= kMaxCars) return;
        if (!bin::recordPerCar(full.rowType) && car != followed_) return;
        if (hasPending_ && full.session_time != pendingTime_) flush(emit);
        Entry& e = entry(static_cast<size_t>(slot), car);
        e.record.present = full.present;
        e.record.values = full.values;
        e.record.flags |= flags;
        if (!e.pending) {
            e.pending = true;
            pending_.push_back(static_cast<uint16_t>(static_cast<size_t>(slot) * kMaxCars + car));
        }
        pendingTime_ = full.session_time;
        hasPending_ = true;
    }

    // Queues the current state of a row and car as a record of `time`, as
    // when it is restated after a seek.
    template <class Emit>
    void restate(uint8_t rowType, int car, float time, Emit&& emit, uint8_t flags) {
        const int slot = slotOf(rowType);
        if (slot < 0 || car < 0 || car >= kMaxCars) return;
        if (hasPending_ && time != pendingTime_) flush(emit);
        Entry& e = entry(static_cast<size_t>(slot), car);
        e.record.flags |= flags;
        if (!e.pending) {
            e.pending = true;
            pending_.push_back(static_cast<uint16_t>(static_cast<size_t>(slot) * kMaxCars + car));
        }
        pendingTime_ = time;
        hasPending_ = true;
    }

    // Emits the records still waiting for their time to end.
    template <class Emit>
    void flush(Emit&& emit) {
        for (const uint16_t index : pending_) {
            Entry& e = entries_[index];
            e.record.session_time = pendingTime_;
            emit(static_cast<const bin::Record&>(e.record));
            e.record.flags = 0;
            e.pending = false;
        }
        pending_.clear();
        hasPending_ = false;
    }

    // The merged state of a row and car (absent fields cleared); null for a
    // row type without records or a car out of range.
    const bin::Record* state(uint8_t rowType, int car) const {
        const int slot = slotOf(rowType);
        if (slot < 0 || car < 0 || car >= kMaxCars) return nullptr;
        return &entries_[static_cast<size_t>(slot) * kMaxCars + static_cast<size_t>(car)].record;
    }

    // Forgets every value and drops the records not yet emitted.
    void clear() {
        for (size_t slot = 0; slot < kSlots; ++slot) {
            for (int car = 0; car < kMaxCars; ++car) {
                Entry& e = entry(slot, car);
                e = {};
                e.record.rowType = bin::kRecordRowTypes[slot];
                e.record.carIdx = static_cast<uint8_t>(car);
            }
        }
        pending_.clear();
        hasPending_ = false;
    }

private:
    static constexpr size_t kSlots = std::size(bin::kRecordRowTypes);

    struct Entry {
        bin::Record record;
        bool pending{};
    };
    // A row a V6 type feeds, and which of its fields that type carries.
    struct Target {
        size_t slot{};
        uint64_t fieldMask{};
    };

    static int slotOf(uint8_t rowType) {
        for (size_t slot = 0; slot < kSlots; ++slot)
            if (bin::kRecordRowTypes[slot] == rowType) return static_cast<int>(slot);
        return -1;
    }

    static const std::vector<Target>& targets(uint8_t v6Type) {
        static const auto table = [] {
            std::array<std::vector<Target>, 256> out{};
            for (size_t slot = 0; slot < kSlots; ++slot) {
                const auto fields = bin::recordFields(bin::kRecordRowTypes[slot]);
                std::array<uint64_t, 256> masks{};
                for (size_t i = 0; i < fields.size(); ++i)
                    masks[fields[i].v6Type] |= uint64_t{1} << i;
                for (size_t type = 0; type < masks.size(); ++type)
                    if (masks[type]) out[type].push_back({slot, masks[type]});
            }
            return out;
        }();
        return table[v6Type];
    }

    Entry& entry(size_t slot, int car) {
        return entries_[slot * kMaxCars + static_cast<size_t>(car)];
    }

    std::vector<Entry> entries_;
    std::vector<uint16_t> pending_;
    float pendingTime_{};
    bool hasPending_{};
    int followed_ = -1;
};

}  // namespace tnrp
