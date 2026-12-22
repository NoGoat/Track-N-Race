#include "tnrp/RecordStream.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>

#include "tnrp/RecordRows.h"

namespace tnrp {

namespace {

// Just enough JSON for the flat rows the engine itself writes.
const char* skipSpace(const char* p, const char* end) {
    while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p;
    return p;
}

// `p` at the opening quote; past the closing one, or null.
const char* skipString(const char* p, const char* end) {
    for (++p; p < end; ++p) {
        if (*p == '\\') { ++p; continue; }
        if (*p == '"') return p + 1;
    }
    return nullptr;
}

const char* skipValue(const char* p, const char* end) {
    if (p >= end) return nullptr;
    if (*p == '"') return skipString(p, end);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (p < end) {
            const char c = *p;
            if (c == '"') { p = skipString(p, end); if (!p) return nullptr; continue; }
            if (c == '{' || c == '[') ++depth;
            else if (c == '}' || c == ']') { if (--depth == 0) return p + 1; }
            ++p;
        }
        return nullptr;
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']') ++p;
    return p;
}

std::string_view trimmed(const char* begin, const char* end) {
    while (end > begin && (end[-1] == ' ' || end[-1] == '\n' || end[-1] == '\r' || end[-1] == '\t')) --end;
    return {begin, static_cast<size_t>(end - begin)};
}

// Calls f(key, value) for each member of a JSON object; false when malformed.
template <class F>
bool forEachMember(std::string_view object, F&& f) {
    const char* p = object.data();
    const char* end = p + object.size();
    p = skipSpace(p, end);
    if (p >= end || *p != '{') return false;
    p = skipSpace(p + 1, end);
    if (p < end && *p == '}') return true;
    while (p < end) {
        if (*p != '"') return false;
        const char* keyEnd = skipString(p, end);
        if (!keyEnd) return false;
        const std::string_view key(p + 1, static_cast<size_t>(keyEnd - p - 2));
        p = skipSpace(keyEnd, end);
        if (p >= end || *p != ':') return false;
        p = skipSpace(p + 1, end);
        const char* valueEnd = skipValue(p, end);
        if (!valueEnd) return false;
        f(key, trimmed(p, valueEnd));
        p = skipSpace(valueEnd, end);
        if (p < end && *p == ',') { p = skipSpace(p + 1, end); continue; }
        return p < end && *p == '}';
    }
    return false;
}

// Calls f(element) for each element of a JSON array; false when malformed.
template <class F>
bool forEachElement(std::string_view array, F&& f) {
    const char* p = array.data();
    const char* end = p + array.size();
    p = skipSpace(p, end);
    if (p >= end || *p != '[') return false;
    p = skipSpace(p + 1, end);
    if (p < end && *p == ']') return true;
    while (p < end) {
        const char* valueEnd = skipValue(p, end);
        if (!valueEnd) return false;
        f(trimmed(p, valueEnd));
        p = skipSpace(valueEnd, end);
        if (p < end && *p == ',') { p = skipSpace(p + 1, end); continue; }
        return p < end && *p == ']';
    }
    return false;
}

// A number or boolean; empty for null, strings and anything else.
std::optional<double> numberOf(std::string_view value) {
    if (value == "true") return 1.0;
    if (value == "false") return 0.0;
    if (value.empty() || value.size() >= 64 || value == "null" || value.front() == '"' ||
        value.front() == '{' || value.front() == '[') return std::nullopt;
    char text[64];
    std::memcpy(text, value.data(), value.size());
    text[value.size()] = '\0';
    char* parsedEnd = nullptr;
    const double parsed = std::strtod(text, &parsedEnd);
    if (parsedEnd == text) return std::nullopt;
    return parsed;
}

std::string_view stringOf(std::string_view value) {
    if (value.size() < 2 || value.front() != '"' || value.back() != '"') return {};
    return value.substr(1, value.size() - 2);
}

uint8_t recordRowTypeNamed(std::string_view name) {
    for (const uint8_t rowType : bin::kRecordRowTypes)
        if (bin::recordRowName(rowType) == name) return rowType;
    return 0;
}

void appendTime(std::string& out, float time) {
    char text[32];
    std::snprintf(text, sizeof text, "%.9g", static_cast<double>(time));
    out += text;
}

}  // namespace

bool RecordStream::isRecordRow(uint8_t rowType) { return !bin::recordFields(rowType).empty(); }

