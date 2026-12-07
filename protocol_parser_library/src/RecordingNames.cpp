#include "tnrp/RecordingNames.h"

#include <array>
#include <cctype>
#include <optional>

namespace tnrp {
namespace {

struct Stamp {
    int month = 0;
    int day = 0;
    std::string_view hour;
    std::string_view minute;
};

bool digits(std::string_view s, size_t at, size_t count) {
    if (at + count > s.size()) return false;
    for (size_t i = at; i < at + count; ++i)
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) return false;
    return true;
}

int number(std::string_view s) {
    int value = 0;
    for (char c : s) value = value * 10 + (c - '0');
    return value;
}

// The first YYYY-MM-DDTHH-MM in the name.
std::optional<Stamp> findStamp(std::string_view name) {
    for (size_t i = 0; i + 16 <= name.size(); ++i) {
        if (!digits(name, i, 4) || name[i + 4] != '-' || !digits(name, i + 5, 2) || name[i + 7] != '-' ||
            !digits(name, i + 8, 2) || name[i + 10] != 'T' || !digits(name, i + 11, 2) ||
            name[i + 13] != '-' || !digits(name, i + 14, 2))
            continue;
        return Stamp{number(name.substr(i + 5, 2)), number(name.substr(i + 8, 2)),
                     name.substr(i + 11, 2), name.substr(i + 14, 2)};
    }
    return std::nullopt;
}

void appendEscaped(std::string& out, std::string_view value) {
    out += '"';
    for (char c : value) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    out += '"';
}

} // namespace

std::string recordingDateLabel(std::string_view filename) {
    static constexpr std::array<const char*, 12> kMonths{
        "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const auto stamp = findStamp(filename);
    if (!stamp || stamp->month < 1 || stamp->month > 12) return {};
    return std::to_string(stamp->day) + ' ' + kMonths[size_t(stamp->month - 1)];
}

std::string recordingTimeLabel(std::string_view filename) {
    const auto stamp = findStamp(filename);
    if (!stamp) return {};
    return std::string(stamp->hour) + ':' + std::string(stamp->minute);
}

std::string recordingSessionLabel(std::string_view filename) {
    std::string name(filename);
    for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
    static constexpr std::array<std::pair<const char*, const char*>, 6> kTokens{{
        {"_sprint_shootout", "Sprint Shootout"},
        {"_sprint_", "Sprint"},
        {"_qualifying", "Qualifying"},
        {"_practice", "Practice"},
        {"_time_trial", "Time Trial"},
        {"_race", "Race"},
    }};
    for (const auto& [token, label] : kTokens)
        if (name.find(token) != std::string::npos) return label;
    return {};
}

std::pair<std::string, std::string> fileDateLabels(std::string_view fileA, std::string_view fileB) {
    std::string a = recordingDateLabel(fileA);
    std::string b = recordingDateLabel(fileB);
    if (!a.empty() && a == b) {
        const std::string ta = recordingTimeLabel(fileA);
        const std::string tb = recordingTimeLabel(fileB);
        if (!ta.empty()) a += ' ' + ta;
        if (!tb.empty()) b += ' ' + tb;
    }
    return {a, b};
}

std::string recordingFileLabelsJson(std::string_view fileA, std::string_view fileB) {
    const auto [dateA, dateB] = fileDateLabels(fileA, fileB);
    std::string out = "{\"dateA\":";
    appendEscaped(out, dateA);
    out += ",\"dateB\":";
    appendEscaped(out, dateB);
    out += ",\"sessionA\":";
    appendEscaped(out, recordingSessionLabel(fileA));
    out += ",\"sessionB\":";
    appendEscaped(out, recordingSessionLabel(fileB));
    out += '}';
    return out;
}

} // namespace tnrp
