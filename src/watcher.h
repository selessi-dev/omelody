#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVector>

#include "models.h"

class LibraryWatcher : public QObject {
    Q_OBJECT

public:
    explicit LibraryWatcher(QObject *parent = nullptr);

    void setSources(const QVector<LibrarySource> &sources);
    bool hasPendingChanges() const { return !m_pending.isEmpty() || m_debounce.isActive(); }

signals:
    void sourceChanged(qint64 sourceId);
    void pendingChanged();

private:
    void onDirectoryChanged(const QString &path);
    void flushPending();
    void scheduleAsyncWalk(const QStringList &roots);

    QFileSystemWatcher m_watcher;
    QHash<qint64, QString> m_sources;
    QSet<qint64> m_pending;
    QTimer m_debounce;
    quint64 m_generation = 0;
};
