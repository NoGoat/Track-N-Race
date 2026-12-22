#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "tnrp/rows.h"

// Binary wire format for the hot 60 Hz rows (telemetry / motion / positions /
// motion_ex). These are all-numeric, so instead of serialising them to JSON,
// widening to UTF-16 across the N-API boundary and JSON.parse-ing them in the
// renderer, the engine packs them into fixed-layout little-endian records and
// ships the raw bytes. The renderer decodes them with a DataView (see
// electron-frontend/src/renderer/src/lib/decodeBinaryBatch.ts — keep the two in sync).
//
// Layout: a batch is a concatenation of records, each `u8 tag` + fixed fields.
// `ts` is intentionally omitted (the live charts key off session_time; the only
// consumers of `ts` are the cold session/lap/timing rows, which stay JSON).
//
// Endianness: bytes are written host-native. The whole codebase already assumes
// a little-endian host (see ReadFloat in protocols/protocol.h); the decoder reads
// little-endian to match.
//
// V6 patch (tag 5): TNRD V6 playback streams each field group of the hot
// families as its own sparse patch (the JSON rows carry "_v6_type"). Such a
// patch cannot use the fixed records above, which carry every field. Layout:
//   u8 tag, u8 row type (1 telemetry, 11 motion, 12 motion_ex), u8 V6 type,
//   u8 player_idx, u8 flags (bit 0: an available:false sample), f32
//   session_time, u32 field mask (bit i: field i of v6PatchFields(V6 type)),
//   then one f64 per set bit, in field order.
// The engine merges patches into records (tnrp/RecordStream.h); no host or
// paired display receives this tag.
//
// Record (tag 6): one complete sample of a row family, merged by the engine
// (tnrp/RecordAssembler.h). Layout:
//   u8 tag, u8 row type, u8 car index, u8 flags (kRecordSeed), f32
//   session_time, u64 presence (bit i: field i of recordFields(row type)),
//   then one f32 per set bit, in field order.
// A cleared bit is a value the source never had or has withdrawn. f32 holds
// every field exactly: the game sends them as f32 or as integers below 2^24,
// except the lap-time milliseconds, which are exact up to 4.6 hours.
// Row types 7 (timing), 9 (all_status) and 13 (positions) carry one car per
// record; the others carry the followed driver.

