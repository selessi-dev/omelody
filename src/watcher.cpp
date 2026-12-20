#include "watcher.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrent>

LibraryWatcher::LibraryWatcher(QObject *parent) : QObject(parent) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(900);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &LibraryWatcher::onDirectoryChanged);
    connect(&m_debounce, &QTimer::timeout, this, &LibraryWatcher::flushPending);
}

void LibraryWatcher::setSources(const QVector<LibrarySource> &sources) {
    QHash<qint64, QString> nextSources;
    for (const LibrarySource &source : sources) {
        if (QFileInfo(source.path).isDir())
            nextSources.insert(source.id, source.path);
    }

    // Fast path: if the configured source roots have not changed, keep existing watches intact.
    if (nextSources == m_sources)
        return;

    const QStringList currentDirs = m_watcher.directories();
    if (!currentDirs.isEmpty())
        m_watcher.removePaths(currentDirs);
    m_sources = std::move(nextSources);
    m_pending.clear();
    m_debounce.stop();
    emit pendingChanged();

    const QStringList roots = m_sources.values();
    if (!roots.isEmpty())
        scheduleAsyncWalk(roots);
}

void LibraryWatcher::scheduleAsyncWalk(const QStringList &roots) {
    const quint64 gen = ++m_generation;
    auto *watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcher<QStringList>::finished, this, [this, watcher, gen] {
        const QStringList dirs = watcher->result();
        watcher->deleteLater();
        if (gen != m_generation || dirs.isEmpty())
            return;
        m_watcher.addPaths(dirs);
    });

    watcher->setFuture(QtConcurrent::run([roots]() {
        QStringList dirs;
        for (const QString &rootPath : roots) {
            dirs << rootPath;
            QDirIterator it(rootPath, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable,
                            QDirIterator::Subdirectories);
            int limit = 2000;
            while (it.hasNext() && limit-- > 0)
                dirs << it.next();
        }
        return dirs;
    }));
}

void LibraryWatcher::onDirectoryChanged(const QString &path) {
    for (auto it = m_sources.constBegin(); it != m_sources.constEnd(); ++it) {
        if (path == it.value() || path.startsWith(it.value() + QLatin1Char('/'))
            || it.value().startsWith(path + QLatin1Char('/'))) {
            m_pending.insert(it.key());
        }
    }
    // Re-add any newly created subdirectories under watched roots.
    if (QFileInfo(path).isDir()) {
        QDir dir(path);
        for (const QFileInfo &sub : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable))
            m_watcher.addPath(sub.absoluteFilePath());
    }
    if (!m_pending.isEmpty()) {
        m_debounce.start();
        emit pendingChanged();
    }
}

void LibraryWatcher::flushPending() {
    const QSet<qint64> changed = std::move(m_pending);
    m_pending.clear();
    emit pendingChanged();
    for (qint64 sourceId : changed)
        emit sourceChanged(sourceId);
}
