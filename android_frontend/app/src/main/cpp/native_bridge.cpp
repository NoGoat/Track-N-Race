#include <jni.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string_view>
#include <string>
#include <vector>

#include "tnrp/AnalysisMapPaint.h"
#include "tnrp/Config.h"
#include "tnrp/BinaryRows.h"
#include "tnrp/PairCrypto.h"
#include "tnrp/Engine.h"
#include "tnrp/ParquetExport.h"
#include "tnrp/PairServer.h"
#include "tnrp/RowPairing.h"
#include "tnrp/Sink.h"
#include "tnrp/TnrdReader.h"
#include "tnrp/Updates.h"
#include "tnrp/RecordingNames.h"
#include "tnrp/LapDelta.h"
#include "tnrp/PairServer.h"
#include "tnrp/PhoneRecording.h"
#include "tnrp/SecondaryStream.h"

namespace {

JavaVM* gVm = nullptr;
std::mutex gMutex;

// Detaches a native thread this file attached, when that thread exits.
struct ThreadAttachment {
    bool attached = false;
    ~ThreadAttachment() {
        if (attached && gVm) gVm->DetachCurrentThread();
    }
};
thread_local ThreadAttachment tAttachment;

// The families the Kotlin decoder reads from a packed batch: every record row
// type, which covers the fixed rows a seek flush before V6 carries
// (telemetry, motion, motion_ex, positions).
constexpr uint32_t kPhoneBinaryMask = [] {
    uint32_t mask = 0;
    for (const uint8_t rowType : tnrp::bin::kRecordRowTypes) mask |= 1u << rowType;
    return mask;
}();

bool filterPhoneBinary(std::vector<uint8_t>& rows, const uint8_t* data, size_t len) {
    rows.clear();
    rows.reserve(len);
    return tnrp::bin::appendFilteredBatch(rows, data, len, kPhoneBinaryMask) && !rows.empty();
}

JNIEnv* attachedEnvironment();

class AndroidSink final : public tnrp::Sink {
public:
    AndroidSink(JNIEnv* env, jobject receiver)
        : receiver_(env->NewGlobalRef(receiver)) {
        jclass cls = env->GetObjectClass(receiver);
        onRow_ = env->GetMethodID(cls, "onNativeRow", "(Ljava/lang/String;)V");
        onBinary_ = env->GetMethodID(cls, "onNativeBinary", "([B)V");
        onHistory_ = env->GetMethodID(cls, "onNativeHistory", "(Ljava/nio/ByteBuffer;)V");
        env->DeleteLocalRef(cls);
    }

    ~AndroidSink() override {
        JNIEnv* env = environment();
        if (env && receiver_) env->DeleteGlobalRef(receiver_);
    }

    void onRow(const std::string& json) override {
        // A recording's lap catalogue carries every block's status history;
        // the phone needs only each lap's times and compound, and the
        // recording's race events, as a paired phone receives it.
        if (std::string_view(json).starts_with("{\"type\":\"playback_lap_blocks\"")) {
            deliver(tnrp::pairPhoneLapBlocks(json));
            return;
        }
        deliver(json);
    }