namespace tnrp::bin {

enum Tag : uint8_t {
    kTelemetry = 1,
    kMotion    = 2,
    kPositions = 3,
    kMotionEx  = 4,
    kV6Patch   = 5,
    kRecord    = 6,
};

inline constexpr uint8_t kRevLightsPercentUnavailable = UINT8_MAX;
inline constexpr uint16_t kRevLightsBitValueUnavailable = UINT16_MAX;

inline constexpr size_t kV6PatchHeaderSize = 13;
inline constexpr size_t kV6PatchMaxFields = 4;
inline constexpr uint8_t kV6PatchUnavailable = 0x01;

struct V6PatchFields {
    std::array<std::string_view, kV6PatchMaxFields> names{};
    size_t count{};
    // The field's index, or -1 when this type's patch does not carry it.
    int indexOf(std::string_view name) const {
        for (size_t i = 0; i < count; ++i) if (names[i] == name) return static_cast<int>(i);
        return -1;
    }
};

// The fields of each V6 type a patch record carries, in wire order. Type 7's
// drs_allowed belongs to status, so a sample holding it stays JSON.
inline V6PatchFields v6PatchFields(uint8_t v6Type) {
    switch (v6Type) {
        case 1:  return {{"speed_kph"}, 1};
        case 2:  return {{"rpm", "rev_lights_pct", "rev_lights_bit_value"}, 3};
        case 3:  return {{"gear"}, 1};
        case 4:  return {{"throttle"}, 1};
        case 5:  return {{"brake"}, 1};
        case 6:  return {{"steering"}, 1};
        case 7:  return {{"drs", "slm"}, 2};
        case 8:  return {{"tyre_temp_surface_fl", "tyre_temp_surface_fr",
                          "tyre_temp_surface_rl", "tyre_temp_surface_rr"}, 4};
        case 9:  return {{"tyre_temp_inner_fl", "tyre_temp_inner_fr",
                          "tyre_temp_inner_rl", "tyre_temp_inner_rr"}, 4};
        case 10: return {{"brake_temp_fl", "brake_temp_fr",
                          "brake_temp_rl", "brake_temp_rr"}, 4};
        case 11: return {{"engine_temp"}, 1};
        case 21: return {{"g_lat", "g_long", "g_vert"}, 3};
        case 22: return {{"front_aero_height_mm", "rear_aero_height_mm"}, 2};
        default: return {};
    }
}

// The logical row a V6 type's patch updates: 1 telemetry, 11 motion,
// 12 motion_ex, or 0 for a type that has no patch record.
inline uint8_t v6PatchRowType(uint8_t v6Type) {
    if (v6Type >= 1 && v6Type <= 11) return 1;
    if (v6Type == 21) return 11;
    if (v6Type == 22) return 12;
    return 0;
}

inline std::string_view v6PatchRowName(uint8_t rowType) {
    switch (rowType) {
        case 1: return "telemetry";
        case 11: return "motion";
        case 12: return "motion_ex";
        default: return {};
    }
}

// One decoded patch. values[i] is meaningful only where mask bit i is set.
struct V6Patch {
    uint8_t rowType{};
    uint8_t v6Type{};
    uint8_t playerIdx{};
    bool unavailable{};
    float session_time{};
    uint32_t mask{};
    std::array<double, kV6PatchMaxFields> values{};
};

// ── Records ──────────────────────────────────────────────────────────────────
// Each family's fields in wire order, with the V6 data type that carries each
// one. The member names match the row structs in tnrp/rows.h, so
// tnrp/RecordRows.h converts by the same lists. Appending a field is
// compatible; reordering is not.

#define TNRP_RECORD_TELEMETRY_FIELDS(X) \
    X(speed_kph, 1) X(rpm, 2) X(rev_lights_pct, 2) X(rev_lights_bit_value, 2) X(gear, 3) \
    X(throttle, 4) X(brake, 5) X(steering, 6) X(drs, 7) X(slm, 7) \
    X(tyre_temp_surface_fl, 8) X(tyre_temp_surface_fr, 8) X(tyre_temp_surface_rl, 8) X(tyre_temp_surface_rr, 8) \
    X(tyre_temp_inner_fl, 9) X(tyre_temp_inner_fr, 9) X(tyre_temp_inner_rl, 9) X(tyre_temp_inner_rr, 9) \
    X(brake_temp_fl, 10) X(brake_temp_fr, 10) X(brake_temp_rl, 10) X(brake_temp_rr, 10) \
    X(engine_temp, 11)

#define TNRP_RECORD_STATUS_FIELDS(X) \
    X(drs_allowed, 7) X(tyre_compound, 13) X(visual_compound, 13) X(tyre_age_laps, 13) \
    X(fuel_kg, 15) X(fuel_laps, 15) X(fuel_mix, 15) X(ers_j, 16) X(ers_pct, 16) X(ers_mode, 16) \
    X(ers_harvested_mguk_j, 17) X(ers_harvested_mguh_j, 17) X(ers_deployed_j, 18) \
    X(engine_power_ice_kw, 19) X(engine_power_mguk_kw, 19) X(front_brake_bias, 20)

#define TNRP_RECORD_DAMAGE_FIELDS(X) \
    X(tyre_wear_fl, 12) X(tyre_wear_fr, 12) X(tyre_wear_rl, 12) X(tyre_wear_rr, 12) \
    X(tyre_dmg_fl, 14) X(tyre_dmg_fr, 14) X(tyre_dmg_rl, 14) X(tyre_dmg_rr, 14) \
    X(brake_dmg_fl, 14) X(brake_dmg_fr, 14) X(brake_dmg_rl, 14) X(brake_dmg_rr, 14) \
    X(wing_fl, 14) X(wing_fr, 14) X(wing_rear, 14) \
    X(floor_damage, 14) X(diffuser_damage, 14) X(sidepod_damage, 14) \
    X(gearbox_damage, 14) X(engine_damage, 14) X(drs_fault, 14) X(ers_fault, 14) \
    X(blisters_fl, 14) X(blisters_fr, 14) X(blisters_rl, 14) X(blisters_rr, 14) \
    X(engine_mguh_wear, 14) X(engine_es_wear, 14) X(engine_ce_wear, 14) \
    X(engine_ice_wear, 14) X(engine_mguk_wear, 14) X(engine_tc_wear, 14) \
    X(engine_blown, 14) X(engine_seized, 14)

// The followed driver's lap (row type 4) and every car's timing (7).
#define TNRP_RECORD_LAP_FIELDS(X) \
    X(lap_distance_m, 24) X(position, 24) X(lap_num, 24) X(current_lap_ms, 24) X(last_lap_ms, 24) \
    X(s1_ms, 24) X(s2_ms, 24) X(gap_ms, 24) X(pit_status, 24) X(num_pit_stops, 24) \
    X(lap_invalid, 24) X(penalties_s, 24) X(num_dt_pens, 24) X(num_sg_pens, 24) \
    X(sector, 24) X(result_status, 24) X(driver_status, 24)

#define TNRP_RECORD_MOTION_FIELDS(X) X(g_lat, 21) X(g_long, 21) X(g_vert, 21)
#define TNRP_RECORD_MOTION_EX_FIELDS(X) X(front_aero_height_mm, 22) X(rear_aero_height_mm, 22)
#define TNRP_RECORD_POSITION_FIELDS(X) X(x, 23) X(z, 23)

inline constexpr size_t kRecordHeaderSize = 16;
inline constexpr size_t kRecordMaxFields = 64;
// The engine's first record of a family after a seek, a driver switch or a
// load: the state at the cursor rather than a newly streamed sample.
inline constexpr uint8_t kRecordSeed = 0x01;

struct RecordField {
    std::string_view name;
    uint8_t v6Type{};
};

namespace detail {
#define TNRP_RECORD_FIELD_ENTRY(name, v6Type) RecordField{#name, v6Type},
inline constexpr RecordField kTelemetryRecordFields[] = {TNRP_RECORD_TELEMETRY_FIELDS(TNRP_RECORD_FIELD_ENTRY)};
inline constexpr RecordField kStatusRecordFields[] = {TNRP_RECORD_STATUS_FIELDS(TNRP_RECORD_FIELD_ENTRY)};
inline constexpr RecordField kDamageRecordFields[] = {TNRP_RECORD_DAMAGE_FIELDS(TNRP_RECORD_FIELD_ENTRY)};
inline constexpr RecordField kLapRecordFields[] = {TNRP_RECORD_LAP_FIELDS(TNRP_RECORD_FIELD_ENTRY)};
inline constexpr RecordField kMotionRecordFields[] = {TNRP_RECORD_MOTION_FIELDS(TNRP_RECORD_FIELD_ENTRY)};
inline constexpr RecordField kMotionExRecordFields[] = {TNRP_RECORD_MOTION_EX_FIELDS(TNRP_RECORD_FIELD_ENTRY)};
inline constexpr RecordField kPositionRecordFields[] = {TNRP_RECORD_POSITION_FIELDS(TNRP_RECORD_FIELD_ENTRY)};
#undef TNRP_RECORD_FIELD_ENTRY
}  // namespace detail

// The row types that travel as records, by logical row type.
inline constexpr uint8_t kRecordRowTypes[] = {1, 2, 3, 4, 7, 9, 11, 12, 13};

// A row type's fields in wire order; empty for a row type without records.
inline std::span<const RecordField> recordFields(uint8_t rowType) {
    switch (rowType) {
        case 1:  return detail::kTelemetryRecordFields;
        case 2: case 9: return detail::kStatusRecordFields;
        case 3:  return detail::kDamageRecordFields;
        case 4: case 7: return detail::kLapRecordFields;
        case 11: return detail::kMotionRecordFields;
        case 12: return detail::kMotionExRecordFields;
        case 13: return detail::kPositionRecordFields;
        default: return {};
    }
}

// Whether a row type's records describe every car (one record per car).
inline bool recordPerCar(uint8_t rowType) {
    return rowType == 7 || rowType == 9 || rowType == 13;
}

inline std::string_view recordRowName(uint8_t rowType) {
    switch (rowType) {
        case 1:  return "telemetry";
        case 2:  return "status";
        case 3:  return "damage";
        case 4:  return "lap";
        case 7:  return "timing";
        case 9:  return "all_status";
        case 11: return "motion";
        case 12: return "motion_ex";
        case 13: return "positions";
        default: return {};
    }
}

// The field's index in its row type's record, or -1.
inline int recordFieldIndex(uint8_t rowType, std::string_view name) {
    const auto fields = recordFields(rowType);
    for (size_t i = 0; i < fields.size(); ++i)
        if (fields[i].name == name) return static_cast<int>(i);
    return -1;
}

// One decoded record. values[i] is meaningful only where present bit i is set.
struct Record {
    uint8_t rowType{};
    uint8_t carIdx{};
    uint8_t flags{};
    float session_time{};
    uint64_t present{};
    std::array<float, kRecordMaxFields> values{};

