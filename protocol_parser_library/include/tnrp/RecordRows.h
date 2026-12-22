#pragma once

#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

#include "tnrp/BinaryRows.h"
#include "tnrp/rows.h"

// Records (tnrp/BinaryRows.h, tag 6) to and from the typed rows of
// tnrp/rows.h, by the same field lists as the wire format.

namespace tnrp::bin {

// What a typed row holds for a field its record lacks. Booleans read false
// and optional members stay empty.
struct RecordMissing {
    int integer{};
    double real{};
};

namespace detail {

template <class T> struct IsOptional : std::false_type {};
template <class T> struct IsOptional<std::optional<T>> : std::true_type {};

template <class T>
void readRecordField(const Record& r, int field, T& out, const RecordMissing& missing) {
    const bool has = field >= 0 && r.has(static_cast<size_t>(field));
    const float value = has ? r.values[static_cast<size_t>(field)] : 0.0f;
    if constexpr (IsOptional<T>::value) {
        if (has) out = static_cast<typename T::value_type>(value);
        else out.reset();
    } else if constexpr (std::is_same_v<T, bool>) {
        out = has && value != 0.0f;
    } else if constexpr (std::is_integral_v<T>) {
        out = has ? static_cast<T>(std::lround(value)) : static_cast<T>(missing.integer);
    } else {
        out = has ? static_cast<T>(value) : static_cast<T>(missing.real);
    }
}

template <class T>
void writeRecordField(Record& r, int field, const T& in) {
    if (field < 0) return;
    if constexpr (IsOptional<T>::value) {
        if (in) r.set(static_cast<size_t>(field), static_cast<double>(*in));
    } else {
        r.set(static_cast<size_t>(field), static_cast<double>(in));
    }
}

// LapRow is the followed driver's subset of the lap fields.
#define TNRP_RECORD_LAP_ROW_FIELDS(X) \
    X(lap_distance_m, 24) X(position, 24) X(lap_num, 24) X(current_lap_ms, 24) X(last_lap_ms, 24) \
    X(s1_ms, 24) X(s2_ms, 24) X(pit_status, 24) X(num_pit_stops, 24) X(lap_invalid, 24) \
    X(penalties_s, 24) X(sector, 24) X(driver_status, 24)

#define TNRP_RECORD_READ(name, v6Type) detail::readRecordField(r, field++, out.name, missing);
#define TNRP_RECORD_WRITE(name, v6Type) detail::writeRecordField(r, field++, in.name);
#define TNRP_RECORD_READ_NAMED(name, v6Type) \
    detail::readRecordField(r, recordFieldIndex(4, #name), out.name, missing);
#define TNRP_RECORD_WRITE_NAMED(name, v6Type) \
    detail::writeRecordField(r, recordFieldIndex(4, #name), in.name);

template <class T>
void readStatusFields(const Record& r, T& out, const RecordMissing& missing) {
    int field = 0;
    TNRP_RECORD_STATUS_FIELDS(TNRP_RECORD_READ)
}
template <class T>
void writeStatusFields(Record& r, const T& in) {
    int field = 0;
    TNRP_RECORD_STATUS_FIELDS(TNRP_RECORD_WRITE)
}
template <class T>
void readLapFields(const Record& r, T& out, const RecordMissing& missing) {
    int field = 0;
    TNRP_RECORD_LAP_FIELDS(TNRP_RECORD_READ)
}

inline Record recordHeader(uint8_t rowType, int car, float time) {
    Record r;
    r.rowType = rowType;
    r.carIdx = car >= 0 && car <= UINT8_MAX ? static_cast<uint8_t>(car) : uint8_t{0};
    r.session_time = time;
    return r;
}

}  // namespace detail

// ── Record → typed row ───────────────────────────────────────────────────────

inline TelemetryRow telemetryOf(const Record& r, const RecordMissing& missing) {
    TelemetryRow out;
    out.session_time = r.session_time;
    out.player_idx = r.carIdx;
    int field = 0;
    TNRP_RECORD_TELEMETRY_FIELDS(TNRP_RECORD_READ)
    return out;
}

inline StatusRow statusOf(const Record& r, const RecordMissing& missing) {
    StatusRow out;
    out.session_time = r.session_time;
    out.player_idx = r.carIdx;
    detail::readStatusFields(r, out, missing);
    return out;
}

inline AllStatusCar allStatusCarOf(const Record& r, const RecordMissing& missing) {
    AllStatusCar out;
    out.idx = r.carIdx;
    detail::readStatusFields(r, out, missing);
    return out;
}

inline DamageRow damageOf(const Record& r, const RecordMissing& missing) {
    DamageRow out;
    out.session_time = r.session_time;
    out.player_idx = r.carIdx;
    int field = 0;
    TNRP_RECORD_DAMAGE_FIELDS(TNRP_RECORD_READ)
    return out;
}

inline LapRow lapOf(const Record& r, const RecordMissing& missing) {
    LapRow out;
    out.session_time = r.session_time;
    out.player_idx = r.carIdx;
    TNRP_RECORD_LAP_ROW_FIELDS(TNRP_RECORD_READ_NAMED)
    return out;
}

inline TimingCar timingCarOf(const Record& r, const RecordMissing& missing) {
    TimingCar out;
    out.idx = r.carIdx;
    detail::readLapFields(r, out, missing);
    return out;
}

inline MotionRow motionOf(const Record& r, const RecordMissing& missing) {
    MotionRow out;
    out.session_time = r.session_time;
    out.player_idx = r.carIdx;
    int field = 0;
    TNRP_RECORD_MOTION_FIELDS(TNRP_RECORD_READ)
    return out;
}

inline MotionExRow motionExOf(const Record& r, const RecordMissing& missing) {
    MotionExRow out;
    out.session_time = r.session_time;
    out.player_idx = r.carIdx;
    int field = 0;
    TNRP_RECORD_MOTION_EX_FIELDS(TNRP_RECORD_READ)
    return out;
}

inline PositionCar positionCarOf(const Record& r, const RecordMissing& missing) {
    PositionCar out;
    out.idx = r.carIdx;
    int field = 0;
    TNRP_RECORD_POSITION_FIELDS(TNRP_RECORD_READ)
    return out;
}

// ── Typed row → record (every field present) ────────────────────────────────

inline Record recordOf(const TelemetryRow& in) {
    Record r = detail::recordHeader(1, in.player_idx, in.session_time);
    int field = 0;
    TNRP_RECORD_TELEMETRY_FIELDS(TNRP_RECORD_WRITE)
    return r;
}

inline Record recordOf(const StatusRow& in) {
    Record r = detail::recordHeader(2, in.player_idx, in.session_time);
    detail::writeStatusFields(r, in);
    return r;
}

inline Record recordOf(const AllStatusCar& in, float time) {
    Record r = detail::recordHeader(9, in.idx, time);
    detail::writeStatusFields(r, in);
    return r;
}

inline Record recordOf(const DamageRow& in) {
    Record r = detail::recordHeader(3, in.player_idx, in.session_time);
    int field = 0;
    TNRP_RECORD_DAMAGE_FIELDS(TNRP_RECORD_WRITE)
    return r;
}

inline Record recordOf(const LapRow& in) {
    Record r = detail::recordHeader(4, in.player_idx, in.session_time);
    TNRP_RECORD_LAP_ROW_FIELDS(TNRP_RECORD_WRITE_NAMED)
    return r;
}

inline Record recordOf(const TimingCar& in, float time) {
    Record r = detail::recordHeader(7, in.idx, time);
    int field = 0;
    TNRP_RECORD_LAP_FIELDS(TNRP_RECORD_WRITE)
    return r;
}

inline Record recordOf(const MotionRow& in) {
    Record r = detail::recordHeader(11, in.player_idx, in.session_time);
    int field = 0;
    TNRP_RECORD_MOTION_FIELDS(TNRP_RECORD_WRITE)
    return r;
}

inline Record recordOf(const MotionExRow& in) {
    Record r = detail::recordHeader(12, in.player_idx, in.session_time);
    int field = 0;
    TNRP_RECORD_MOTION_EX_FIELDS(TNRP_RECORD_WRITE)
    return r;
}

inline Record recordOf(const PositionCar& in, float time) {
    Record r = detail::recordHeader(13, in.idx, time);
    int field = 0;
    TNRP_RECORD_POSITION_FIELDS(TNRP_RECORD_WRITE)
    return r;
}

#undef TNRP_RECORD_READ
#undef TNRP_RECORD_WRITE
#undef TNRP_RECORD_READ_NAMED
#undef TNRP_RECORD_WRITE_NAMED
#undef TNRP_RECORD_LAP_ROW_FIELDS

// ── JSON ─────────────────────────────────────────────────────────────────────

// Appends `,"name":value` for each present field; absent fields are left out,
// as the sparse V6 rows leave them out.
inline void appendRecordFieldsJson(std::string& out, const Record& r) {
    const auto fields = recordFields(r.rowType);
    for (uint64_t bits = r.present; bits; bits &= bits - 1) {
        const size_t field = static_cast<size_t>(std::countr_zero(bits));
        if (field >= fields.size()) break;
        out += ",\"";
        out += fields[field].name;
        out += "\":";
        const float value = r.values[field];
        if (recordFieldIsBool(fields[field].name)) {
            out += value != 0.0f ? "true" : "false";
        } else if (!std::isfinite(value)) {
            out += "null";
        } else {
            char text[32];
            const auto written = std::to_chars(text, text + sizeof(text), value);
            out.append(text, written.ptr);
        }
    }
}

// The record as the row it stands for: a per-car record as a row of that one
// car.
inline std::string recordJson(const Record& r) {
    std::string out = "{\"type\":\"";
    out += recordRowName(r.rowType);
    out += "\",\"session_time\":";
    char time[32];
    const auto written = std::to_chars(time, time + sizeof(time), r.session_time);
    out.append(time, written.ptr);
    if (recordPerCar(r.rowType)) {
        out += ",\"cars\":[{\"idx\":" + std::to_string(r.carIdx);
        appendRecordFieldsJson(out, r);
        out += "}]}";
    } else {
        out += ",\"player_idx\":" + std::to_string(r.carIdx);
        appendRecordFieldsJson(out, r);
        out += '}';
    }
    return out;
}

}  // namespace tnrp::bin
