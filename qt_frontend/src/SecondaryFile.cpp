#include "SecondaryFile.h"

#include "RpmAxis.h"

#include <QFileInfo>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QWidget>

namespace {
constexpr int kRecentLimit = 8;
const char* kRecentKey = "files/recent";

QSettings appSettings() { return QSettings(QStringLiteral("TrackNRace"), QStringLiteral("NativeRecorder")); }
} // namespace

SecondaryFile::SecondaryFile(QWidget* dialogParent)
    : QObject(dialogParent), dialogParent_(dialogParent) {
    reader_ = new AnalysisFileReader(this);
    connect(reader_, &AnalysisFileReader::catalogLoaded, this, &SecondaryFile::onCatalog);
    connect(reader_, &AnalysisFileReader::loadFailed, this, [this](const QString& reason) {
        loading_ = false;
        const bool wasOpen = catalog_ != nullptr;
        catalog_.reset();
        tnr::setSecondaryRpmAxisMax(0);
        reader_->close();
        emit stateChanged();
        if (wasOpen) emit closed();
        QMessageBox::warning(dialogParent_, QStringLiteral("Load Failed"),
                             QStringLiteral("Could not open the second recording.\n\n") +
                                 (reason.isEmpty() ? QStringLiteral("The file could not be read.") : reason));
    });
}

void SecondaryFile::setPrimary(int trackId, const QString& trackName) {
    primaryTrackId_ = trackId;
    primaryTrackName_ = trackName;
}

void SecondaryFile::open(const QString& path) {
    const QFileInfo info(path);
    if (path.isEmpty() || !info.isFile()) return;
    loading_ = true;
    emit stateChanged();
    reader_->load(info.absoluteFilePath());
}

void SecondaryFile::onCatalog(const std::shared_ptr<AnalysisFileCatalog>& catalog) {
    loading_ = false;
    if (primaryTrackId_ >= 0 && catalog->trackId >= 0 && catalog->trackId != primaryTrackId_) {
        emit stateChanged();   // the read is done; the question is the user's
        QMessageBox warning(QMessageBox::Warning, QStringLiteral("Different Circuit"),
                            QStringLiteral("The second recording was made on a different circuit."),
                            QMessageBox::NoButton, dialogParent_);
        const QString loaded = primaryTrackName_.isEmpty()
            ? QStringLiteral("Circuit %1").arg(primaryTrackId_) : primaryTrackName_;
        const QString selected = catalog->trackName.isEmpty()
            ? QStringLiteral("Circuit %1").arg(catalog->trackId) : catalog->trackName;
        warning.setInformativeText(
            QStringLiteral("Laps will not line up, so only Graphs are available and sector "
                           "figures are hidden.\n\nThis recording: %1\nSecond recording: %2")
                .arg(loaded, selected));
        QPushButton* loadAnyway = warning.addButton(QStringLiteral("Load Anyway"), QMessageBox::AcceptRole);
        warning.addButton(QMessageBox::Cancel);
        warning.setDefaultButton(QMessageBox::Cancel);
        warning.exec();
        if (warning.clickedButton() != loadAnyway) {
            // The reader keeps the previous file when one was open.
            reader_->rejectLoaded(catalog->generation);
            emit stateChanged();
            return;
        }
    }
    reader_->acceptLoaded(catalog->generation);
    catalog_ = catalog;
    tnr::setSecondaryRpmAxisMax(catalog->rpmAxisMax);   // charts pick it up on their next refresh
    rememberRecent(catalog->path);
    emit stateChanged();
    emit opened(catalog_);
}

void SecondaryFile::close() {
    const bool wasOpen = catalog_ != nullptr || loading_;
    catalog_.reset();
    tnr::setSecondaryRpmAxisMax(0);
    loading_ = false;
    reader_->close();
    if (!wasOpen) return;
    emit stateChanged();
    emit closed();
}

QStringList SecondaryFile::recentFiles() const {
    QStringList files;
    for (const QString& path : appSettings().value(kRecentKey).toStringList())
        if (QFileInfo::exists(path)) files << path;
    return files;
}

void SecondaryFile::rememberRecent(const QString& path) {
    if (path.isEmpty()) return;
    const QString absolute = QFileInfo(path).absoluteFilePath();
    QSettings settings = appSettings();
    QStringList files = settings.value(kRecentKey).toStringList();
    files.removeAll(absolute);
    files.prepend(absolute);
    while (files.size() > kRecentLimit) files.removeLast();
    settings.setValue(kRecentKey, files);
}