    bool has(size_t field) const {
        return field < kRecordMaxFields && ((present >> field) & 1u) != 0;
    }
    void set(size_t field, double value) {
        values[field] = static_cast<float>(value);
        present |= uint64_t{1} << field;
    }
    void clear(size_t field) { present &= ~(uint64_t{1} << field); }
};

// The fields whose rows hold a boolean (1 or 0 in a record).
inline bool recordFieldIsBool(std::string_view name) {
    return name == "drs_allowed" || name == "lap_invalid";
}

// The field tables as JSON, {"fields":{"<row type>":["name",...],...},
// "bool":["name",...]}: what the hosts that cannot include this header decode
// records by.
inline std::string recordSchemaJson() {
    std::string out = "{\"fields\":{";
    bool firstType = true;
    std::vector<std::string_view> booleans;
    for (const uint8_t rowType : kRecordRowTypes) {
        if (!firstType) out += ',';
        firstType = false;
        out += '"';
        out += std::to_string(rowType);
        out += "\":[";
        const auto fields = recordFields(rowType);
        for (size_t i = 0; i < fields.size(); ++i) {
            if (i) out += ',';
            out += '"';
            out += fields[i].name;
            out += '"';
            if (recordFieldIsBool(fields[i].name) &&
                std::find(booleans.begin(), booleans.end(), fields[i].name) == booleans.end())
                booleans.push_back(fields[i].name);
        }
        out += ']';
    }
    out += "},\"bool\":[";
    for (size_t i = 0; i < booleans.size(); ++i) {
        if (i) out += ',';
        out += '"';
        out += booleans[i];
        out += '"';
    }
    out += "]}";
    return out;
}

inline uint8_t rowTypeForTag(uint8_t tag) {
    switch (tag) {
        case kTelemetry: return 1;
        case kMotion: return 11;
        case kMotionEx: return 12;
        case kPositions: return 13;
        default: return 0;
    }
}

// Copies only selected complete records without decoding their fields. This is
// used by live and legacy playback subscriptions so hidden hot families never
// cross N-API/IPC or reach the renderer.
template <class F>
inline bool forEachPackedRecord(const uint8_t* data, size_t len, F&& callback) {
    size_t offset = 0;
    while (offset < len) {
        const uint8_t tag = data[offset];
        size_t recordLen = 0;
        uint8_t rowType = rowTypeForTag(tag);
        switch (tag) {
            case kTelemetry: recordLen = 49; break;
            case kMotion: recordLen = 29; break;
            case kMotionEx: recordLen = 21; break;
            case kPositions:
                if (len - offset < 3) return false;
                recordLen = 3 + static_cast<size_t>(data[offset + 2]) * 16;
                break;
            case kV6Patch: {
                if (len - offset < kV6PatchHeaderSize) return false;
                uint32_t mask = 0;
                std::memcpy(&mask, data + offset + 9, sizeof(mask));
                recordLen = kV6PatchHeaderSize + static_cast<size_t>(std::popcount(mask)) * sizeof(double);
                rowType = data[offset + 1];
                if (rowType == 0 || rowType != v6PatchRowType(data[offset + 2])) return false;
                break;
            }
            case kRecord: {
                if (len - offset < kRecordHeaderSize) return false;
                uint64_t present = 0;
                std::memcpy(&present, data + offset + 8, sizeof(present));
                recordLen = kRecordHeaderSize + static_cast<size_t>(std::popcount(present)) * sizeof(float);
                rowType = data[offset + 1];
                if (recordFields(rowType).empty()) return false;
                break;
            }
            default: return false;
        }
        if (recordLen > len - offset) return false;
        callback(rowType, data + offset, recordLen);
        offset += recordLen;
    }
    return true;
}

inline bool appendFilteredBatch(std::vector<uint8_t>& out, const uint8_t* data,
                                size_t len, uint32_t rowTypeMask) {
    return forEachPackedRecord(data, len,
        [&](uint8_t rowType, const uint8_t* record, size_t recordLen) {
            if (rowTypeMask & (1u << rowType))
                out.insert(out.end(), record, record + recordLen);
        });
}

template <class T>
inline void put(std::vector<uint8_t>& b, T v) {
    static_assert(std::is_trivially_copyable_v<T>, "POD only");
    const auto* p = reinterpret_cast<const uint8_t*>(&v);
    b.insert(b.end(), p, p + sizeof(T));
}

inline void encodeTelemetry(std::vector<uint8_t>& b, const TelemetryRow& t) {
    put<uint8_t>(b, kTelemetry);
    put<float>(b, t.session_time);
    put<uint16_t>(b, (uint16_t)t.speed_kph);
    put<uint16_t>(b, (uint16_t)t.rpm);
    put<int8_t>(b, (int8_t)t.gear);
    put<uint8_t>(b, (uint8_t)t.drs);
    put<uint8_t>(b, t.rev_lights_pct
        ? static_cast<uint8_t>(*t.rev_lights_pct)
        : kRevLightsPercentUnavailable);
    put<uint16_t>(b, t.rev_lights_bit_value
        ? static_cast<uint16_t>(*t.rev_lights_bit_value)
        : kRevLightsBitValueUnavailable);
    put<float>(b, t.throttle);
    put<float>(b, t.brake);
    put<double>(b, t.steering);
    put<uint8_t>(b, (uint8_t)t.tyre_temp_surface_rl);
    put<uint8_t>(b, (uint8_t)t.tyre_temp_surface_rr);
    put<uint8_t>(b, (uint8_t)t.tyre_temp_surface_fl);
    put<uint8_t>(b, (uint8_t)t.tyre_temp_surface_fr);
    put<uint8_t>(b, (uint8_t)t.tyre_temp_inner_rl);
    put<uint8_t>(b, (uint8_t)t.tyre_temp_inner_rr);
    put<uint8_t>(b, (uint8_t)t.tyre_temp_inner_fl);
    put<uint8_t>(b, (uint8_t)t.tyre_temp_inner_fr);
    put<uint16_t>(b, (uint16_t)t.brake_temp_rl);
    put<uint16_t>(b, (uint16_t)t.brake_temp_rr);
    put<uint16_t>(b, (uint16_t)t.brake_temp_fl);
    put<uint16_t>(b, (uint16_t)t.brake_temp_fr);
    put<uint16_t>(b, (uint16_t)t.engine_temp);
    put<uint8_t>(b, (uint8_t)t.slm);
}

inline void encodeMotion(std::vector<uint8_t>& b, const MotionRow& m) {
    put<uint8_t>(b, kMotion);
    put<float>(b, m.session_time);
    put<double>(b, m.g_lat);
    put<double>(b, m.g_long);
    put<double>(b, m.g_vert);
}

inline void encodeMotionEx(std::vector<uint8_t>& b, const MotionExRow& m) {
    put<uint8_t>(b, kMotionEx);
    put<float>(b, m.session_time);
    put<double>(b, m.front_aero_height_mm);
    put<double>(b, m.rear_aero_height_mm);
}

inline void encodeV6Patch(std::vector<uint8_t>& b, const V6Patch& p) {
    put<uint8_t>(b, kV6Patch);
    put<uint8_t>(b, p.rowType);
    put<uint8_t>(b, p.v6Type);
    put<uint8_t>(b, p.playerIdx);
    put<uint8_t>(b, p.unavailable ? kV6PatchUnavailable : uint8_t{0});
    put<float>(b, p.session_time);
    put<uint32_t>(b, p.mask);
    for (size_t i = 0; i < kV6PatchMaxFields; ++i)
        if (p.mask & (1u << i)) put<double>(b, p.values[i]);
}

inline void encodeRecord(std::vector<uint8_t>& b, const Record& r) {
    put<uint8_t>(b, kRecord);
    put<uint8_t>(b, r.rowType);
    put<uint8_t>(b, r.carIdx);
    put<uint8_t>(b, r.flags);
    put<float>(b, r.session_time);
    put<uint64_t>(b, r.present);
    for (uint64_t bits = r.present; bits; bits &= bits - 1)
        put<float>(b, r.values[static_cast<size_t>(std::countr_zero(bits))]);
}

inline void encodePositions(std::vector<uint8_t>& b, const PositionsRow& p) {
    put<uint8_t>(b, kPositions);
    put<uint8_t>(b, (uint8_t)p.player_idx);
    put<uint8_t>(b, (uint8_t)p.cars.size());
    for (const auto& c : p.cars) {   // idx is implicit (== array index) on decode
        put<double>(b, c.x);
        put<double>(b, c.z);
    }
}

// ── Decode (C++ mirror of decodeBinaryBatch.ts, for in-process consumers) ───
// Walks a packed batch and invokes `f(row)` once per record with the typed row
// (TelemetryRow / MotionRow / MotionExRow / PositionsRow). Returns false and
// stops on a malformed/truncated batch. `ts` is left empty — the batch format
// deliberately omits it (see the encode notes above).

struct BinReader {
    const uint8_t* p;
    const uint8_t* end;
    template <class T>
    bool get(T& v) {
        static_assert(std::is_trivially_copyable_v<T>, "POD only");
        if (end - p < (ptrdiff_t)sizeof(T)) return false;
        std::memcpy(&v, p, sizeof(T));
        p += sizeof(T);
        return true;
    }
    // Reads a stored S and widens/converts it into the row's field type D.
    template <class S, class D>
    bool getAs(D& out) {
        S v{};
        if (!get(v)) return false;
        out = (D)v;
        return true;
    }
};

inline bool decodeTelemetry(BinReader& r, TelemetryRow& t) {
    uint8_t revLightsPercent = kRevLightsPercentUnavailable;
    uint16_t revLightsBitValue = kRevLightsBitValueUnavailable;
    if (!(r.get(t.session_time)
        && r.getAs<uint16_t>(t.speed_kph)
        && r.getAs<uint16_t>(t.rpm)
        && r.getAs<int8_t>(t.gear)
        && r.getAs<uint8_t>(t.drs)
        && r.get(revLightsPercent)
        && r.get(revLightsBitValue)
        && r.get(t.throttle)
        && r.get(t.brake)
        && r.get(t.steering)
        && r.getAs<uint8_t>(t.tyre_temp_surface_rl)
        && r.getAs<uint8_t>(t.tyre_temp_surface_rr)
        && r.getAs<uint8_t>(t.tyre_temp_surface_fl)
        && r.getAs<uint8_t>(t.tyre_temp_surface_fr)
        && r.getAs<uint8_t>(t.tyre_temp_inner_rl)
        && r.getAs<uint8_t>(t.tyre_temp_inner_rr)
        && r.getAs<uint8_t>(t.tyre_temp_inner_fl)
        && r.getAs<uint8_t>(t.tyre_temp_inner_fr)
        && r.getAs<uint16_t>(t.brake_temp_rl)
        && r.getAs<uint16_t>(t.brake_temp_rr)
        && r.getAs<uint16_t>(t.brake_temp_fl)
        && r.getAs<uint16_t>(t.brake_temp_fr)
        && r.getAs<uint16_t>(t.engine_temp)
        && r.getAs<uint8_t>(t.slm))) return false;

    if (revLightsPercent != kRevLightsPercentUnavailable)
        t.rev_lights_pct = revLightsPercent;
    else
        t.rev_lights_pct.reset();
    if (revLightsBitValue != kRevLightsBitValueUnavailable)
        t.rev_lights_bit_value = revLightsBitValue;
    else
        t.rev_lights_bit_value.reset();
    return true;
}

inline bool decodeMotion(BinReader& r, MotionRow& m) {
    return r.get(m.session_time) && r.get(m.g_lat) && r.get(m.g_long) && r.get(m.g_vert);
}

inline bool decodeMotionEx(BinReader& r, MotionExRow& m) {
    return r.get(m.session_time) && r.get(m.front_aero_height_mm) && r.get(m.rear_aero_height_mm);
}

inline bool decodePositions(BinReader& r, PositionsRow& p) {
    uint8_t count = 0;
    if (!r.getAs<uint8_t>(p.player_idx) || !r.get(count)) return false;
    p.cars.resize(count);
    for (int i = 0; i < (int)count; ++i) {
        p.cars[i].idx = i;   // implicit on the wire (== array index)
        if (!r.get(p.cars[i].x) || !r.get(p.cars[i].z)) return false;
    }
    return true;
}

inline bool decodeV6Patch(BinReader& r, V6Patch& p) {
    uint8_t flags = 0;
    if (!(r.get(p.rowType) && r.get(p.v6Type) && r.get(p.playerIdx) && r.get(flags) &&
          r.get(p.session_time) && r.get(p.mask))) return false;
    const auto fields = v6PatchFields(p.v6Type);
    if (p.rowType == 0 || p.rowType != v6PatchRowType(p.v6Type) ||
        (p.mask >> fields.count) != 0) return false;
    p.unavailable = (flags & kV6PatchUnavailable) != 0;
    for (size_t i = 0; i < fields.count; ++i)
        if ((p.mask & (1u << i)) && !r.get(p.values[i])) return false;
    return true;
}

// Reads a record after its tag. False for an unknown row type or a presence
// bit past the row type's fields.
inline bool decodeRecord(BinReader& r, Record& out) {
    out = {};
    if (!(r.get(out.rowType) && r.get(out.carIdx) && r.get(out.flags) &&
          r.get(out.session_time) && r.get(out.present))) return false;
    const size_t count = recordFields(out.rowType).size();
    if (count == 0 || (count < kRecordMaxFields && (out.present >> count) != 0)) return false;
    for (uint64_t bits = out.present; bits; bits &= bits - 1)
        if (!r.get(out.values[static_cast<size_t>(std::countr_zero(bits))])) return false;
    return true;
}

// Calls f with each record of a batch, skipping the other tags; false on a
// malformed batch.
template <class F>
inline bool forEachRecord(const uint8_t* data, size_t len, F&& f) {
    bool valid = true;
    const bool walked = forEachPackedRecord(data, len, [&](uint8_t, const uint8_t* bytes, size_t length) {
        if (!valid || bytes[0] != kRecord) return;
        BinReader r{bytes + 1, bytes + length};
        Record record;
        if (decodeRecord(r, record)) f(record);
        else valid = false;
    });
    return walked && valid;
}

// Calls f with each record: a TelemetryRow, MotionRow, MotionExRow,
// PositionsRow, V6Patch or Record.
template <class F>
inline bool decodeBatch(const uint8_t* data, size_t len, F&& f) {
    BinReader r{ data, data + len };
    while (r.p < r.end) {
        uint8_t tag = 0;
        if (!r.get(tag)) return false;
        switch (tag) {
            case kTelemetry: { TelemetryRow t; if (!decodeTelemetry(r, t)) return false; f(std::move(t)); break; }
            case kMotion:    { MotionRow m;    if (!decodeMotion(r, m))    return false; f(std::move(m)); break; }
            case kMotionEx:  { MotionExRow m;  if (!decodeMotionEx(r, m))  return false; f(std::move(m)); break; }
            case kPositions: { PositionsRow p; if (!decodePositions(r, p)) return false; f(std::move(p)); break; }
            case kV6Patch:   { V6Patch p;      if (!decodeV6Patch(r, p))   return false; f(std::move(p)); break; }
            case kRecord:    { Record rec;     if (!decodeRecord(r, rec))  return false; f(std::move(rec)); break; }
            default: return false;   // unknown tag — cannot resync, stop
        }
    }
    return true;
}

} // namespace tnrp::bin
