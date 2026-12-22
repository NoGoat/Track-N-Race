#include "SecondaryPlayback.h"

#include "EngineSink.h"
#include "SessionModel.h"

#include <QMetaObject>
#include <QCoreApplication>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QTimer>

#include <tnrp/BinaryRows.h>
#include <tnrp/TnrdReader.h>

#include <glaze/glaze.hpp>

#include <atomic>
#include <cmath>
#include <limits>
#include <mutex>

namespace {
float number(double value) {
    return std::isfinite(value) ? static_cast<float>(value) : std::numeric_limits<float>::quiet_NaN();
}
// A field a V6 patch didn't carry (as after a seek) is a gap, not INT_MIN.
float number(int value) {
    return value == kPlaybackMissingInt ? std::numeric_limits<float>::quiet_NaN() : static_cast<float>(value);
}
} // namespace

// What the stream's thread reads while it decodes: B's lap boundaries, and
// the newest flush it has started, which makes every earlier batch stale.
struct SecondaryPlayback::DecodeContext {
    std::mutex mutex;
    QVector<PlaybackLapRange> lapRanges;
    std::atomic<uint64_t> flushSeq{0};
};

// A batch as the GUI thread takes it: a flush's history already decoded, as
// file A's is on TnrdPlayer's worker, and its JSON rows split.
struct SecondaryPlayback::Delivery {
    std::unique_ptr<tnrp::SecondaryStreamBatch> batch;
    uint64_t flushSeq = 0;
    std::shared_ptr<PlaybackHistoryBatch> history;
    std::shared_ptr<PlaybackHistoryBatch> longHistory;
    QList<QByteArray> lines;
};

SecondaryPlayback::SecondaryPlayback(QObject* parent)
    : QObject(parent), decode_(std::make_shared<DecodeContext>()),
      stream_(std::make_shared<tnrp::SecondaryStream>()) {
    loader_.setMaxThreadCount(1);
    model_ = new SessionModel(this);
    // B's chart choices follow A's and are never saved over A's settings.
    model_->setPersistent(false);
    model_->setPlaybackMode(true);
    QPointer<SecondaryPlayback> self(this);
    stream_->setBatchCallback([self, context = decode_](std::unique_ptr<tnrp::SecondaryStreamBatch> batch) {
        // On the stream's thread: decode here, so the stream reads no further
        // while it does (seeks made meanwhile become one flush to the newest),
        // then hand the batch to the GUI thread.
        auto* raw = decode(std::move(batch), *context).release();
        QMetaObject::invokeMethod(qApp, [self, raw] {
            std::unique_ptr<Delivery> owned(raw);
            if (self) self->deliver(std::move(owned));
        }, Qt::QueuedConnection);
    });
}

std::unique_ptr<SecondaryPlayback::Delivery>
SecondaryPlayback::decode(std::unique_ptr<tnrp::SecondaryStreamBatch> batch, DecodeContext& context) {
    auto delivery = std::make_unique<Delivery>();
    tnrp::SecondaryStreamBatch& b = *batch;
    if (b.flush) {
        delivery->flushSeq = context.flushSeq.fetch_add(1, std::memory_order_acq_rel) + 1;
        QVector<PlaybackLapRange> lapRanges;
        {
            std::lock_guard lock(context.mutex);
            lapRanges = context.lapRanges;
        }
        // The flush is the seek flush's format: decode it as file A's. The
        // lap's history replaces B's timeline; the longer families' (V6
        // column blocks from longFrom, disjoint from the lap's) merge into it.
        auto decodeFlush = [&](std::vector<uint8_t>&& bytes, std::string&& json, float from, bool authoritative) {
            auto flush = std::make_shared<EngineSeekFlush>();
            auto store = std::make_shared<std::vector<uint8_t>>(std::move(bytes));
            flush->binaryEnd = store->size();
            flush->binaryStore = std::move(store);
            flush->coldJson = std::move(json);
            flush->currentLapStart = b.lapStart;
            flush->lapNum = b.lapNum;
            flush->rowTypeMask = tnrp::SecondaryStream::kHistoryMask;
            flush->historyStart = from;
            flush->authoritativeSeek = authoritative;
            return TnrdPlayer::decodeHistory(flush, lapRanges);
        };
        const bool columns = !b.history.empty() || !b.longHistory.empty();
        delivery->history = decodeFlush(columns ? std::move(b.history) : std::move(b.historyBinary),
                                        std::move(b.historyJson), b.lapStart, true);
        if (columns && !b.longHistory.empty())
            delivery->longHistory = decodeFlush(std::move(b.longHistory), {}, b.longFrom, false);
    } else {
        delivery->flushSeq = context.flushSeq.load(std::memory_order_acquire);
    }
    const std::string& json = b.json;
    size_t offset = 0;
    while (offset < json.size()) {
        size_t end = json.find('\n', offset);
        if (end == std::string::npos) end = json.size();
        if (end > offset)
            delivery->lines.push_back(QByteArray(json.data() + offset, static_cast<qsizetype>(end - offset)));
        offset = end + 1;
    }
    b.json.clear();
    delivery->batch = std::move(batch);
    return delivery;
}

