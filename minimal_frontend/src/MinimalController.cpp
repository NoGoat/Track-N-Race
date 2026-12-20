#include "MinimalController.h"

#include <tnrp/AnyRow.h>
#include <tnrp/DisplayNames.h>

#include <chrono>
#include <charconv>
#include <sstream>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#ifdef _WIN32
#  include <winsock2.h>
#  include <ws2tcpip.h>
#else
#  include <arpa/inet.h>
#endif

MinimalController::MinimalController(AppSettings settings)
    : settings_(std::move(settings)) {
    // A path cannot legally contain NUL. Trim malformed persisted data at the
    // controller boundary as well as in the platform settings loader so the UI
    // and the filesystem always validate the same visible path.
    if (const size_t terminator = settings_.outputFolder.find('\0');
        terminator != std::string::npos) {
        settings_.outputFolder.resize(terminator);
    }
}

MinimalController::~MinimalController() = default;

void MinimalController::setSessionCallback(SessionCallback callback) {
    std::lock_guard<std::mutex> lock(callbackMutex_);
    sessionCallback_ = std::move(callback);
}

void MinimalController::setRecordingCallback(RecordingCallback callback) {
    std::string status;
    std::string error;
    RecordingCallback installed;
    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        recordingCallback_ = std::move(callback);
        installed = recordingCallback_;
        status = recordingStatus_;
        error = recordingError_;
    }
    if (installed) installed(std::move(status), std::move(error));
}

bool MinimalController::start(std::string& error) {
    if (engine_) return true;

    if (!validateOutputFolder(settings_.outputFolder, error)) {
        publishRecordingState("Not recording", error);
        return false;
    }

    tnrp::Config config;
    config.port = settings_.port;
    config.bindAddress = settings_.bindAddress;
    if (!parseForwardTargets(settings_.forwardTargets, settings_.bindAddress, settings_.port,
                             config.udpForwardTargets, error)) {
        publishError(error);
        return false;
    }
    config.protocol = settings_.protocol;
    config.loggingEnabled = true;
    config.outputDirectory = settings_.outputFolder;
    config.recordingDiscard = settings_.discard;
    config.binaryPlayback = false;
    config.hotRowsAsJson = false;

    // Convert to the private Sink base here, while access is permitted. Passing
    // `this` directly makes std::make_unique attempt the conversion inside the
    // standard-library template, where the private base is inaccessible on MSVC.
    auto* sink = static_cast<tnrp::Sink*>(this);
    engine_ = std::make_unique<tnrp::Engine>(config, sink);
    // onRow() reads session rows only (row id 5), so ask for nothing else.
    // Recording ignores this and stays complete; control rows are never masked.
    engine_->setDataRequirements(1u << 5, 0, 0.0f);
    beginRecordingWatch();
    if (!engine_->startUdp()) {
        error = engine_->udpLastError();
        engine_.reset();
        publishRecordingState("Not recording", error);
        return false;
    }
    return true;
}

bool MinimalController::setOutputFolder(const std::string& folder, std::string& error) {
    if (!validateOutputFolder(folder, error)) {
        publishError(error);
        return false;
    }

    if (engine_) engine_->setLogging(false, settings_.outputFolder);
    settings_.outputFolder = folder;
    if (engine_) {
        beginRecordingWatch();
        engine_->setLogging(true, settings_.outputFolder);
    } else if (!start(error)) {
        return false;
    }
    return true;
}

void MinimalController::setProtocol(tnrp::Override protocol) {
    settings_.protocol = protocol;
    if (engine_) engine_->setOverride(protocol);
}

void MinimalController::setRecordingDiscard(const tnrp::RecordingDiscard& discard) {
    settings_.discard = discard;
    settings_.discard.minimumSeconds = tnrp::clampDiscardSeconds(discard.minimumSeconds);
    if (engine_) engine_->setRecordingDiscard(settings_.discard);
}

