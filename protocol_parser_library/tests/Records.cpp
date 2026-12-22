#include "tnrp/BinaryRows.h"
#include "tnrp/RecordAssembler.h"
#include "tnrp/RecordRows.h"

#include <cassert>
#include <climits>
#include <cmath>
#include <string>
#include <vector>

using namespace tnrp;
using namespace tnrp::bin;

namespace {

int field(uint8_t rowType, std::string_view name) {
    const int index = recordFieldIndex(rowType, name);
    assert(index >= 0);
    return index;
}

float value(const Record& r, std::string_view name) {
    const int index = field(r.rowType, name);
    assert(r.has(static_cast<size_t>(index)));
    return r.values[static_cast<size_t>(index)];
}

bool has(const Record& r, std::string_view name) {
    return r.has(static_cast<size_t>(field(r.rowType, name)));
}

struct Sink {
    std::vector<Record> records;
    void operator()(const Record& r) { records.push_back(r); }
    const Record* find(uint8_t rowType, int car) const {
        for (const Record& r : records)
            if (r.rowType == rowType && r.carIdx == car) return &r;
        return nullptr;
    }
};

using F = RecordAssembler::Field;

}  // namespace

int main() {
    // ── Wire format ──────────────────────────────────────────────────────────
    Record speed;
    speed.rowType = 1;
    speed.carIdx = 4;
    speed.session_time = 12.5f;
    speed.set(static_cast<size_t>(field(1, "speed_kph")), 212.0);
    speed.set(static_cast<size_t>(field(1, "engine_temp")), 105.0);
    Record timing;
    timing.rowType = 7;
    timing.carIdx = 9;
    timing.flags = kRecordSeed;
    timing.session_time = 12.5f;
    timing.set(static_cast<size_t>(field(7, "lap_num")), 3.0);

    std::vector<uint8_t> batch;
    encodeRecord(batch, speed);
    encodeRecord(batch, timing);
    assert(batch.size() == (kRecordHeaderSize + 2 * 4) + (kRecordHeaderSize + 4));

    std::vector<std::pair<uint8_t, size_t>> walked;
    assert(forEachPackedRecord(batch.data(), batch.size(), [&](uint8_t rowType, const uint8_t*, size_t length) {
        walked.emplace_back(rowType, length);
    }));
    assert(walked.size() == 2);
    assert(walked[0] == std::make_pair(uint8_t{1}, kRecordHeaderSize + 8));
    assert(walked[1] == std::make_pair(uint8_t{7}, kRecordHeaderSize + 4));
    // Selecting by row type keeps or drops a record whole.
    std::vector<uint8_t> timingOnly;
    assert(appendFilteredBatch(timingOnly, batch.data(), batch.size(), 1u << 7));
    assert(timingOnly.size() == kRecordHeaderSize + 4);

    std::vector<Record> decoded;
    assert(forEachRecord(batch.data(), batch.size(), [&](const Record& r) { decoded.push_back(r); }));
    assert(decoded.size() == 2);
    assert(decoded[0].rowType == 1 && decoded[0].carIdx == 4 && decoded[0].flags == 0);
    assert(decoded[0].session_time == 12.5f && decoded[0].present == speed.present);
    assert(value(decoded[0], "speed_kph") == 212.0f && value(decoded[0], "engine_temp") == 105.0f);
    assert(!has(decoded[0], "rpm"));
    assert(decoded[1].rowType == 7 && decoded[1].carIdx == 9 && decoded[1].flags == kRecordSeed);
    assert(value(decoded[1], "lap_num") == 3.0f);

    // A cut record, an unknown row type or a field past the table are malformed.
    assert(!forEachPackedRecord(batch.data(), kRecordHeaderSize - 1, [](uint8_t, const uint8_t*, size_t) {}));
    assert(!forEachPackedRecord(batch.data(), kRecordHeaderSize + 4, [](uint8_t, const uint8_t*, size_t) {}));
    std::vector<uint8_t> bad;
    Record unknown;
    unknown.rowType = 5;
    encodeRecord(bad, unknown);
    assert(!forEachPackedRecord(bad.data(), bad.size(), [](uint8_t, const uint8_t*, size_t) {}));
    bad.clear();
    Record pastTable;
    pastTable.rowType = 11;
    pastTable.set(3, 1.0);   // motion has three fields
    encodeRecord(bad, pastTable);
    assert(!forEachRecord(bad.data(), bad.size(), [](const Record&) {}));

    // Every table fits the presence mask; the schema lists them for other hosts.
    for (const uint8_t rowType : kRecordRowTypes) assert(recordFields(rowType).size() <= kRecordMaxFields);
    assert(recordFields(1).size() == 23 && recordFields(2).size() == 16 && recordFields(3).size() == 34);
    assert(recordFields(4).size() == 17 && recordFields(13).size() == 2);
    const std::string schema = recordSchemaJson();
    assert(schema.rfind("{\"fields\":{\"1\":[\"speed_kph\",\"rpm\",", 0) == 0);
    assert(schema.find("\"13\":[\"x\",\"z\"]") != std::string::npos);
    assert(schema.find("\"bool\":[\"drs_allowed\",\"lap_invalid\"]") != std::string::npos);

    // ── Typed rows ───────────────────────────────────────────────────────────
    TelemetryRow telemetry;
    telemetry.session_time = 30.0f;
    telemetry.player_idx = 2;
    telemetry.speed_kph = 301;
    telemetry.rpm = 11850;
    telemetry.gear = -1;
    telemetry.throttle = 0.75f;
    telemetry.steering = -0.5;
    telemetry.brake_temp_rr = 870;
    const Record telemetryRecord = recordOf(telemetry);
    assert(!has(telemetryRecord, "rev_lights_pct"));   // an empty optional stays absent
    const RecordMissing missing{INT_MIN, std::nan("")};
    const TelemetryRow telemetryBack = telemetryOf(telemetryRecord, missing);
    assert(telemetryBack.session_time == 30.0f && telemetryBack.player_idx == 2);
    assert(telemetryBack.speed_kph == 301 && telemetryBack.rpm == 11850 && telemetryBack.gear == -1);
    assert(telemetryBack.throttle == 0.75f && telemetryBack.steering == -0.5);
    assert(telemetryBack.brake_temp_rr == 870 && !telemetryBack.rev_lights_pct);

    LapRow lap;
    lap.player_idx = 2;
    lap.lap_num = 7;
    lap.last_lap_ms = 81234;
    lap.lap_invalid = true;
    lap.lap_distance_m = 1234.5f;
    const Record lapRecord = recordOf(lap);
    assert(lapRecord.rowType == 4 && !has(lapRecord, "gap_ms") && !has(lapRecord, "result_status"));
    const LapRow lapBack = lapOf(lapRecord, missing);
    assert(lapBack.lap_num == 7 && lapBack.last_lap_ms == 81234 && lapBack.lap_invalid);
    assert(lapBack.lap_distance_m == 1234.5f);

    // Absent fields read as the caller's missing values.
    Record sparseStatus;
    sparseStatus.rowType = 2;
    sparseStatus.set(static_cast<size_t>(field(2, "ers_j")), 3'500'000.0);
    const StatusRow statusBack = statusOf(sparseStatus, missing);
    assert(statusBack.ers_j == 3'500'000 && statusBack.fuel_mix == INT_MIN);
    assert(std::isnan(statusBack.fuel_kg) && !statusBack.drs_allowed);

    // ── Assembler ────────────────────────────────────────────────────────────
    RecordAssembler assembler;
    assembler.setFollowedDriver(4);
    Sink sink;

    // The samples of one time make one record per row.
    const F speedField[] = {{"speed_kph", 210.0}};
    const F rpmFields[] = {{"rpm", 11000.0}, {"rev_lights_pct", 40.0}};
    assembler.apply(1, 4, 10.0f, false, speedField, sink);
    assembler.apply(2, 4, 10.0f, false, rpmFields, sink);
    assert(sink.records.empty());
    // A later sample emits them first.
    const F gearField[] = {{"gear", 6.0}};
    assembler.apply(3, 4, 10.5f, false, gearField, sink);
    assert(sink.records.size() == 1);
    const Record& first = sink.records[0];
    assert(first.rowType == 1 && first.carIdx == 4 && first.session_time == 10.0f);
    assert(value(first, "speed_kph") == 210.0f && value(first, "rpm") == 11000.0f);
    assert(value(first, "rev_lights_pct") == 40.0f && !has(first, "gear"));
    assembler.flush(sink);
    assert(sink.records.size() == 2);
    // A record holds every field merged so far.
    assert(value(sink.records[1], "speed_kph") == 210.0f && value(sink.records[1], "gear") == 6.0f);

    // Type 7 feeds telemetry (drs, slm) and status (drs_allowed); another
    // car's sample reaches only its all_status.
    sink.records.clear();
    const F aeroFields[] = {{"drs", 1.0}, {"slm", 0.0}, {"drs_allowed", 1.0}};
    assembler.apply(7, 4, 11.0f, false, aeroFields, sink);
    assembler.apply(7, 8, 11.0f, false, aeroFields, sink);
    assembler.flush(sink);
    assert(sink.records.size() == 4);
    assert(value(*sink.find(1, 4), "drs") == 1.0f && value(*sink.find(1, 4), "slm") == 0.0f);
    assert(value(*sink.find(2, 4), "drs_allowed") == 1.0f);
    assert(value(*sink.find(9, 4), "drs_allowed") == 1.0f);
    assert(value(*sink.find(9, 8), "drs_allowed") == 1.0f);
    assert(!sink.find(1, 8) && !sink.find(2, 8));

    // available:false withdraws its type's fields and keeps the rest.
    sink.records.clear();
    const F ersFields[] = {{"ers_j", 2'000'000.0}, {"ers_pct", 50.0}, {"ers_mode", 1.0}};
    const F fuelFields[] = {{"fuel_kg", 40.5}};
    assembler.apply(16, 4, 12.0f, false, ersFields, sink);
    assembler.apply(15, 4, 12.0f, false, fuelFields, sink);
    assembler.apply(16, 4, 13.0f, true, {}, sink);
    assembler.flush(sink);
    const Record& withdrawn = sink.records.back();
    assert(withdrawn.rowType == 9 || withdrawn.rowType == 2);
    const Record* status = nullptr;
    for (auto it = sink.records.rbegin(); it != sink.records.rend(); ++it)
        if (it->rowType == 2) { status = &*it; break; }
    assert(status && status->session_time == 13.0f);
    assert(!has(*status, "ers_j") && !has(*status, "ers_mode") && value(*status, "fuel_kg") == 40.5f);
    assert(value(*status, "drs_allowed") == 1.0f);

    // A sample that touches none of a row's fields leaves that row alone.
    sink.records.clear();
    const F drsOnly[] = {{"drs", 0.0}};
    assembler.apply(7, 4, 14.0f, false, drsOnly, sink);
    assembler.flush(sink);
    assert(sink.records.size() == 1 && sink.records[0].rowType == 1);

    // Lap timing: the followed driver's lap and every car's timing.
    sink.records.clear();
    const F lapFields[] = {{"lap_num", 5.0}, {"current_lap_ms", 1500.0}, {"lap_invalid", 0.0}};
    assembler.apply(24, 4, 15.0f, false, lapFields, sink);
    assembler.apply(24, 0, 15.0f, false, lapFields, sink);
    assembler.flush(sink);
    assert(sink.records.size() == 3);
    assert(sink.find(4, 4) && sink.find(7, 4) && sink.find(7, 0) && !sink.find(4, 0));

    // Seed flags reach only the records the seeding samples touch, once.
    sink.records.clear();
    const F position[] = {{"x", 100.0}, {"z", -20.0}};
    assembler.apply(23, 3, 16.0f, false, position, sink, kRecordSeed);
    assembler.apply(21, 4, 16.0f, false, std::span<const F>{}, sink);
    assembler.flush(sink);
    assert(sink.records.size() == 1 && sink.records[0].rowType == 13 && sink.records[0].flags == kRecordSeed);
    assembler.apply(23, 3, 17.0f, false, position, sink);
    assembler.flush(sink);
    assert(sink.records.back().flags == 0);

    // A new followed driver starts its families empty; every car's rows stay.
    assembler.setFollowedDriver(6);
    assert(assembler.state(1, 4)->present == 0 && assembler.state(2, 4)->present == 0);
    assert(has(*assembler.state(7, 4), "lap_num") && has(*assembler.state(13, 3), "x"));
    sink.records.clear();
    assembler.apply(1, 4, 18.0f, false, speedField, sink);
    assembler.flush(sink);
    assert(sink.records.empty());
    assembler.clear();
    assert(assembler.state(7, 4)->present == 0);

    // ── JSON ─────────────────────────────────────────────────────────────────
    Record json;
    json.rowType = 2;
    json.carIdx = 4;
    json.session_time = 2.5f;
    json.set(static_cast<size_t>(field(2, "drs_allowed")), 1.0);
    json.set(static_cast<size_t>(field(2, "fuel_kg")), 12.25);
    assert(recordJson(json) ==
           "{\"type\":\"status\",\"session_time\":2.5,\"player_idx\":4,\"drs_allowed\":true,\"fuel_kg\":12.25}");
    assert(recordJson(timing) == "{\"type\":\"timing\",\"session_time\":12.5,\"cars\":[{\"idx\":9,\"lap_num\":3}]}");
    return 0;
}
