#pragma once

#include <string>
#include <string_view>
#include <utility>

namespace tnrp {

// Short names read from a recording's file name, which is
// <game>_<track>_<session>_<YYYY-MM-DD>T<HH-MM-SS>…  Every function returns an
// empty string when the name does not carry the part asked for.
// (Electron's renderer keeps a line-for-line copy in lib/secondaryFile.ts.)

// "24 Sep".
std::string recordingDateLabel(std::string_view filename);
// "16:31".
std::string recordingTimeLabel(std::string_view filename);
// "Sprint Shootout", "Race", ….
std::string recordingSessionLabel(std::string_view filename);

// The labels two open files are told apart by: each file's date, with the
// time added to both when they are from the same day ("24 Sep 16:31").
std::pair<std::string, std::string> fileDateLabels(std::string_view fileA, std::string_view fileB);

// {"dateA","dateB","sessionA","sessionB"} for the bridges; fileB may be empty.
std::string recordingFileLabelsJson(std::string_view fileA, std::string_view fileB);

} // namespace tnrp
