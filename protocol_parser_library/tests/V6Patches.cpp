#include "tnrp/BinaryRows.h"

#include <cassert>
#include <type_traits>
#include <utility>
#include <vector>

using namespace tnrp::bin;

namespace {

V6Patch patch(uint8_t v6Type, float time, std::vector<std::pair<size_t, double>> fields,
              bool unavailable = false) {
    V6Patch p;
    p.v6Type = v6Type;
    p.rowType = v6PatchRowType(v6Type);
    p.playerIdx = 4;
    p.session_time = time;
    p.unavailable = unavailable;
    for (const auto& [field, value] : fields) {
        p.values[field] = value;
        p.mask |= 1u << field;
    }
    return p;
}

std::vector<V6Patch> decodePatches(const std::vector<uint8_t>& batch) {
    std::vector<V6Patch> out;
    const bool ok = decodeBatch(batch.data(), batch.size(), [&](auto&& row) {
        if constexpr (std::is_same_v<std::decay_t<decltype(row)>, V6Patch>) out.push_back(row);
        else assert(false);
    });
    assert(ok);
    return out;
}

}  // namespace

int main() {
    // A patch carries its header and only the fields its mask names.
    std::vector<uint8_t> batch;
    encodeV6Patch(batch, patch(2, 12.5f, {{0, 11000.0}, {2, 255.0}}));
    encodeV6Patch(batch, patch(21, 12.5f, {{1, -1.25}}));
    assert(batch.size() == (kV6PatchHeaderSize + 2 * 8) + (kV6PatchHeaderSize + 8));

    std::vector<std::pair<uint8_t, size_t>> records;
    assert(forEachPackedRecord(batch.data(), batch.size(), [&](uint8_t rowType, const uint8_t*, size_t length) {
        records.emplace_back(rowType, length);
    }));
    assert(records.size() == 2);
    assert(records[0] == std::make_pair(uint8_t{1}, kV6PatchHeaderSize + 16));
    assert(records[1] == std::make_pair(uint8_t{11}, kV6PatchHeaderSize + 8));
    // Selecting by row type keeps or drops a patch whole.
    std::vector<uint8_t> motionOnly;
    assert(appendFilteredBatch(motionOnly, batch.data(), batch.size(), 1u << 11));
    assert(motionOnly.size() == kV6PatchHeaderSize + 8);

    const auto decoded = decodePatches(batch);
    assert(decoded.size() == 2);
    assert(decoded[0].rowType == 1 && decoded[0].v6Type == 2 && decoded[0].playerIdx == 4);
    assert(decoded[0].session_time == 12.5f && decoded[0].mask == 0b101 && !decoded[0].unavailable);
    assert(decoded[0].values[0] == 11000.0 && decoded[0].values[2] == 255.0);
    assert(decoded[1].rowType == 11 && decoded[1].mask == 0b010 && decoded[1].values[1] == -1.25);

    // A cut header, a field the type lacks, or a type in the wrong row are malformed.
    assert(!forEachPackedRecord(batch.data(), kV6PatchHeaderSize - 1, [](uint8_t, const uint8_t*, size_t) {}));
    std::vector<uint8_t> bad;
    encodeV6Patch(bad, patch(1, 1.0f, {{1, 3.0}}));
    assert(!decodeBatch(bad.data(), bad.size(), [](auto&&) {}));
    bad.clear();
    V6Patch wrongRow = patch(21, 1.0f, {{0, 1.0}});
    wrongRow.rowType = 1;
    encodeV6Patch(bad, wrongRow);
    assert(!decodeBatch(bad.data(), bad.size(), [](auto&&) {}));

    return 0;
}