bool MinimalController::applyNetwork(const std::string& bindAddress, uint16_t port,
                                     const std::string& forwardTargets,
                                     std::string& error) {
    if (!validateIpv4(bindAddress)) {
        error = "Enter a valid IPv4 address, for example 0.0.0.0 or 127.0.0.1.";
        publishError(error);
        return false;
    }
    if (port == 0) {
        error = "The UDP port must be between 1 and 65535.";
        publishError(error);
        return false;
    }

    std::vector<tnrp::UdpForwardTarget> targets;
    if (!parseForwardTargets(forwardTargets, bindAddress, port, targets, error)) {
        publishError(error);
        return false;
    }
    const std::string previousTargets = settings_.forwardTargets;
    if (engine_ && forwardTargets != previousTargets) {
        // Forwarding is constructor configuration in the existing engine API.
        // Recreate the Minimal-owned engine to apply it without extending libtnrp.
        const AppSettings previous = settings_;
        engine_.reset();
        settings_.bindAddress = bindAddress;
        settings_.port = port;
        settings_.forwardTargets = forwardTargets;
        if (start(error)) return true;

        settings_ = previous;
        std::string restoreError;
        if (!start(restoreError)) {
            error += " The previous UDP endpoint could not be restored: " + restoreError;
        }
        publishError(error);
        return false;
    }
    if (!engine_) {
        const std::string previousAddress = settings_.bindAddress;
        const uint16_t previousPort = settings_.port;
        settings_.bindAddress = bindAddress;
        settings_.port = port;
        settings_.forwardTargets = forwardTargets;
        if (start(error)) return true;
        settings_.bindAddress = previousAddress;
        settings_.port = previousPort;
        settings_.forwardTargets = previousTargets;
        return false;
    }

    const std::string previousAddress = settings_.bindAddress;
    const uint16_t previousPort = settings_.port;
    if (!engine_->restartUdp(port, bindAddress, targets)) {
        error = engine_->udpLastError();
        // Forward targets are unchanged on this path, but re-parse them against
        // the previous endpoint so the restored listener forwards as before.
        std::vector<tnrp::UdpForwardTarget> previousParsed;
        std::string parseError;
        parseForwardTargets(previousTargets, previousAddress, previousPort,
                            previousParsed, parseError);
        if (!engine_->restartUdp(previousPort, previousAddress,
                                 std::move(previousParsed))) {
            error += " The previous UDP endpoint could not be restored: "
                  + engine_->udpLastError();
        }
        publishError(error);
        return false;
    }

    settings_.bindAddress = bindAddress;
    settings_.port = port;
    settings_.forwardTargets = forwardTargets;
    publishError({});
    return true;
}

bool MinimalController::parseForwardTargets(const std::string& text, const std::string& bindAddress, uint16_t port,
                                            std::vector<tnrp::UdpForwardTarget>& targets,
                                            std::string& error) {
    std::string separated = text;
    for (char& c : separated) if (c == ',' || c == ';') c = ' ';
    std::istringstream input(separated);
    std::string item;
    while (input >> item) {
        const size_t colon = item.find(':');
        unsigned destinationPort = 0;
        const std::string address = item.substr(0, colon);
        const char* begin = item.data() + (colon == std::string::npos ? item.size() : colon + 1);
        const char* end = item.data() + item.size();
        const auto parsed = std::from_chars(begin, end, destinationPort);
        if (colon == std::string::npos || !validateIpv4(address) ||
            address == "0.0.0.0" || parsed.ec != std::errc{} || parsed.ptr != end ||
            destinationPort == 0 || destinationPort > 65535 ||
            (destinationPort == port && (address == bindAddress || address.rfind("127.", 0) == 0)) ||
            targets.size() >= tnrp::kMaxUdpForwardTargets) {
            error = "Enter up to 15 IPv4:port destinations separated by commas. "
                    "Use ports from 1 to 65535 and do not forward back to this listener. "
                    "Leave empty to disable forwarding.";
            return false;
        }
        bool duplicate = false;
        for (const auto& target : targets)
            if (target.address == address && target.port == destinationPort) duplicate = true;
        if (!duplicate) targets.push_back({address, static_cast<uint16_t>(destinationPort)});
    }
    return true;
}