    void deliver(const std::string& json) {
        JNIEnv* env = environment();
        if (!env || !receiver_ || !onRow_) return;

        jstring value = env->NewStringUTF(json.c_str());
        if (value) {
            env->CallVoidMethod(receiver_, onRow_, value);
            env->DeleteLocalRef(value);
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

    void onBinary(const uint8_t* data, size_t len) override {
        // The engine has already narrowed the batch to the subscribed
        // families; keep only the ones the Kotlin decoder reads.
        thread_local std::vector<uint8_t> rows;
        if (!filterPhoneBinary(rows, data, len)) return;
        deliverBinary(rows.data(), rows.size());
    }

    // A playback seek: the reset the app applies to its timeline, then the
    // window's packed rows and its cold rows. The engine sends the panel rows
    // at the cursor straight after this. A V6 recording's seek carries columnar
    // history ("V6H1") instead of packed rows; the phone reads its history per
    // lap and asks seeks for none, so that block is skipped. Listening for the
    // game, the same call carries a graph page's history refill
    // (nativeSetLiveHistory): all history, as V6H1, which the app decodes.
    void onSeekFlush(std::shared_ptr<const std::vector<uint8_t>> binStore,
                     size_t binBegin, size_t binEnd, std::string&& coldJson,
                     float currentLapStart, int lapNum, bool allHistory,
                     uint64_t, bool, uint32_t, float) override {
        if (!allHistory) {
            char flush[128];
            std::snprintf(flush, sizeof(flush),
                "{\"type\":\"playback_seek_flush\",\"currentLapStart\":%.9g,\"lapNum\":%d}",
                currentLapStart, lapNum);
            deliver(flush);
        }
        if (binStore && binEnd > binBegin && binEnd <= binStore->size()) {
            const uint8_t* data = binStore->data() + binBegin;
            const size_t len = binEnd - binBegin;
            const bool columnar = len >= 4 && std::memcmp(data, "V6H1", 4) == 0;
            if (!columnar) onBinary(data, len);
            else if (allHistory) deliverHistory(data, len);
        }
        size_t start = 0;
        while (start < coldJson.size()) {
            size_t end = coldJson.find('\n', start);
            if (end == std::string::npos) end = coldJson.size();
            if (end > start) deliver(coldJson.substr(start, end - start));
            start = end + 1;
        }
    }

    void deliverBinary(const uint8_t* data, size_t len) {
        JNIEnv* env = environment();
        if (!env || !receiver_ || !onBinary_) return;

        jbyteArray value = env->NewByteArray(static_cast<jsize>(len));
        if (value) {
            env->SetByteArrayRegion(value, 0, static_cast<jsize>(len),
                reinterpret_cast<const jbyte*>(data));
            env->CallVoidMethod(receiver_, onBinary_, value);
            env->DeleteLocalRef(value);
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

    // The payload is lent for the call only: the app decodes it before
    // returning, so a whole session's history is never copied to its heap.
    void deliverHistory(const uint8_t* data, size_t len) {
        JNIEnv* env = environment();
        if (!env || !receiver_ || !onHistory_) return;

        jobject value = env->NewDirectByteBuffer(
            const_cast<uint8_t*>(data), static_cast<jlong>(len));
        if (value) {
            env->CallVoidMethod(receiver_, onHistory_, value);
            env->DeleteLocalRef(value);
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

private:
    // An engine thread delivers many rows, so it attaches to the VM once and
    // stays attached until it exits, rather than around every row.
    JNIEnv* environment() const {
        JNIEnv* env = nullptr;
        const jint state = gVm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
        if (state == JNI_OK) return env;
        if (state != JNI_EDETACHED ||
            gVm->AttachCurrentThread(&env, nullptr) != JNI_OK) return nullptr;
        tAttachment.attached = true;
        return env;
    }

    jobject receiver_{};
    jmethodID onRow_{};
    jmethodID onBinary_{};
    jmethodID onHistory_{};
};

// Logical row ids (Engine's rowTypeOf) the Kotlin store consumes: telemetry (its
// packed binary lane is gated by this bit too), status, damage, lap, session,
// race_event (the Session tab's event feed, which has to accumulate whatever
// page is open), timing, participants, all_status, tyre_sets and positions.
// Everything else libtnrp can produce -- motion, session_history_fastest (a full
// lap/stint history per car in V6) -- would be marshalled through JNI and
// JSON-parsed on the source thread only to be discarded. Strategy is added
// only while its tab is open (nativeSetLiveStrategy), motion and motion_ex
// only while a graph page keeps them (nativeSetLiveHistory). Control rows
// (protocol_*, recording_error, ...) carry no row id and are never masked, and
// recording ignores the mask, so TNRD files still contain every row.
constexpr uint32_t kAndroidRowMask =
    (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6) |
    (1u << 7) | (1u << 8) | (1u << 9) | (1u << 10) | (1u << 13);
constexpr uint32_t kStrategyRowBit = 1u << 15;
// The chart families a graph page may have refilled (Engine's historical rows):
// telemetry, status, damage, lap, motion and motion_ex.
constexpr uint32_t kHistoryRowMask =
    (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 11) | (1u << 12);

// One engine at a time: listening for the game, or playing a recording. A
// call takes its own reference, so a slow seek or lap read finishing after
// stop() still has an engine, and the engine always goes before its sink.
struct Session {
    std::unique_ptr<AndroidSink> sink;
    std::unique_ptr<tnrp::Engine> engine;

    // Listening for the game: what the open page adds to kAndroidRowMask.
    std::atomic<bool> liveStrategy{false};
    std::atomic<uint32_t> liveHistoryMask{0};
    std::atomic<float> liveHistoryWindow{0.0f};
    // Started by nativeStart, as opposed to a recording being played.
    bool listening = false;
    // The recording compared with the one playing (nativeOpenSecondary); gMutex.
    std::shared_ptr<struct SecondaryFile> secondary;

    ~Session();
};

// File B of the second-file comparison: tnrp::SecondaryStream streams its rows
// at its place on the engine's lap-synced clock, as the desktop does, and its
// reader also answers B's lap reads (charts, Analysis, lap pickers), so B is
// loaded once.
// Each batch reaches NativeTelemetry.onSecondaryBatch on the stream's thread.
struct SecondaryFile {
    SecondaryFile(JNIEnv* env, jobject receiver) : receiver(env->NewGlobalRef(receiver)) {
        jclass cls = env->GetObjectClass(receiver);
        onBatch = env->GetMethodID(cls, "onSecondaryBatch", "(Ljava/lang/String;[BZIFF)V");
        env->DeleteLocalRef(cls);
        stream.setBatchCallback([this](std::unique_ptr<tnrp::SecondaryStreamBatch> batch) { deliver(*batch); });
    }
    ~SecondaryFile() {
        stream.setBatchCallback({});   // waits for a batch being delivered
        if (JNIEnv* env = attachedEnvironment(); env && receiver) env->DeleteGlobalRef(receiver);
    }

    void deliver(const tnrp::SecondaryStreamBatch& batch) {
        JNIEnv* env = attachedEnvironment();
        if (!env || !receiver || !onBatch) return;
        // A recording before V6 flushes its history as packed rows and JSON,
        // as file A's seek does; V6 history columns are read per lap instead.
        std::string json = batch.flush && !batch.historyJson.empty()
            ? batch.historyJson + "\n" + batch.json : batch.json;
        thread_local std::vector<uint8_t> rows;
        thread_local std::vector<uint8_t> packed;
        packed.clear();
        if (batch.flush && !batch.historyBinary.empty() &&
            filterPhoneBinary(rows, batch.historyBinary.data(), batch.historyBinary.size()))
            packed.insert(packed.end(), rows.begin(), rows.end());
        jbyteArray binary = nullptr;
        if (!batch.binary.empty() && filterPhoneBinary(rows, batch.binary.data(), batch.binary.size()))
            packed.insert(packed.end(), rows.begin(), rows.end());
        if (!packed.empty()) {
            binary = env->NewByteArray(static_cast<jsize>(packed.size()));
            if (binary) env->SetByteArrayRegion(binary, 0, static_cast<jsize>(packed.size()),
                                                reinterpret_cast<const jbyte*>(packed.data()));
        }
        jstring text = env->NewStringUTF(json.c_str());
        env->CallVoidMethod(receiver, onBatch, text, binary, batch.flush ? JNI_TRUE : JNI_FALSE,
                            static_cast<jint>(batch.lapNum), static_cast<jfloat>(batch.lapStart),
                            static_cast<jfloat>(batch.time));
        if (text) env->DeleteLocalRef(text);
        if (binary) env->DeleteLocalRef(binary);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }

    jobject receiver{};
    jmethodID onBatch{};
    tnrp::SecondaryStream stream;   // last: its thread stops before the rest goes
};

Session::~Session() {
    engine.reset();
    secondary.reset();
}

std::shared_ptr<Session> gSession;

// An engine or stream thread delivers many rows, so it attaches to the VM once
// and stays attached until it exits.
JNIEnv* attachedEnvironment() {
    JNIEnv* env = nullptr;
    const jint state = gVm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (state == JNI_OK) return env;
    if (state != JNI_EDETACHED || gVm->AttachCurrentThread(&env, nullptr) != JNI_OK) return nullptr;
    tAttachment.attached = true;
    return env;
}

std::shared_ptr<SecondaryFile> secondaryOf(const std::shared_ptr<Session>& current) {
    if (!current) return nullptr;
    std::lock_guard lock(gMutex);
    return current->secondary;
}

void stopLocked() {
    gSession.reset();
}

std::shared_ptr<Session> session() {
    std::lock_guard lock(gMutex);
    return gSession;
}

tnrp::Config androidConfig() {
    tnrp::Config config;
    config.bindAddress = "0.0.0.0";
    config.protocol = tnrp::Override::Auto;
    config.hotRowsAsJson = false;
    // The desktop's engine mode: packed hot rows, seeks as a flush, V6
    // recordings as sparse field patches and their seek history read
    // columnar on the history handle.
    config.binaryPlayback = true;
    config.sparseV6Playback = true;
    config.columnarV6History = true;
    // binaryPlayback also keeps the live session in memory
    // (Config::retainLiveSession), as on the desktop: a graph page's history is
    // refilled from it (nativeSetLiveHistory), and a recording switched on
    // mid-session starts from the session's start.
    return config;
}

std::string utf8(JNIEnv* env, jstring value);

// The destinations every datagram is copied to, from parallel arrays.
std::vector<tnrp::UdpForwardTarget> forwardTargets(
    JNIEnv* env, jobjectArray addresses, jintArray ports) {
    std::vector<tnrp::UdpForwardTarget> targets;
    if (!addresses || !ports) return targets;
    const jsize count = std::min(env->GetArrayLength(addresses), env->GetArrayLength(ports));
    std::vector<jint> values(static_cast<size_t>(count));
    env->GetIntArrayRegion(ports, 0, count, values.data());
    targets.reserve(static_cast<size_t>(count));
    for (jsize index = 0; index < count; ++index) {
        auto* address = static_cast<jstring>(env->GetObjectArrayElement(addresses, index));
        targets.push_back({utf8(env, address), static_cast<uint16_t>(values[static_cast<size_t>(index)])});
        env->DeleteLocalRef(address);
    }
    return targets;
}

// Listening for the game: the rows streamed and the history kept for the open
// page. The engine backfills a history family when it is newly asked for, so
// `refill` asks for none first: the phone's history of a family starts over
// whenever its page opens, whatever the engine was last asked.
void applyLiveRequirements(Session& current, bool refill) {
    const uint32_t history = current.liveHistoryMask.load();
    const float window = current.liveHistoryWindow.load();
    const uint32_t stream = kAndroidRowMask | history |
        (current.liveStrategy.load() ? kStrategyRowBit : 0u);
    if (refill) current.engine->setDataRequirements(stream, 0, window);
    current.engine->setDataRequirements(stream, history, window);
}

} // namespace

extern "C" jint JNI_OnLoad(JavaVM* vm, void*) {
    gVm = vm;
    return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeStart(
    JNIEnv* env, jobject receiver, jint port, jobjectArray forwardAddresses, jintArray forwardPorts) {
    std::lock_guard lock(gMutex);
    stopLocked();

    tnrp::Config config = androidConfig();
    config.port = static_cast<uint16_t>(port);
    config.udpForwardTargets = forwardTargets(env, forwardAddresses, forwardPorts);

    auto next = std::make_shared<Session>();
    next->listening = true;
    next->sink = std::make_unique<AndroidSink>(env, receiver);
    next->engine = std::make_unique<tnrp::Engine>(config, next->sink.get());
    if (!next->engine->startUdp()) {
        const std::string error = next->engine->udpLastError();
        return env->NewStringUTF(error.empty() ? "Unable to bind UDP listener" : error.c_str());
    }
    next->engine->setDataRequirements(kAndroidRowMask, 0, 0.0f);
    gSession = std::move(next);
    return nullptr;
}

// The record field tables the Kotlin decoder reads records by (RecordSchema).
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeRecordSchemaJson(JNIEnv* env, jclass) {
    return env->NewStringUTF(tnrp::bin::recordSchemaJson().c_str());
}

// Rebinds the running listener; its session, recording and requirements stay.
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeRestartUdp(
    JNIEnv* env, jobject, jint port, jobjectArray forwardAddresses, jintArray forwardPorts) {
    auto current = session();
    if (!current || !current->listening) return env->NewStringUTF("No UDP listener to restart");
    if (current->engine->restartUdp(static_cast<uint16_t>(port), "0.0.0.0",
                                    forwardTargets(env, forwardAddresses, forwardPorts))) {
        return nullptr;
    }
    const std::string error = current->engine->udpLastError();
    return env->NewStringUTF(error.empty() ? "Unable to bind UDP listener" : error.c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeStop(JNIEnv*, jobject) {
    std::lock_guard lock(gMutex);
    stopLocked();
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSetRecording(
    JNIEnv* env, jobject, jboolean enabled, jstring outputDirectory) {
    std::lock_guard lock(gMutex);
    if (!gSession) return;

    std::string directory;
    if (outputDirectory) {
        const char* utf = env->GetStringUTFChars(outputDirectory, nullptr);
        if (utf) {
            directory = utf;
            env->ReleaseStringUTFChars(outputDirectory, utf);
        }
    }
    gSession->engine->setLogging(enabled == JNI_TRUE, directory);
}

// Which finished recordings are deleted: "never", "no_complete_lap" or
// "shorter_than" with its seconds.
extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSetRecordingDiscard(
    JNIEnv* env, jobject, jstring rule, jint minimumSeconds) {
    std::lock_guard lock(gMutex);
    if (!gSession || !rule) return;
    tnrp::RecordingDiscard discard;
    if (const char* utf = env->GetStringUTFChars(rule, nullptr)) {
        discard.rule = tnrp::recordingDiscardRuleFromString(utf);
        env->ReleaseStringUTFChars(rule, utf);
    }
    discard.minimumSeconds = tnrp::clampDiscardSeconds(minimumSeconds);
    gSession->engine->setRecordingDiscard(discard);
}

// Exempts a file about to be opened from that rule, before the session that
// may still be recording it stops.
extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeKeepRecording(JNIEnv* env, jobject, jstring path) {
    std::lock_guard lock(gMutex);
    if (!gSession || !path) return;
    if (const char* utf = env->GetStringUTFChars(path, nullptr)) {
        gSession->engine->keepRecording(utf);
        env->ReleaseStringUTFChars(path, utf);
    }
}


// ── Recording playback ───────────────────────────────────────────────────
// A recording on the phone plays through the same engine the desktop uses,
// with no UDP listener. Its rows reach the store exactly as live rows do.

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeOpenRecording(
    JNIEnv* env, jobject receiver, jstring path) {
    const std::string file = utf8(env, path);
    auto next = std::make_shared<Session>();
    next->sink = std::make_unique<AndroidSink>(env, receiver);
    next->engine = std::make_unique<tnrp::Engine>(androidConfig(), next->sink.get());
    {
        std::lock_guard lock(gMutex);
        stopLocked();
        gSession = next;
    }
    std::string error;
    if (next->engine->playerLoad(file, &error)) return nullptr;
    {
        std::lock_guard lock(gMutex);
        if (gSession == next) stopLocked();
    }
    return env->NewStringUTF(error.empty() ? "Could not open the recording" : error.c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativePlay(JNIEnv*, jobject) {
    if (auto current = session()) current->engine->playerPlay();
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativePause(JNIEnv*, jobject) {
    if (auto current = session()) current->engine->playerPause();
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeRequestSeek(JNIEnv*, jobject, jlong requestId) {
    if (auto current = session()) current->engine->playerRequestSeek(static_cast<uint64_t>(requestId));
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSeek(
    JNIEnv*, jobject, jfloat fraction, jlong requestId) {
    if (auto current = session())
        // State at the cursor only: the phone's history comes from lap reads.
        current->engine->playerSeek(fraction, false, static_cast<uint64_t>(requestId), 0u);
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSetSpeed(JNIEnv*, jobject, jfloat speed) {
    if (auto current = session()) current->engine->playerSetSpeed(speed);
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSetDriver(JNIEnv*, jobject, jint driver) {
    if (auto current = session()) current->engine->playerSetDriver(driver);
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSetRequirements(
    JNIEnv* env, jobject, jint streamMask, jintArray v6Types) {
    auto current = session();
    if (!current) return;
    std::vector<uint8_t> types;
    if (v6Types) {
        const jsize count = env->GetArrayLength(v6Types);
        std::vector<jint> values(static_cast<size_t>(count));
        if (count > 0) env->GetIntArrayRegion(v6Types, 0, count, values.data());
        for (jint value : values)
            if (value > 0 && value < 256) types.push_back(static_cast<uint8_t>(value));
    }
    current->engine->setPhoneRequirements(static_cast<uint32_t>(streamMask), types);
}

// Live listening keeps kAndroidRowMask whatever page is open; the Strategy
// snapshot is worth switching off while nothing shows it. Its inputs are
// always parsed, so turning it on emits a current snapshot at once.
extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSetLiveStrategy(
    JNIEnv*, jobject, jboolean enabled) {
    auto current = session();
    if (!current) return;
    current->liveStrategy.store(enabled == JNI_TRUE);
    applyLiveRequirements(*current, false);
}

// Listening for the game: the open graph page's row families (rowMask, 0 for
// none) are streamed, and their history is read back from the session the
// engine keeps, windowSeconds behind now or all of it when negative. It
// arrives through AndroidSink::onSeekFlush as V6H1. Motion and motion_ex are
// streamed only while a page asks for them here.
extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSetLiveHistory(
    JNIEnv*, jobject, jint rowMask, jfloat windowSeconds) {
    auto current = session();
    if (!current) return;
    current->liveHistoryMask.store(static_cast<uint32_t>(rowMask) & kHistoryRowMask);
    current->liveHistoryWindow.store(windowSeconds);
    applyLiveRequirements(*current, true);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeLapDelta(
    JNIEnv* env, jobject, jint currentLap, jint comparisonLap, jboolean sectorDelta,
    jint currentDriver, jint comparisonDriver) {
    auto current = session();
    if (!current) return nullptr;
    const std::string data = current->engine->playerLapDeltaJson(
        currentLap, comparisonLap, sectorDelta == JNI_TRUE, currentDriver, comparisonDriver);
    return data.empty() ? nullptr : env->NewStringUTF(data.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeLapData(
    JNIEnv* env, jobject, jint lapNum, jobjectArray channels, jboolean forCharts, jint driver) {
    auto current = session();
    if (!current) return nullptr;
    std::vector<std::string> names;
    if (channels) {
        const jsize count = env->GetArrayLength(channels);
        names.reserve(static_cast<size_t>(count));
        for (jsize index = 0; index < count; ++index) {
            auto* name = static_cast<jstring>(env->GetObjectArrayElement(channels, index));
            names.push_back(utf8(env, name));
            env->DeleteLocalRef(name);
        }
    }
    const std::string data = current->engine->playerPhoneLapDataJson(
        lapNum, names, forCharts == JNI_TRUE, driver);
    return data.empty() ? nullptr : env->NewStringUTF(data.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeDriverLaps(JNIEnv* env, jobject, jint driver) {
    auto current = session();
    if (!current) return nullptr;
    const std::string data = current->engine->playerPhoneDriverLapsJson(driver);
    return data.empty() ? nullptr : env->NewStringUTF(data.c_str());
}

// One car's driver_lap_history row, live or at the playback cursor, for the
// Timing page's laps sheet; null with no engine or no such car.
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeDriverLapHistory(JNIEnv* env, jobject, jint car) {
    auto current = session();
    if (!current) return nullptr;
    const std::string data = current->engine->driverLapHistoryJson(car);
    return data.empty() ? nullptr : env->NewStringUTF(data.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeBrakingZones(
    JNIEnv* env, jobject, jint currentLap, jint comparisonLap,
    jint currentDriver, jint comparisonDriver) {
    auto current = session();
    if (!current) return nullptr;
    const std::string data = current->engine->playerBrakingZonesJson(
        currentLap, comparisonLap, currentDriver, comparisonDriver);
    return data.empty() ? nullptr : env->NewStringUTF(data.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeAnalysisMap(
    JNIEnv* env, jobject, jstring layer, jint currentLap, jint comparisonLap,
    jint currentDriver, jint comparisonDriver, jboolean dark,
    jstring currentColor, jstring comparisonColor) {
    auto current = session();
    if (!current) return nullptr;
    const auto text = [env](jstring value) {
        if (!value) return std::string{};
        const char* chars = env->GetStringUTFChars(value, nullptr);
        std::string out = chars ? chars : "";
        if (chars) env->ReleaseStringUTFChars(value, chars);
        return out;
    };
    const std::string data = current->engine->playerAnalysisMapJson(
        text(layer), currentLap, comparisonLap, currentDriver, comparisonDriver,
        dark == JNI_TRUE, text(currentColor), text(comparisonColor));
    return data.empty() ? nullptr : env->NewStringUTF(data.c_str());
}

namespace {

std::string jsonString(const std::string& value) {
    std::string out = "\"";
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c < 0x20) { char escaped[8]; std::snprintf(escaped, sizeof(escaped), "\\u%04x", c); out += escaped; }
        else out += static_cast<char>(c);
    }
    return out + "\"";
}

} // namespace

// ── The second-file comparison ──────────────────────────────────────────────
// File B plays beside the open recording on one lap-synced timeline
// (tnrp/MergedLapTimeline.h): the engine owns the merged clock and places B's
// stream (tnrp::SecondaryStream) at B's time on every state, as the desktop
// does. Blocking: called off the UI thread. Returns {"timeline","catalog",
// "trackId"} or {"error"}.
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeOpenSecondary(JNIEnv* env, jobject receiver, jstring path) {
    const auto fail = [env](const std::string& message) {
        return env->NewStringUTF(("{\"error\":" + jsonString(message) + "}").c_str());
    };
    auto current = session();
    if (!current || current->listening) return fail("No recording is playing");
    const std::string file = utf8(env, path);
    auto next = std::make_shared<SecondaryFile>(env, receiver);
    tnrp::HeaderRow header;
    std::string catalog;
    tnrp::TimelineFile b;
    std::string error;
    if (!next->stream.open(file, &header, &error))
        return fail(error.empty() ? "Could not open the recording" : error);
    next->stream.readRecording([&](const tnrp::TnrdReader& reader) {
        catalog = tnrp::pairPhoneLapBlocks(reader.lapBlocksMessage());
        b = tnrp::timelineFileOf(reader);
    });
    tnrp::TimelineFile a;
    current->engine->playerReadRecording([&a](const tnrp::TnrdReader& reader) { a = tnrp::timelineFileOf(reader); });
    if (a.laps.empty() || b.laps.empty()) return fail("One of the recordings has no complete laps");
    // Android always draws B behind A on the same charts: A's laps set the pace.
    tnrp::MergedLapTimelineRow timeline = tnrp::buildMergedLapTimeline(a, b, true);
    if (timeline.segments.empty()) return fail("The recordings share no laps");
    std::shared_ptr<SecondaryFile> previous;
    {
        std::lock_guard lock(gMutex);
        if (gSession != current) return fail("The recording was closed");
        previous = std::move(current->secondary);
        current->secondary = next;
    }
    std::weak_ptr<SecondaryFile> weak = next;
    current->engine->setMergedPlayheadCallback([weak](float secondTime) {
        if (auto secondary = weak.lock()) secondary->stream.setTarget(secondTime);
    });
    current->engine->playerSetMergedTimeline(timeline);
    next->stream.configure(true, -1, 0u, 0.0f);
    previous.reset();
    const std::string json = "{\"timeline\":" + tnrp::writeJson(timeline) +
        ",\"catalog\":" + (catalog.empty() ? std::string("null") : catalog) +
        ",\"trackId\":" + std::to_string(header.track_id) +
        ",\"rpmAxisMax\":" + std::to_string(next->stream.rpmAxisMax()) + "}";
    return env->NewStringUTF(json.c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeCloseSecondary(JNIEnv*, jobject) {
    auto current = session();
    if (!current) return;
    std::shared_ptr<SecondaryFile> dropped;
    {
        std::lock_guard lock(gMutex);
        dropped = std::move(current->secondary);
    }
    if (!dropped) return;
    current->engine->setMergedPlayheadCallback({});
    current->engine->playerSetMergedTimeline(std::nullopt);
}

// Whether B streams, the car followed in B (-1: its recorded player), and the
// families B's longer windows need with how far back (seconds, -1 all).
extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeConfigureSecondary(
    JNIEnv*, jobject, jboolean enabled, jint driver, jint longMask, jfloat longSeconds) {
    if (auto secondary = secondaryOf(session()))
        secondary->stream.configure(enabled == JNI_TRUE, driver, static_cast<uint32_t>(longMask), longSeconds);
}

// The row families the open page shows from file B (row type bits), as
// nativeSetRequirements' stream mask for A: B reads and sends only those.
extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSecondaryRowMask(JNIEnv*, jobject, jint rowMask) {
    if (auto secondary = secondaryOf(session())) secondary->stream.setRowMask(static_cast<uint32_t>(rowMask));
}

// The car whose lap-times sheet is open on file B (-1: none); its
// driver_lap_history arrives in B's batches.
extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSecondaryLapHistoryCar(JNIEnv*, jobject, jint car) {
    if (auto secondary = secondaryOf(session())) secondary->stream.setLapHistoryCar(car);
}

// A seek to `mergedTime` on the lap-synced timeline; file A goes wherever it is then.
extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSeekMerged(
    JNIEnv*, jobject, jdouble mergedTime, jlong requestId) {
    if (auto current = session())
        current->engine->playerSeek(0.0f, false, static_cast<uint64_t>(requestId), 0u, 0.0f, mergedTime);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSecondaryLapData(
    JNIEnv* env, jobject, jint lapNum, jobjectArray channels, jboolean forCharts, jint driver) {
    auto secondary = secondaryOf(session());
    if (!secondary) return nullptr;
    std::vector<std::string> names;
    if (channels) {
        const jsize count = env->GetArrayLength(channels);
        for (jsize index = 0; index < count; ++index) {
            auto* name = static_cast<jstring>(env->GetObjectArrayElement(channels, index));
            names.push_back(utf8(env, name));
            env->DeleteLocalRef(name);
        }
    }
    std::string data;
    {
        secondary->stream.readRecording([&](const tnrp::TnrdReader& reader) {
            data = tnrp::phoneLapDataJson(reader, lapNum, names, forCharts == JNI_TRUE, driver);
        });
    }
    return data.empty() ? nullptr : env->NewStringUTF(data.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSecondaryDriverLaps(JNIEnv* env, jobject, jint driver) {
    auto secondary = secondaryOf(session());
    if (!secondary) return nullptr;
    std::string data;
    {
        secondary->stream.readRecording([&](const tnrp::TnrdReader& reader) {
            data = tnrp::phoneDriverLapsJson(reader, driver);
        });
    }
    return data.empty() ? nullptr : env->NewStringUTF(data.c_str());
}

// A lap delta whose laps may come from either file (Analysis with file B).
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeLapDeltaAcross(
    JNIEnv* env, jobject, jint currentLap, jboolean currentB, jint currentDriver,
    jint comparisonLap, jboolean comparisonB, jint comparisonDriver, jboolean sectorDelta) {
    auto current = session();
    if (!current) return nullptr;
    auto secondary = secondaryOf(current);
    const auto progress = [&](int lap, bool fromB, int driver, tnrp::AnalysisLapProgress& out) {
        if (fromB) {
            if (!secondary) return false;
            bool ok = false;
            secondary->stream.readRecording([&](const tnrp::TnrdReader& reader) {
                ok = reader.getAnalysisLapProgress(lap, out, driver);
            });
            return ok;
        }
        bool ok = false;
        current->engine->playerReadRecording([&](const tnrp::TnrdReader& reader) {
            ok = reader.getAnalysisLapProgress(lap, out, driver);
        });
        return ok;
    };
    tnrp::AnalysisLapProgress first;
    tnrp::AnalysisLapProgress second;
    if (!progress(currentLap, currentB == JNI_TRUE, currentDriver, first) ||
        !progress(comparisonLap, comparisonB == JNI_TRUE, comparisonDriver, second)) return nullptr;
    const std::string data = tnrp::phoneLapDeltaJson(first, second, sectorDelta == JNI_TRUE);
    return data.empty() ? nullptr : env->NewStringUTF(data.c_str());
}


// A recording's details for the file list, read from its index without
// loading it: {"protocol","trackName","sessionName","sessionType",
// "startTime" (ms since the epoch),"duration" (s),"drivers"}, or null.
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeSummarize(JNIEnv* env, jclass, jstring path) {
    tnrp::TnrdReader::Summary summary;
    if (!tnrp::TnrdReader::summarize(utf8(env, path), summary)) return nullptr;
    const auto& header = summary.header;
    const std::string json = "{\"protocol\":" + std::to_string(header.protocol) +
        ",\"trackId\":" + std::to_string(header.track_id) +
        ",\"trackName\":" + jsonString(header.track_name) +
        ",\"sessionName\":" + jsonString(header.session_name) +
        ",\"sessionType\":" + std::to_string(header.session_type) +
        ",\"startTime\":" + std::to_string(header.start_time) +
        ",\"duration\":" + std::to_string(summary.durationSeconds) +
        ",\"drivers\":" + std::to_string(summary.drivers) + "}";
    return env->NewStringUTF(json.c_str());
}

// ── Paired desktop channel ───────────────────────────────────────────────
// The handshake and frame encryption are libtnrp's PairCrypto, the same code
// the desktop runs. Kotlin serialises calls per channel.

namespace {

struct PairChannelHandle {
    tnrp::pair::ClientHandshake handshake;
};

PairChannelHandle* channelOf(jlong handle) {
    return reinterpret_cast<PairChannelHandle*>(static_cast<intptr_t>(handle));
}

std::string utf8(JNIEnv* env, jstring value) {
    if (!value) return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    if (!chars) return {};
    std::string out(chars);
    env->ReleaseStringUTFChars(value, chars);
    return out;
}

jstring javaString(JNIEnv* env, const std::string& value) {
    return env->NewStringUTF(value.c_str());
}

jbyteArray javaBytes(JNIEnv* env, const std::vector<uint8_t>& value) {
    jbyteArray out = env->NewByteArray(static_cast<jsize>(value.size()));
    if (out && !value.empty())
        env->SetByteArrayRegion(out, 0, static_cast<jsize>(value.size()),
                                reinterpret_cast<const jbyte*>(value.data()));
    return out;
}

} // namespace

extern "C" JNIEXPORT jlong JNICALL
Java_com_nogoat_tracknrace_PairChannel_nativeNew(JNIEnv*, jobject) {
    return static_cast<jlong>(reinterpret_cast<intptr_t>(new PairChannelHandle()));
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_PairChannel_nativeFree(JNIEnv*, jobject, jlong handle) {
    delete channelOf(handle);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_PairChannel_nativeBegin(
    JNIEnv* env, jobject, jlong handle, jint mode, jstring serverId,
    jstring identityKey, jstring code) {
    auto* channel = channelOf(handle);
    if (!channel) return javaString(env, "Pairing channel is closed");
    const auto chosen = mode == 1 ? tnrp::pair::Mode::Qr
        : mode == 2 ? tnrp::pair::Mode::Code : tnrp::pair::Mode::Resume;
    std::string error;
    if (channel->handshake.begin(chosen, utf8(env, serverId), utf8(env, identityKey),
                                 utf8(env, code), &error)) return nullptr;
    return javaString(env, error.empty() ? "Could not start the connection" : error);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_PairChannel_nativeHello(JNIEnv* env, jobject, jlong handle) {
    auto* channel = channelOf(handle);
    return javaString(env, channel ? channel->handshake.helloJson() : std::string{});
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_PairChannel_nativeAccept(
    JNIEnv* env, jobject, jlong handle, jstring serverHello) {
    auto* channel = channelOf(handle);
    if (!channel) return javaString(env, "invalid_server_hello");
    std::string error;
    if (channel->handshake.accept(utf8(env, serverHello), &error)) return nullptr;
    return javaString(env, error.empty() ? "invalid_server_hello" : error);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_PairChannel_nativeIdentityKey(JNIEnv* env, jobject, jlong handle) {
    auto* channel = channelOf(handle);
    return javaString(env, channel ? channel->handshake.identityKey() : std::string{});
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_PairChannel_nativeServerId(JNIEnv* env, jobject, jlong handle) {
    auto* channel = channelOf(handle);
    return javaString(env, channel ? channel->handshake.serverId() : std::string{});
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_PairChannel_nativeConfirmation(JNIEnv* env, jobject, jlong handle) {
    auto* channel = channelOf(handle);
    return javaString(env, channel ? channel->handshake.confirmation() : std::string{});
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_com_nogoat_tracknrace_PairChannel_nativeSeal(
    JNIEnv* env, jobject, jlong handle, jbyteArray text) {
    auto* channel = channelOf(handle);
    if (!channel || !text || !channel->handshake.sender().ready()) return nullptr;
    const jsize length = env->GetArrayLength(text);
    std::vector<uint8_t> plain(static_cast<size_t>(length));
    if (length > 0)
        env->GetByteArrayRegion(text, 0, length, reinterpret_cast<jbyte*>(plain.data()));
    return javaBytes(env, channel->handshake.sender().seal(
        tnrp::pair::kFrameText, plain.data(), plain.size()));
}

// Returns the payload and writes its kind (1 text, 2 binary) to kindOut[0];
// null when the frame fails authentication.
extern "C" JNIEXPORT jbyteArray JNICALL
Java_com_nogoat_tracknrace_PairChannel_nativeOpen(
    JNIEnv* env, jobject, jlong handle, jbyteArray frame, jintArray kindOut) {
    auto* channel = channelOf(handle);
    if (!channel || !frame) return nullptr;
    const jsize length = env->GetArrayLength(frame);
    std::vector<uint8_t> sealed(static_cast<size_t>(length));
    if (length > 0)
        env->GetByteArrayRegion(frame, 0, length, reinterpret_cast<jbyte*>(sealed.data()));
    uint8_t kind = 0;
    std::vector<uint8_t> plain;
    if (!channel->handshake.receiver().open(sealed.data(), sealed.size(), kind, plain))
        return nullptr;
    const jint kindValue = kind;
    if (kindOut && env->GetArrayLength(kindOut) > 0)
        env->SetIntArrayRegion(kindOut, 0, 1, &kindValue);
    return javaBytes(env, plain);
}

// ── Track maps (tnrp/TrackMaps.h) ────────────────────────────────────────
// The current session's map library, under the same names as the desktop
// addon. Results of changes are {"ok","id","error"} JSON.

// Written with glaze reflection, which MSVC cannot apply to types in an
// anonymous namespace.
struct TrackMapResult {
    bool ok{};
    std::string id;
    std::string error;
};

namespace {

jstring trackMapResult(JNIEnv* env, const TrackMapResult& result) {
    return javaString(env, tnrp::writeJson(result));
}

} // namespace

extern "C" JNIEXPORT jint JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsAddBuiltins(
    JNIEnv* env, jobject, jobjectArray maps) {
    auto current = session();
    if (!current || !maps) return 0;
    jint added = 0;
    const jsize count = env->GetArrayLength(maps);
    for (jsize i = 0; i < count; ++i) {
        auto value = static_cast<jstring>(env->GetObjectArrayElement(maps, i));
        if (current->engine->trackMaps().addBuiltin(utf8(env, value))) ++added;
        env->DeleteLocalRef(value);
    }
    if (added) current->engine->refreshTrackMap();
    return added;
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsSetDirectory(
    JNIEnv* env, jobject, jstring directory) {
    if (auto current = session()) {
        current->engine->trackMaps().setUserDirectory(utf8(env, directory));
        current->engine->refreshTrackMap();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsSetOptions(
    JNIEnv*, jobject, jboolean moddedMaps, jboolean generateMaps) {
    if (auto current = session())
        current->engine->setTrackMapOptions(moddedMaps == JNI_TRUE, generateMaps == JNI_TRUE);
}

// The Analysis map layer colours (tnrp/AnalysisMapPaint.h) as
// {"dark": palette, "light": palette}, for the map legends.
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeAnalysisMapPaletteJson(JNIEnv* env, jclass) {
    return javaString(env, tnrp::analysisMapPaletteJson());
}

// Two files' table rows side by side (tnrp/RowPairing.h). Not called yet:
// Android has no second-file mode.
namespace {
std::vector<double> javaDoubles(JNIEnv* env, jdoubleArray array) {
    std::vector<double> out;
    if (!array) return out;
    out.resize(static_cast<size_t>(env->GetArrayLength(array)));
    if (!out.empty()) env->GetDoubleArrayRegion(array, 0, static_cast<jsize>(out.size()), out.data());
    return out;
}

jintArray javaInts(JNIEnv* env, const std::vector<int32_t>& values) {
    jintArray out = env->NewIntArray(static_cast<jsize>(values.size()));
    if (out && !values.empty())
        env->SetIntArrayRegion(out, 0, static_cast<jsize>(values.size()), reinterpret_cast<const jint*>(values.data()));
    return out;
}
} // namespace

extern "C" JNIEXPORT jintArray JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeNearestRowIndices(
    JNIEnv* env, jclass, jdoubleArray keys, jdoubleArray targets, jdouble lag) {
    const auto k = javaDoubles(env, keys);
    const auto t = javaDoubles(env, targets);
    return javaInts(env, tnrp::nearestRowIndices(k.data(), k.size(), t.data(), t.size(), lag));
}

extern "C" JNIEXPORT jintArray JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeInterleaveRows(
    JNIEnv* env, jclass, jdoubleArray aKeys, jdoubleArray bKeys) {
    const auto a = javaDoubles(env, aKeys);
    const auto b = javaDoubles(env, bKeys);
    return javaInts(env, tnrp::interleaveRows(a.data(), a.size(), b.data(), b.size()));
}

// Self-update (tnrp/Updates.h), used by AppUpdater.kt.
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeUpdateServiceUrl(JNIEnv* env, jclass) {
    return javaString(env, tnrp::updateServiceUrl());
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeUpdateQuietPeriodOver(JNIEnv*, jclass, jlong nowMs, jlong sinceMs) {
    return tnrp::updateQuietPeriodOver(nowMs, sinceMs) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeUpdateCheckPath(
    JNIEnv* env, jclass, jstring product, jstring os, jstring arch, jstring format, jstring currentVersion) {
    return javaString(env, tnrp::updateCheckPath(utf8(env, product), utf8(env, os), utf8(env, arch),
                                                 utf8(env, format), utf8(env, currentVersion)));
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeUpdateInstallPath(
    JNIEnv* env, jclass, jstring product, jstring os, jstring arch, jstring format, jstring currentVersion,
    jstring version) {
    return javaString(env, tnrp::updateInstallPath(utf8(env, product), utf8(env, os), utf8(env, arch),
                                                   utf8(env, format), utf8(env, currentVersion), utf8(env, version)));
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeUpdateEvaluateJson(
    JNIEnv* env, jclass, jstring response, jstring product, jstring os, jstring arch, jstring format,
    jstring currentVersion) {
    return javaString(env, tnrp::evaluateUpdateJson(utf8(env, response), utf8(env, product), utf8(env, os),
                                                    utf8(env, arch), utf8(env, format), utf8(env, currentVersion)));
}

extern "C" JNIEXPORT jint JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeUpdateCompareVersions(JNIEnv* env, jclass, jstring left,
                                                                        jstring right) {
    const auto order = tnrp::compareVersions(utf8(env, left), utf8(env, right));
    return order ? *order : 2;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeRecordingFileLabelsJson(JNIEnv* env, jclass, jstring fileA,
                                                                          jstring fileB) {
    return javaString(env, tnrp::recordingFileLabelsJson(utf8(env, fileA), utf8(env, fileB)));
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeUpdateVerifyFile(JNIEnv* env, jclass, jstring path,
                                                                   jstring sha512, jlong size) {
    return javaString(env, tnrp::verifyUpdateFile(utf8(env, path), utf8(env, sha512),
                                                  static_cast<uint64_t>(size < 0 ? 0 : size)));
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsCatalog(JNIEnv* env, jobject) {
    auto current = session();
    return javaString(env, current ? current->engine->trackMaps().catalogJson() : "{}");
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsGet(JNIEnv* env, jobject, jstring id) {
    auto current = session();
    const std::string json = current ? current->engine->trackMaps().mapJson(utf8(env, id)) : "";
    return json.empty() ? nullptr : javaString(env, json);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsState(JNIEnv* env, jobject) {
    auto current = session();
    const std::string json = current ? current->engine->trackMapStateJson() : "";
    return json.empty() ? nullptr : javaString(env, json);
}

extern "C" JNIEXPORT void JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsPin(
    JNIEnv* env, jobject, jstring trackKey, jstring mapId) {
    if (auto current = session()) {
        current->engine->trackMaps().pin(utf8(env, trackKey), utf8(env, mapId));
        current->engine->refreshTrackMap();
    }
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsRename(
    JNIEnv* env, jobject, jstring id, jstring name) {
    TrackMapResult result{.id = utf8(env, id)};
    if (auto current = session()) {
        result.ok = current->engine->trackMaps().rename(result.id, utf8(env, name), &result.error);
        if (result.ok) current->engine->refreshTrackMap();
    }
    return trackMapResult(env, result);
}

// editJson: tnrp::TrackMapEdit fields. A built-in map's edit returns a new ID.
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsEdit(
    JNIEnv* env, jobject, jstring id, jstring editJson) {
    TrackMapResult result;
    tnrp::TrackMapEdit edit;
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(edit, utf8(env, editJson))) {
        result.error = "Invalid map details";
        return trackMapResult(env, result);
    }
    if (auto current = session()) {
        result.id = current->engine->trackMaps().edit(utf8(env, id), edit, &result.error);
        result.ok = !result.id.empty();
        if (result.ok) current->engine->refreshTrackMap();
    }
    return trackMapResult(env, result);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsDelete(JNIEnv* env, jobject, jstring id) {
    TrackMapResult result{.id = utf8(env, id)};
    if (auto current = session()) {
        result.ok = current->engine->trackMaps().remove(result.id, &result.error);
        if (result.ok) current->engine->refreshTrackMap();
    }
    return trackMapResult(env, result);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsImport(JNIEnv* env, jobject, jstring path) {
    TrackMapResult result;
    if (auto current = session()) {
        result.id = current->engine->trackMaps().importFile(utf8(env, path), &result.error);
        result.ok = !result.id.empty();
        if (result.ok) current->engine->refreshTrackMap();
    }
    return trackMapResult(env, result);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsExport(
    JNIEnv* env, jobject, jstring id, jstring path) {
    TrackMapResult result{.id = utf8(env, id)};
    if (auto current = session())
        result.ok = current->engine->trackMaps().exportFile(result.id, utf8(env, path), &result.error);
    return trackMapResult(env, result);
}

// Blocks while it reads the recording; call it off the main thread.
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsGenerate(JNIEnv* env, jobject, jstring path) {
    TrackMapResult result;
    if (auto current = session()) {
        result.id = current->engine->generateTrackMap(utf8(env, path), &result.error);
        result.ok = !result.id.empty();
    }
    return trackMapResult(env, result);
}

// Blocks while it samples the recording; call it off the main thread.
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeTrackMapsResolveRecording(
    JNIEnv* env, jobject, jstring path) {
    auto current = session();
    const std::string json = current ? current->engine->resolveTrackMapForRecording(utf8(env, path)) : "";
    return json.empty() ? nullptr : javaString(env, json);
}

// Exports the recording at `path` as Parquet tables into a new
// "<recording>_parquet" folder inside `destDir` (tnrp/ParquetExport.h).
// Blocking: call it off the main thread. Returns {"ok":true,"folder":...} or
// {"ok":false,"error":...}.
extern "C" JNIEXPORT jstring JNICALL
Java_com_nogoat_tracknrace_NativeTelemetry_nativeExportParquet(
    JNIEnv* env, jclass, jstring path, jstring destDir) {
    std::string folder;
    std::string error;
    const bool ok = tnrp::exportTnrdFileToParquet(utf8(env, path), utf8(env, destDir), &folder, &error);
    const std::string json = ok ? "{\"ok\":true,\"folder\":" + jsonString(folder) + "}"
                                : "{\"ok\":false,\"error\":" + jsonString(error) + "}";
    return javaString(env, json);
}
