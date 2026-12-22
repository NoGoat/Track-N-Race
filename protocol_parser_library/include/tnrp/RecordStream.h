#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "tnrp/BinaryRows.h"
#include "tnrp/RecordAssembler.h"

namespace tnrp {

// Turns every sampled row the engine sends into records (tnrp/BinaryRows.h,
// tag 6), whatever produced it: the complete JSON rows of live mode and V1-V5
// recordings, the sparse "_v6_type" rows of V6 playback, and the packed tags
// 1-5. Hosts then decode one format and never merge.
//
// Complete rows replace their family's state; V6 samples update only their
// own type's fields, and an available:false sample withdraws them. The rows
// of one call leave as one record per touched family and car and time.
class RecordStream {
public:
    // Whether a row type travels as records.
    static bool isRecordRow(uint8_t rowType);

    // A JSON row of a record family into the state; false for any other row,
    // which the caller sends as JSON.
    bool addJson(std::string_view row);
    // A packed batch (tags 1-6) into the state; false on a malformed batch.
    bool addBinary(const uint8_t* data, size_t len);
    // The records of everything added since the last take, appended to `out`;
    // records of families outside `rowMask` are dropped.
    void take(std::vector<uint8_t>& out, uint32_t rowMask = ~0u);
    // Queues the current state of the families in `rowMask` as seed records
    // of `time` (kRecordSeed): a seek, load or driver switch. The followed
    // families go out even when empty, so a host clears what no longer holds.
    void restate(uint32_t rowMask, float time);

    // The state of the families in `rowMask` touched since the last call, as
    // complete JSON rows: one per followed family, and one row of every known
    // car per per-car family. The strategy calculation reads these.
    void takeCompleteRows(uint32_t rowMask, std::vector<std::string>& out);

    // A new session, recording or driver: forget every value.
    void clear();
    int followedDriver() const { return assembler_.followedDriver(); }
    const bin::Record* state(uint8_t rowType, int car) const { return assembler_.state(rowType, car); }

private:
    void follow(int car);
    void applyFull(const bin::Record& record);
    void emitTo(const bin::Record& record);

    RecordAssembler assembler_;
    std::vector<uint8_t> pending_;
    uint32_t touched_{};
    // The latest sample's time: packed positions carry none of their own.
    float lastTime_{};
    std::vector<RecordAssembler::Field> fields_;
};

}  // namespace tnrp