void RecordStream::emitTo(const bin::Record& record) {
    bin::encodeRecord(pending_, record);
    touched_ |= 1u << record.rowType;
}

void RecordStream::follow(int car) {
    if (car < 0 || car >= RecordAssembler::kMaxCars || car == assembler_.followedDriver()) return;
    assembler_.flush([this](const bin::Record& r) { emitTo(r); });
    assembler_.setFollowedDriver(car);
}

void RecordStream::applyFull(const bin::Record& record) {
    if (!bin::recordPerCar(record.rowType)) follow(record.carIdx);
    assembler_.replace(record, [this](const bin::Record& r) { emitTo(r); });
}

bool RecordStream::addJson(std::string_view row) {
    std::string_view typeName;
    std::string_view cars;
    std::optional<double> time;
    std::optional<double> player;
    std::optional<double> v6Type;
    bool withdrawn = false;
    fields_.clear();
    const bool wellFormed = forEachMember(row, [&](std::string_view key, std::string_view value) {
        if (key == "type") typeName = stringOf(value);
        else if (key == "session_time") time = numberOf(value);
        else if (key == "player_idx") player = numberOf(value);
        else if (key == "_v6_type") v6Type = numberOf(value);
        else if (key == "available") withdrawn = value == "false";
        else if (key == "cars") cars = value;
        else if (const auto number = numberOf(value)) fields_.push_back({key, *number});
    });
    const uint8_t rowType = recordRowTypeNamed(typeName);
    if (rowType == 0) return false;
    if (!wellFormed) return true;

    const float t = time && std::isfinite(*time) ? static_cast<float>(*time) : lastTime_;
    lastTime_ = t;
    if (player && *player >= 0.0) follow(static_cast<int>(*player));
    const auto emit = [this](const bin::Record& r) { emitTo(r); };

    const auto apply = [&](int car, bool carWithdrawn) {
        if (v6Type) {
            assembler_.apply(static_cast<uint8_t>(*v6Type), car, t, carWithdrawn,
                             std::span<const RecordAssembler::Field>(fields_), emit);
            return;
        }
        bin::Record full;
        full.rowType = rowType;
        full.carIdx = static_cast<uint8_t>(car);
        full.session_time = t;
        for (const auto& field : fields_) {
            const int index = bin::recordFieldIndex(rowType, field.name);
            if (index >= 0) full.set(static_cast<size_t>(index), field.value);
        }
        assembler_.replace(full, emit);
    };

    if (bin::recordPerCar(rowType)) {
        forEachElement(cars, [&](std::string_view car) {
            fields_.clear();
            std::optional<double> idx;
            bool carWithdrawn = withdrawn;
            forEachMember(car, [&](std::string_view key, std::string_view value) {
                if (key == "idx") idx = numberOf(value);
                else if (key == "available") carWithdrawn = carWithdrawn || value == "false";
                else if (const auto number = numberOf(value)) fields_.push_back({key, *number});
            });
            if (idx && *idx >= 0.0 && *idx < RecordAssembler::kMaxCars)
                apply(static_cast<int>(*idx), carWithdrawn);
        });
    } else {
        if (assembler_.followedDriver() < 0) follow(0);
        apply(assembler_.followedDriver(), withdrawn);
    }
    return true;
}

