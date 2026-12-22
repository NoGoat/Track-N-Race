#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>

#include <array>
#include <limits>
#include <optional>
#include <vector>

#include <tnrp/AnyRow.h>
#include <tnrp/BinaryRows.h>

// The live and playback streams arrive as records (tnrp/RecordRowState.h).
// What still carries TNRD V6 field patches as JSON is a recording's own
// history: a seek flush's rows without column history and playback_lap_data.
// This merges those into rows, marking absent values so widgets and charts
// render a genuine missing-data state.
constexpr int kPlaybackMissingInt = std::numeric_limits<int>::min();

struct PlaybackDecodedRow {
    tnrp::AnyRow row;
    QByteArray normalizedJson;
    QJsonObject normalizedObject;
    bool sparse = false;
};

class PlaybackPatchMerger {
public:
    std::optional<PlaybackDecodedRow> decode(const QByteArray& json);
    // Merges one already-parsed row without re-serialising it: a V6 patch
    // (with _v6_type) returns the merged state of its row type and sets
    // *sparse; any other row is returned unchanged.
    QJsonObject mergeObject(const QJsonObject& row, bool* sparse);
    void clear() { states_.clear(); }

private:
    QHash<QString, QJsonObject> states_;
};

// The fields one TNRD V6 data type carries (Electron's V6_PATCH_FIELDS). An
// `available:false` sample of that type withdraws exactly these fields.
std::vector<const char*> playbackPatchFields(int v6Type);