SecondaryPlayback::~SecondaryPlayback() {
    stream_->setBatchCallback({});
    loader_.waitForDone();
}

void SecondaryPlayback::open(const QString& path, const tnrp::PlaybackLapBlocksRow& catalog) {
    close();
    open_ = true;
    ++generation_;
    {
        std::lock_guard lock(decode_->mutex);
        decode_->lapRanges.clear();
        for (const tnrp::LapBlockMeta& block : catalog.blocks)
            decode_->lapRanges.push_back({block.lapNum, block.startSessionTime, block.endSessionTime});
    }
    model_->clear();
    model_->setPlaybackMode(true);
    model_->setPlaybackCatalog(catalog);
    // clear() forgets the families the charts asked for; without them every row is dropped.
    model_->retainPlaybackHistoryMask(historyMask_);
    // B's file loads on its own thread; the stream starts once a page asks for it.
    loader_.start([stream = stream_, file = path.toStdString()] { stream->open(file); });
}

void SecondaryPlayback::close() {
    const bool wasOpen = open_;
    open_ = false;
    ++generation_;
    stream_->configure(false, -1, 0, 0.0f);
    stream_->setTarget(NAN);
    loader_.start([stream = stream_] { stream->close(); });
    reset();
    model_->clear();
    if (wasOpen) emit closed();
}

void SecondaryPlayback::setEnabled(bool enabled, int driver) {
    enabled_ = enabled;
    driver_ = driver;
    if (!open_) return;
    stream_->configure(enabled_, driver_, historyMask_, historySeconds_);
}

void SecondaryPlayback::setHistory(uint32_t rowTypeMask, float seconds) {
    // Lap progress rides with any history, as PlaybackController adds it to
    // file A's: lap-distance charts place every sample by it.
    if (rowTypeMask) rowTypeMask |= 1u << 4;
    rowTypeMask &= tnrp::SecondaryStream::kHistoryMask;
    if (rowTypeMask == historyMask_ && seconds == historySeconds_) return;
    historyMask_ = rowTypeMask;
    historySeconds_ = seconds;
    model_->retainPlaybackHistoryMask(historyMask_);
    if (open_) stream_->configure(enabled_, driver_, historyMask_, historySeconds_);
}

void SecondaryPlayback::setRowMask(uint32_t rowTypeMask) {
    if (rowTypeMask == rowMask_) return;
    rowMask_ = rowTypeMask;
    stream_->setRowMask(rowMask_);
}

void SecondaryPlayback::reset() {
    records_.clear();
    time_ = 0.0f;
    lapNum_ = 0;
    telemetry_.reset();
    status_.reset();
    damage_.reset();
    lap_.reset();
    motion_.reset();
    timing_.reset();
    allStatus_.reset();
    positions_.reset();
    session_.reset();
    participants_.reset();
    tyreSets_.reset();
    lapHistory_.reset();
    lapMeasures_.reset();
    changed_ = kAllChanged;
}

void SecondaryPlayback::deliver(std::unique_ptr<Delivery> delivery) {
    if (!open_ || !delivery || !delivery->batch) return;
    // A newer flush is on its way: this batch is from where B was before it.
    if (delivery->flushSeq != decode_->flushSeq.load(std::memory_order_acquire)) return;
    const tnrp::SecondaryStreamBatch& batch = *delivery->batch;
    time_ = batch.time;
    lapNum_ = batch.lapNum;
    if (batch.flush) {
        for (auto* decoded : {&delivery->history, &delivery->longHistory}) {
            if (!*decoded) continue;
            PlaybackHistoryBatch& h = **decoded;
            model_->installPlaybackHistory(std::move(h.data), std::move(h.progress), std::move(h.lapDetails),
                                           h.authoritativeSeek, false, h.rowTypeMask, h.historyStart, h.lapNum);
        }
        records_.clear();
        changed_ = kAllChanged;
    }
    model_->beginIngestBatch();
    bool timingChanged = false;
    bool allStatusChanged = false;
    bool positionsChanged = false;
    tnrp::bin::forEachRecord(batch.binary.data(), batch.binary.size(), [&](const tnrp::bin::Record& record) {
        auto row = records_.apply(record);
        timingChanged |= record.rowType == 7;
        allStatusChanged |= record.rowType == 9;
        positionsChanged |= record.rowType == 13;
        if (!row) return;
        ingest(*row);
        apply(std::move(*row));
    });
    records_.endBatch();
    if (timingChanged) apply(tnrp::AnyRow(records_.timing()));
    if (allStatusChanged) apply(tnrp::AnyRow(records_.allStatus()));
    if (positionsChanged) apply(tnrp::AnyRow(records_.positions()));
    for (const QByteArray& line : delivery->lines) {
        if (line.contains("\"type\":\"lap_trends\"")) {
            tnrp::LapTrendsRow trends;
            if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(
                    trends, std::string_view(line.constData(), size_t(line.size())))) {
                lapHistory_ = std::move(trends.history);
                lapMeasures_ = std::move(trends.measures);
                changed_ |= kLapTrendsChanged;
            }
        } else if (auto row = tnrp::parseRow(std::string_view(line.constData(), size_t(line.size())))) {
            ingest(*row);
            apply(std::move(*row));
        }
    }
    model_->endIngestBatch();
    // The pages take B's rows once for every batch already waiting, as
    // Electron's store publishes once a frame.
    if (updatePending_) return;
    updatePending_ = true;
    QTimer::singleShot(0, this, [this] {
        updatePending_ = false;
        if (open_) emit updated();
    });
}