bool RecordStream::addBinary(const uint8_t* data, size_t len) {
    const auto emit = [this](const bin::Record& r) { emitTo(r); };
    const auto followed = [this] {
        if (assembler_.followedDriver() < 0) follow(0);
        return assembler_.followedDriver();
    };
    bool valid = true;
    const bool walked = bin::forEachPackedRecord(data, len,
        [&](uint8_t, const uint8_t* bytes, size_t length) {
            if (!valid) return;
            bin::BinReader r{bytes + 1, bytes + length};
            switch (bytes[0]) {
                case bin::kTelemetry: {
                    TelemetryRow row;
                    if (!bin::decodeTelemetry(r, row)) { valid = false; return; }
                    row.player_idx = followed();
                    lastTime_ = row.session_time;
                    applyFull(bin::recordOf(row));
                    return;
                }
                case bin::kMotion: {
                    MotionRow row;
                    if (!bin::decodeMotion(r, row)) { valid = false; return; }
                    row.player_idx = followed();
                    lastTime_ = row.session_time;
                    applyFull(bin::recordOf(row));
                    return;
                }
                case bin::kMotionEx: {
                    MotionExRow row;
                    if (!bin::decodeMotionEx(r, row)) { valid = false; return; }
                    row.player_idx = followed();
                    lastTime_ = row.session_time;
                    applyFull(bin::recordOf(row));
                    return;
                }
                case bin::kPositions: {
                    PositionsRow row;
                    if (!bin::decodePositions(r, row)) { valid = false; return; }
                    if (row.player_idx >= 0) follow(row.player_idx);
                    for (const PositionCar& car : row.cars) applyFull(bin::recordOf(car, lastTime_));
                    return;
                }
                case bin::kV6Patch: {
                    bin::V6Patch patch;
                    if (!bin::decodeV6Patch(r, patch)) { valid = false; return; }
                    follow(patch.playerIdx);
                    lastTime_ = patch.session_time;
                    const auto names = bin::v6PatchFields(patch.v6Type);
                    fields_.clear();
                    for (size_t i = 0; i < names.count; ++i)
                        if (patch.mask & (1u << i)) fields_.push_back({names.names[i], patch.values[i]});
                    assembler_.apply(patch.v6Type, patch.playerIdx, patch.session_time, patch.unavailable,
                                     std::span<const RecordAssembler::Field>(fields_), emit);
                    return;
                }
                case bin::kRecord: {
                    bin::Record record;
                    if (!bin::decodeRecord(r, record)) { valid = false; return; }
                    lastTime_ = record.session_time;
                    applyFull(record);
                    return;
                }
                default:
                    valid = false;
            }
        });
    return walked && valid;
}

void RecordStream::take(std::vector<uint8_t>& out, uint32_t rowMask) {
    assembler_.flush([this](const bin::Record& r) { emitTo(r); });
    if (rowMask == ~0u) out.insert(out.end(), pending_.begin(), pending_.end());
    else bin::appendFilteredBatch(out, pending_.data(), pending_.size(), rowMask);
    pending_.clear();
}

void RecordStream::restate(uint32_t rowMask, float time) {
    const auto emit = [this](const bin::Record& r) { emitTo(r); };
    const int followed = assembler_.followedDriver();
    for (const uint8_t rowType : bin::kRecordRowTypes) {
        if (!(rowMask & (1u << rowType))) continue;
        if (bin::recordPerCar(rowType)) {
            for (int car = 0; car < RecordAssembler::kMaxCars; ++car) {
                const bin::Record* state = assembler_.state(rowType, car);
                if (state && state->present != 0) assembler_.restate(rowType, car, time, emit, bin::kRecordSeed);
            }
        } else if (followed >= 0) {
            assembler_.restate(rowType, followed, time, emit, bin::kRecordSeed);
        }
    }
}

void RecordStream::takeCompleteRows(uint32_t rowMask, std::vector<std::string>& out) {
    const int followed = assembler_.followedDriver();
    for (const uint8_t rowType : bin::kRecordRowTypes) {
        const uint32_t bit = 1u << rowType;
        if (!(rowMask & bit) || !(touched_ & bit)) continue;
        touched_ &= ~bit;
        if (!bin::recordPerCar(rowType)) {
            const bin::Record* state = assembler_.state(rowType, followed);
            if (state && state->present != 0) out.push_back(bin::recordJson(*state));
            continue;
        }
        std::string row;
        float time = 0.0f;
        bool any = false;
        for (int car = 0; car < RecordAssembler::kMaxCars; ++car) {
            const bin::Record* state = assembler_.state(rowType, car);
            if (!state || state->present == 0) continue;
            row += any ? ",{\"idx\":" : "{\"idx\":";
            row += std::to_string(car);
            bin::appendRecordFieldsJson(row, *state);
            row += '}';
            time = std::max(time, state->session_time);
            any = true;
        }
        if (!any) continue;
        std::string complete = "{\"type\":\"";
        complete += bin::recordRowName(rowType);
        complete += "\",\"session_time\":";
        appendTime(complete, time);
        complete += ",\"player_idx\":";
        complete += std::to_string(followed);
        complete += ",\"cars\":[";
        complete += row;
        complete += "]}";
        out.push_back(std::move(complete));
    }
}

void RecordStream::clear() {
    assembler_.clear();
    pending_.clear();
    touched_ = 0;
    lastTime_ = 0.0f;
}

}  // namespace tnrp
