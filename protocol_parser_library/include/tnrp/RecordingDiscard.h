#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

namespace tnrp {

// Which finished recordings are deleted as not worth keeping. Never keeps
// every file. NoCompleteLap deletes a file in which no car it holds completed
// a lap. ShorterThan deletes a file holding less than
// RecordingDiscard::minimumSeconds of session time.
enum class RecordingDiscardRule : uint8_t { Never, NoCompleteLap, ShorterThan };

inline const char* toString(RecordingDiscardRule rule) {
    switch (rule) {
        case RecordingDiscardRule::NoCompleteLap: return "no_complete_lap";
        case RecordingDiscardRule::ShorterThan:   return "shorter_than";
        default:                                  return "never";
    }
}

// An unknown name keeps every file.
inline RecordingDiscardRule recordingDiscardRuleFromString(const std::string& s) {
    if (s == "no_complete_lap") return RecordingDiscardRule::NoCompleteLap;
    if (s == "shorter_than")    return RecordingDiscardRule::ShorterThan;
    return RecordingDiscardRule::Never;
}

inline constexpr int kMinDiscardSeconds = 1;
inline constexpr int kMaxDiscardSeconds = 3600;
inline constexpr int kDefaultDiscardSeconds = 60;

inline int clampDiscardSeconds(int seconds) {
    return std::clamp(seconds, kMinDiscardSeconds, kMaxDiscardSeconds);
}

struct RecordingDiscard {
    RecordingDiscardRule rule = RecordingDiscardRule::Never;
    int minimumSeconds = kDefaultDiscardSeconds;  // ShorterThan only
};

// Whether a finished V6 recording falls under the rule. The file is read as
// playback reads it, so a final lap the game never timed still counts as
// complete. False for a file that cannot be read or was not finished cleanly.
bool shouldDiscardRecording(const std::string& path, const RecordingDiscard& discard);

} // namespace tnrp