bool MinimalController::validateOutputFolder(const std::string& folder, std::string& error) {
    if (folder.empty()) {
        error = "Select a recording folder before recording can start.";
        return false;
    }

    std::error_code ec;
    // Settings and picker paths are stored as UTF-8. Constructing from a
    // u8string keeps that encoding contract and replaces deprecated u8path().
    const std::u8string utf8Folder(folder.begin(), folder.end());
    const std::filesystem::path directory(utf8Folder);
    if (!std::filesystem::is_directory(directory, ec) || ec) {
        error = "The selected recording folder does not exist.";
        return false;
    }

    const auto nonce = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    const std::filesystem::path probe =
        directory / (".tnr-minimal-write-test-" + std::to_string(nonce));
    {
        std::ofstream stream(probe, std::ios::binary | std::ios::trunc);
        if (!stream) {
            error = "The selected recording folder is not writable.";
            return false;
        }
    }
    std::filesystem::remove(probe, ec);
    if (ec) {
        error = "The selected recording folder is writable, but temporary files cannot be removed.";
        return false;
    }
    return true;
}

bool MinimalController::validateIpv4(const std::string& address) {
    in_addr parsed{};
    return !address.empty() && ::inet_pton(AF_INET, address.c_str(), &parsed) == 1;
}

void MinimalController::onRow(const std::string& json) {
    std::optional<tnrp::AnyRow> row = tnrp::parseRow(std::string_view(json));
    if (!row) return;

    const auto* session = std::get_if<tnrp::SessionRow>(&*row);
    if (!session) return;

    checkRecordingFile();

    SessionCallback callback;
    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        callback = sessionCallback_;
    }
    if (callback) {
        callback(std::string(tnrp::circuitName(session->track_id)),
                 std::string(tnrp::sessionName(session->session_type)));
    }
}

void MinimalController::beginRecordingWatch() {
    std::unordered_set<std::string> recordings;
    std::error_code ec;
    const std::filesystem::path directory(
        std::u8string(settings_.outputFolder.begin(), settings_.outputFolder.end()));
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (it->is_regular_file(ec) && it->path().extension() == ".tnrd") {
            const auto u8path = it->path().u8string();
            recordings.emplace(u8path.begin(), u8path.end());
        }
    }
    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        knownRecordings_ = std::move(recordings);
        sessionSeen_ = false;
        recordingFileSeen_ = false;
    }
    publishRecordingState("Ready - waiting for session");
}

void MinimalController::checkRecordingFile() {
    bool firstSession = false;
    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        if (recordingFileSeen_) return;
        if (!sessionSeen_) {
            sessionSeen_ = true;
            firstSessionSeen_ = std::chrono::steady_clock::now();
            firstSession = true;
        }
    }

    std::error_code ec;
    bool found = false;
    const std::filesystem::path directory(
        std::u8string(settings_.outputFolder.begin(), settings_.outputFolder.end()));
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != ".tnrd") continue;
        const auto u8path = it->path().u8string();
        const std::string path(u8path.begin(), u8path.end());
        std::lock_guard<std::mutex> lock(callbackMutex_);
        if (!knownRecordings_.contains(path)) {
            recordingFileSeen_ = true;
            found = true;
            break;
        }
    }

    if (found) {
        publishRecordingState("Recording");
        return;
    }
    if (ec) {
        publishRecordingState("Not recording",
            "The recording folder could not be checked: " + ec.message());
        return;
    }

    std::chrono::steady_clock::time_point firstSeen;
    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        firstSeen = firstSessionSeen_;
    }
    if (!firstSession && std::chrono::steady_clock::now() - firstSeen > std::chrono::seconds(3)) {
        publishRecordingState("Not recording",
            "Telemetry was received, but libtnrp did not create a recording file.");
    }
}

void MinimalController::publishRecordingState(std::string status, std::string error) {
    RecordingCallback callback;
    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        if (recordingStatus_ == status && recordingError_ == error) return;
        recordingStatus_ = std::move(status);
        recordingError_ = std::move(error);
        callback = recordingCallback_;
        status = recordingStatus_;
        error = recordingError_;
    }
    if (callback) callback(std::move(status), std::move(error));
}

void MinimalController::publishError(const std::string& error) {
    std::string status;
    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        status = recordingStatus_;
    }
    publishRecordingState(std::move(status), error);
}
