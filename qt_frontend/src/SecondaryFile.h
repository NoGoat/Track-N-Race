#pragma once

#include "AnalysisFileReader.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <memory>

class QWidget;

// The second recording ("file B") that every page compares against. It is
// opened from the tool bar's Open File menu or by dropping a recording on the
// window, and closed when file A closes. Analysis reads its laps and map data
// through reader(); the other pages read the same catalog.
class SecondaryFile : public QObject {
    Q_OBJECT
public:
    explicit SecondaryFile(QWidget* dialogParent);

    AnalysisFileReader* reader() const { return reader_; }
    // The accepted file's catalog, or null while none is open.
    std::shared_ptr<const AnalysisFileCatalog> catalog() const { return catalog_; }
    bool isOpen() const { return catalog_ != nullptr; }
    bool isLoading() const { return loading_; }
    QString path() const { return catalog_ ? catalog_->path : QString(); }
    QString filename() const { return catalog_ ? catalog_->filename : QString(); }

    // File A, for the circuit check. Cleared (-1) when no recording is open.
    void setPrimary(int trackId, const QString& trackName);

    // Opens `path` as file B, replacing any open one. A file from another
    // circuit than file A asks first (Load Anyway / Cancel).
    void open(const QString& path);
    void close();

    // Recordings opened lately, as file A or B, newest first.
    QStringList recentFiles() const;
    void rememberRecent(const QString& path);

signals:
    // Loading started or ended, or the file opened or closed.
    void stateChanged();
    void opened(const std::shared_ptr<const AnalysisFileCatalog>& catalog);
    void closed();

private:
    QPointer<QWidget> dialogParent_;
    AnalysisFileReader* reader_ = nullptr;
    std::shared_ptr<const AnalysisFileCatalog> catalog_;
    bool loading_ = false;
    int primaryTrackId_ = -1;
    QString primaryTrackName_;

    void onCatalog(const std::shared_ptr<AnalysisFileCatalog>& catalog);
};
