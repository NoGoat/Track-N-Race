#include "SecondaryPlayback.h"

#include "EngineSink.h"
#include "SessionModel.h"

#include <QMetaObject>
#include <QCoreApplication>
#include <QPointer>

#include <tnrp/BinaryRows.h>
#include <tnrp/TnrdReader.h>

#include <glaze/glaze.hpp>

#include <cmath>
#include <limits>

namespace {
float number(double value) {
    return std::isfinite(value) ? static_cast<float>(value) : std::numeric_limits<float>::quiet_NaN();
}
} // namespace

SecondaryPlayback::SecondaryPlayback(QObject* parent)
    : QObject(parent), stream_(std::make_shared<tnrp::SecondaryStream>()) {
    loader_.setMaxThreadCount(1);
    model_ = new SessionModel(this);
    // B's chart choices follow A's and are never saved over A's settings.
    model_->setPersistent(false);
    model_->setPlaybackMode(true);
    QPointer<SecondaryPlayback> self(this);
    stream_->setBatchCallback([self](std::unique_ptr<tnrp::SecondaryStreamBatch> batch) {
        // On the stream's thread: hand the batch to the GUI thread.
        auto* raw = batch.release();
        QMetaObject::invokeMethod(qApp, [self, raw] {
            std::unique_ptr<tnrp::SecondaryStreamBatch> owned(raw);
            if (self) self->deliver(std::move(owned));
        }, Qt::QueuedConnection);
    });
}

SecondaryPlayback::~SecondaryPlayback() {
    stream_->setBatchCallback({});
    loader_.waitForDone();
}

void SecondaryPlayback::open(const QString& path, const tnrp::PlaybackLapBlocksRow& catalog) {
    close();
    open_ = true;
    ++generation_;
    lapRanges_.clear();
    for (const tnrp::LapBlockMeta& block : catalog.blocks)
        lapRanges_.push_back({block.lapNum, block.startSessionTime, block.endSessionTime});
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

void SecondaryPlayback::reset() {
    merger_.clear();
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
}

void SecondaryPlayback::deliver(std::unique_ptr<tnrp::SecondaryStreamBatch> batch) {
    if (!open_ || !batch) return;
    time_ = batch->time;
    lapNum_ = batch->lapNum;
    if (batch->flush) {
        // The flush is the seek flush's format: decode it as file A's. The
        // lap's history replaces B's timeline; the longer families' (V6
        // column blocks from longFrom, disjoint from the lap's) merge into it.
        auto install = [this, &batch](std::vector<uint8_t>&& bytes, std::string&& json,
                                      float from, bool authoritative) {
            auto flush = std::make_shared<EngineSeekFlush>();
            auto store = std::make_shared<std::vector<uint8_t>>(std::move(bytes));
            flush->binaryEnd = store->size();
            flush->binaryStore = std::move(store);
            flush->coldJson = std::move(json);
            flush->currentLapStart = batch->lapStart;
            flush->lapNum = batch->lapNum;
            flush->rowTypeMask = tnrp::SecondaryStream::kHistoryMask;
            flush->historyStart = from;
            flush->authoritativeSeek = authoritative;
            if (auto decoded = TnrdPlayer::decodeHistory(flush, lapRanges_)) {
                model_->installPlaybackHistory(std::move(decoded->data), std::move(decoded->progress),
                                               std::move(decoded->lapDetails), authoritative, false,
                                               decoded->rowTypeMask, decoded->historyStart, decoded->lapNum);
            }
        };
        const bool columns = !batch->history.empty() || !batch->longHistory.empty();
        install(columns ? std::move(batch->history) : std::move(batch->historyBinary),
                std::move(batch->historyJson), batch->lapStart, true);
        if (columns && !batch->longHistory.empty())
            install(std::move(batch->longHistory), {}, batch->longFrom, false);
        merger_.clear();
    }
    model_->beginIngestBatch();
    if (!batch->binary.empty()) {
        tnrp::bin::decodeBatch(batch->binary.data(), batch->binary.size(), [this](auto&& decoded) {
            const tnrp::AnyRow row(std::move(decoded));
            apply(row);
            ingest(row);
        });
    }
    const std::string& json = batch->json;
    size_t offset = 0;
    while (offset < json.size()) {
        size_t end = json.find('\n', offset);
        if (end == std::string::npos) end = json.size();
        if (end > offset) {
            const QByteArray line(json.data() + offset, static_cast<qsizetype>(end - offset));
            if (line.contains("\"type\":\"lap_trends\"")) {
                tnrp::LapTrendsRow trends;
                if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(
                        trends, std::string_view(line.constData(), size_t(line.size())))) {
                    lapHistory_ = std::move(trends.history);
                    lapMeasures_ = std::move(trends.measures);
                }
            } else if (auto decoded = merger_.decode(line)) {
                apply(decoded->row);
                ingest(decoded->row);
            }
        }
        offset = end + 1;
    }
    model_->endIngestBatch();
    emit updated();
}

void SecondaryPlayback::apply(const tnrp::AnyRow& row) {
    if (const auto* r = std::get_if<TelemetryRow>(&row)) telemetry_ = *r;
    else if (const auto* r = std::get_if<StatusRow>(&row)) status_ = *r;
    else if (const auto* r = std::get_if<DamageRow>(&row)) damage_ = *r;
    else if (const auto* r = std::get_if<LapRow>(&row)) lap_ = *r;
    else if (const auto* r = std::get_if<MotionRow>(&row)) motion_ = *r;
    else if (const auto* r = std::get_if<TimingRow>(&row)) timing_ = *r;
    else if (const auto* r = std::get_if<AllStatusRow>(&row)) allStatus_ = *r;
    else if (const auto* r = std::get_if<PositionsRow>(&row)) positions_ = *r;
    else if (const auto* r = std::get_if<tnrp::SessionRow>(&row)) {
        session_ = *r;
        sessionType_ = r->session_type;
    } else if (const auto* r = std::get_if<tnrp::ParticipantsRow>(&row)) participants_ = *r;
    else if (const auto* r = std::get_if<tnrp::TyreSetsRow>(&row)) tyreSets_ = *r;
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