void SecondaryPlayback::apply(tnrp::AnyRow&& row) {
    constexpr auto bit = [](int type) { return 1u << type; };
    if (auto* r = std::get_if<TelemetryRow>(&row)) { telemetry_ = std::move(*r); changed_ |= bit(1); }
    else if (auto* r = std::get_if<StatusRow>(&row)) { status_ = std::move(*r); changed_ |= bit(2); }
    else if (auto* r = std::get_if<DamageRow>(&row)) { damage_ = std::move(*r); changed_ |= bit(3); }
    else if (auto* r = std::get_if<LapRow>(&row)) { lap_ = std::move(*r); changed_ |= bit(4); }
    else if (auto* r = std::get_if<MotionRow>(&row)) { motion_ = std::move(*r); changed_ |= bit(11); }
    else if (auto* r = std::get_if<TimingRow>(&row)) { timing_ = std::move(*r); changed_ |= bit(7); }
    else if (auto* r = std::get_if<AllStatusRow>(&row)) { allStatus_ = std::move(*r); changed_ |= bit(9); }
    else if (auto* r = std::get_if<PositionsRow>(&row)) { positions_ = std::move(*r); changed_ |= bit(13); }
    else if (auto* r = std::get_if<tnrp::SessionRow>(&row)) {
        sessionType_ = r->session_type;
        session_ = std::move(*r);
        changed_ |= bit(5);
    } else if (auto* r = std::get_if<tnrp::ParticipantsRow>(&row)) { participants_ = std::move(*r); changed_ |= bit(8); }
    else if (auto* r = std::get_if<tnrp::TyreSetsRow>(&row)) { tyreSets_ = std::move(*r); changed_ |= bit(10); }
}

// The followed car's rows into B's model, as MainWindow::ingestForModel does A's.
void SecondaryPlayback::ingest(const tnrp::AnyRow& row) {
    if (const auto* t = std::get_if<TelemetryRow>(&row)) {
        model_->onTelemetry(t->session_time, number(t->speed_kph), number(t->rpm), number(t->gear),
                            t->throttle, t->brake, static_cast<float>(t->steering));
        const DamageRow* d = damage_ ? &*damage_ : nullptr;
        const float nan = std::numeric_limits<float>::quiet_NaN();
        model_->onTyre(t->session_time,
                       number(t->tyre_temp_surface_fl), number(t->tyre_temp_surface_fr),
                       number(t->tyre_temp_surface_rl), number(t->tyre_temp_surface_rr),
                       number(t->tyre_temp_inner_fl), number(t->tyre_temp_inner_fr),
                       number(t->tyre_temp_inner_rl), number(t->tyre_temp_inner_rr),
                       number(t->brake_temp_fl), number(t->brake_temp_fr),
                       number(t->brake_temp_rl), number(t->brake_temp_rr),
                       d ? float(d->tyre_wear_fl) : nan, d ? float(d->tyre_wear_fr) : nan,
                       d ? float(d->tyre_wear_rl) : nan, d ? float(d->tyre_wear_rr) : nan);
    } else if (const auto* s = std::get_if<StatusRow>(&row)) {
        model_->onStatus(s->session_time, float(s->ers_pct), float(s->fuel_kg),
                         float(s->engine_power_ice_kw), float(s->engine_power_mguk_kw),
                         number(s->ers_harvested_mguk_j), number(s->ers_harvested_mguh_j),
                         s->tyre_compound, s->visual_compound, s->tyre_age_laps,
                         number(s->ers_deployed_j));
    } else if (const auto* d = std::get_if<DamageRow>(&row)) {
        model_->onDamage(d->session_time, float(d->tyre_wear_fl), float(d->tyre_wear_fr),
                         float(d->tyre_wear_rl), float(d->tyre_wear_rr));
    } else if (const auto* l = std::get_if<LapRow>(&row)) {
        model_->onLap(l->lap_num, l->current_lap_ms, l->last_lap_ms, l->lap_invalid, l->driver_status,
                      sessionType_ >= 1 && sessionType_ <= 14, l->session_time,
                      float(l->lap_distance_m), l->sector, l->pit_status);
    } else if (const auto* m = std::get_if<MotionRow>(&row)) {
        model_->onMotion(m->session_time, float(m->g_lat), float(m->g_long));
    } else if (const auto* me = std::get_if<MotionExRow>(&row)) {
        model_->onMotionEx(me->session_time, float(me->front_aero_height_mm), float(me->rear_aero_height_mm));
    }
}
