#include <QAccessible>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QJSValue>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QWheelEvent>
#include <QtTest>

#include <cmath>
#include <cstring>
#include <ctime>
#include <functional>
#include <limits>
#include <sqlite3.h>

#include "artworkfetcher.h"
#include "audioengine.h"
#include "backend.h"
#include "cli.h"
#include "database.h"
#include "filepicker.h"
#include "lyrics.h"
#include "lyricsfetcher.h"
#include "metadatamatcher.h"
#include "netguard.h"
#include "playlistio.h"
#include "playbackoutcome.h"
#include "scanner.h"
#include "theme.h"
#include "translator.h"
#include "visualizeritem.h"
#include "visualizeritem.h"

namespace {

class FakeFilePicker : public FilePicker {
public:
    explicit FakeFilePicker(QString pathToReturn, QObject *parent = nullptr)
        : FilePicker(parent), m_path(std::move(pathToReturn)) {}

    void chooseDirectory(const QString &) override {
        if (!m_path.isEmpty())
            emit directoryChosen(m_path);
        else
            emit canceled();
    }

    void chooseOpenFile(const QString &purpose, const QString &) override {
        if (!m_path.isEmpty())
            emit fileChosen(purpose, m_path);
        else
            emit canceled();
    }

    void chooseSaveFile(const QString &purpose, const QString &, const QString &) override {
        if (!m_path.isEmpty())
            emit fileChosen(purpose, m_path);
        else
            emit canceled();
    }

private:
    QString m_path;
};

class PendingFilePicker : public FilePicker {
public:
    void chooseDirectory(const QString &) override {}
    void chooseOpenFile(const QString &, const QString &) override {}
    void chooseSaveFile(const QString &, const QString &, const QString &) override {}
};

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

// Writes a valid 16-bit mono 44.1 kHz PCM WAV file with a sine tone.
bool writeSineWav(const QString &path, double freqHz = 440.0, double durationSec = 0.6) {
    const int sampleRate = 44100;
    const int numSamples = static_cast<int>(sampleRate * durationSec);
    const quint32 dataBytes = static_cast<quint32>(numSamples * 2);
    const quint32 riffSize = 36 + dataBytes;

    QByteArray out;
    out.reserve(static_cast<int>(44 + dataBytes));
    auto appendU16 = [&](quint16 v) { out.append(reinterpret_cast<const char *>(&v), 2); };
    auto appendU32 = [&](quint32 v) { out.append(reinterpret_cast<const char *>(&v), 4); };

    out.append("RIFF", 4);
    appendU32(riffSize);
    out.append("WAVEfmt ", 8);
    appendU32(16);
    appendU16(1); // PCM
    appendU16(1); // Mono
    appendU32(sampleRate);
    appendU32(sampleRate * 2);
    appendU16(2);
    appendU16(16);
    out.append("data", 4);
    appendU32(dataBytes);

    for (int i = 0; i < numSamples; ++i) {
        const double sample = std::sin(2.0 * 3.14159265358979323846 * freqHz * i / sampleRate);
        const qint16 pcm = static_cast<qint16>(sample * 24000.0);
        out.append(reinterpret_cast<const char *>(&pcm), 2);
    }
    return write(path, out);
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class OmelodyTests : public QObject {
    Q_OBJECT

private slots:
    void albumArtistGroupingPreviewApplyRestorePreservesQueue() {
        QTemporaryDir dir;
        Backend backend(dir.path(), true, false);
        Track first;
        first.path = dir.filePath("one.flac");
        first.title = "One";
        first.album = "Album";
        first.artist = "Singer";
        first.albumArtist = "Original";
        Track second = first;
        second.path = dir.filePath("two.flac");
        second.title = "Two";
        QVERIFY(write(first.path, "original-one"));
        QVERIFY(write(second.path, "original-two"));
        QString error;
        QVERIFY(backend.database().reconcileSource(dir.path(), {first, second}, &error).id > 0);
        const auto tracks = backend.database().allTracks();
        QCOMPARE(tracks.size(), 2);
        const QVariantList ids{tracks[0].id, tracks[1].id};
        QVERIFY(backend.database().toggleFavorite(tracks[0].id, nullptr, &error));
        QVERIFY(backend.database().recordPlay(tracks[0].id, &error));
        const auto historyBefore = backend.database().listeningStats();
        backend.enqueueTracks(ids);
        const auto queueBefore = backend.database().loadQueue();
        const auto preview = backend.albumArtistGroupingPreview(ids);
        QCOMPARE(preview.value("tracks").toList().size(), 2);
        QVERIFY(backend.database().albumArtistOverride(tracks[0].id).isEmpty());
        QVERIFY(backend.albumArtistGroupingPreview({}).contains("error"));
        QVERIFY(backend.albumArtistGroupingPreview({tracks[0].id, -1}).contains("error"));
        QVERIFY(!backend.setAlbumArtistGrouping({tracks[0].id, -1}, "Group"));
        QVERIFY(backend.database().albumArtistOverride(tracks[0].id).isEmpty());
        QVERIFY(backend.setAlbumArtistGrouping(ids, "Group"));
        QVERIFY(backend.openAlbumForTrack(tracks[0].id));
        QCOMPARE(backend.selectedAlbumArtist(), QString("Group"));
        QCOMPARE(backend.detailTracksModel()->rowCount(), 2);
        QVERIFY(!backend.openAlbumForTrack(999999));
        QCOMPARE(backend.selectedAlbumArtist(), QString("Group"));
        QFile original(first.path);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), QByteArray("original-one"));
        QCOMPARE(backend.database().listeningStats().totalPlays, historyBefore.totalPlays);
        QCOMPARE(backend.database().favoriteTracks().size(), 1);
        QCOMPARE(backend.database().albumArtistOverride(tracks[0].id), QString("Group"));
        QCOMPARE(backend.albumArtistGroupingPreview(ids).value("tracks").toList().first().toMap().value("albumArtist").toString(), QString("Original"));
        QCOMPARE(backend.database().loadQueue().items.size(), queueBefore.items.size());
        QVERIFY(backend.setAlbumArtistGrouping(ids, {}, true));
        QVERIFY(backend.database().albumArtistOverride(tracks[0].id).isEmpty());
        QCOMPARE(backend.database().loadQueue().items.size(), queueBefore.items.size());
    }

    void groupingWaitsForPendingCoverPicker() {
        QTemporaryDir dir;
        PendingFilePicker picker;
        Backend backend(dir.filePath("data"), true, false, &picker);
        Track track;
        track.path = dir.filePath("song.flac");
        track.title = "Song";
        track.artist = "Artist";
        track.album = "Album";
        QString error;
        QVERIFY(backend.database().reconcileSource(dir.path(), {track}, &error).id > 0);
        const qint64 id = backend.database().trackByPath(track.path).id;
        backend.chooseAlbumCover("Album", "Artist");
        QVERIFY(!backend.setAlbumArtistGrouping({id}, "Group"));
        QVERIFY(!backend.errorMessage().isEmpty());
        QVERIFY(backend.database().albumArtistOverride(id).isEmpty());
        emit picker.canceled();
        QVERIFY(backend.setAlbumArtistGrouping({id}, "Group"));
        QVERIFY(backend.errorMessage().isEmpty());
        QCOMPARE(backend.database().albumArtistOverride(id), QString("Group"));
        backend.importYoutubePlaylist("https://evil.example/", "", dir.path());
        const QString unrelatedError = backend.errorMessage();
        QVERIFY(!unrelatedError.isEmpty());
        QVERIFY(backend.setAlbumArtistGrouping({id}, {}, true));
        QCOMPARE(backend.errorMessage(), unrelatedError);
    }

    void albumGroupingSuggestionsRequireReviewAndRevalidate() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("data"), true, false);
        Track base;
        base.path = dir.filePath("base.flac");
        base.title = "First";
        base.album = "Example";
        base.artist = "Main";
        Track guest = base;
        guest.path = dir.filePath("guest.flac");
        guest.title = "Second";
        guest.artist = "Main, Guest";
        QString error;
        QVERIFY(backend.database().reconcileSource(dir.path(), {base, guest}, &error).id > 0);
        base = backend.database().trackByPath(base.path);
        guest = backend.database().trackByPath(guest.path);
        backend.enqueueTracks({base.id, guest.id});
        const auto queueBefore = backend.database().loadQueue();
        backend.findAlbumGroupingSuggestions();
        QTRY_COMPARE_WITH_TIMEOUT(backend.albumGroupingSuggestionsState(), QString("ready"), 5000);
        QCOMPARE(backend.albumGroupingSuggestions().size(), 1);
        const QVariantMap preview = backend.albumGroupingSuggestionPreview(0);
        QCOMPARE(preview.value("rows").toList().size(), 1);
        QCOMPARE(preview.value("destinationRows").toList().size(), 1);
        QCOMPARE(preview.value("artist").toString(), QString("Main"));
        QVERIFY(backend.database().albumArtistOverride(guest.id).isEmpty());
        QVERIFY(backend.database().setAlbumArtistOverride({base.id}, "Changed", &error));
        QVERIFY(backend.approveAlbumGroupingSuggestion(0));
        QTRY_COMPARE_WITH_TIMEOUT(backend.albumGroupingApprovalState(), QString("error"), 5000);
        QCOMPARE(backend.albumGroupingSuggestionsState(), QString("stale"));
        QVERIFY(backend.database().albumArtistOverride(guest.id).isEmpty());
        QVERIFY(backend.database().setAlbumArtistOverride({base.id}, "", &error));
        backend.findAlbumGroupingSuggestions();
        QTRY_COMPARE_WITH_TIMEOUT(backend.albumGroupingSuggestionsState(), QString("ready"), 5000);
        sqlite3 *lock = nullptr;
        QCOMPARE(sqlite3_open(backend.database().path().toUtf8().constData(), &lock), SQLITE_OK);
        const auto closeLock = qScopeGuard([&] { sqlite3_close(lock); });
        QCOMPARE(sqlite3_exec(lock, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr), SQLITE_OK);
        QElapsedTimer start;
        start.start();
        QVERIFY(backend.approveAlbumGroupingSuggestion(0));
        QVERIFY2(start.elapsed() < 250, "Starting approval must not wait for the database lock on the UI thread");
        QCOMPARE(backend.albumGroupingApprovalState(), QString("running"));
        QTest::qWait(100);
        QCOMPARE(backend.albumGroupingApprovalState(), QString("running"));
        QVERIFY(!backend.saveTrackTags(base.id, "First", "Main", "", "Example", "", 0, 0, 0));
        QVERIFY(backend.errorMessage().contains("Wait for the album grouping"));
        QVERIFY(QDir().mkpath(dir.filePath("deferred-scan")));
        backend.scanFolder(dir.filePath("deferred-scan"));
        QVERIFY(backend.scanning());
        QCOMPARE(sqlite3_exec(lock, "COMMIT", nullptr, nullptr, nullptr), SQLITE_OK);
        QTRY_COMPARE_WITH_TIMEOUT(backend.albumGroupingApprovalState(), QString("success"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.scanning(), 5000);
        QCOMPARE(backend.database().albumArtistOverride(guest.id), QString("Main"));
        QVERIFY(backend.database().albumArtistOverride(base.id).isEmpty());
        QCOMPARE(backend.database().albumTracks("Example", "Main").size(), 2);
        const auto queueAfter = backend.database().loadQueue();
        QCOMPARE(queueAfter.items.size(), queueBefore.items.size());
        for (int i = 0; i < queueBefore.items.size(); ++i)
            QCOMPARE(queueAfter.items[i].id, queueBefore.items[i].id);
        QCOMPARE(backend.albumGroupingSuggestionsState(), QString("stale"));
        QVERIFY(backend.setAlbumArtistGrouping({guest.id}, "", true));
        backend.findAlbumGroupingSuggestions();
        QCOMPARE(backend.albumGroupingSuggestionsState(), QString("loading"));
        QVERIFY(backend.setAlbumArtistGrouping({guest.id}, "Different"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.albumGroupingSuggestionsState(), QString("stale"), 5000);
        QVERIFY(backend.albumGroupingSuggestions().isEmpty());
        QVERIFY(!backend.approveAlbumGroupingSuggestion(0));
        QCOMPARE(backend.database().albumArtistOverride(guest.id), QString("Different"));
    }

    void albumSuggestionWorkflowReviewsBothSides() {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.filePath("music")));
        const QString firstPath = dir.filePath("music/one.wav");
        const QString secondPath = dir.filePath("music/two.wav");
        QVERIFY(writeSineWav(firstPath));
        QVERIFY(writeSineWav(secondPath));
        Track tags;
        tags.title = "First";
        tags.album = "Example";
        tags.artist = "Main";
        QString error;
        QVERIFY2(LibraryScanner::writeTrackTags(firstPath, tags, &error), qPrintable(error));
        tags.title = "Second";
        tags.artist = "Main, Guest";
        QVERIFY2(LibraryScanner::writeTrackTags(secondPath, tags, &error), qPrintable(error));
        QFile source(secondPath);
        QVERIFY(source.open(QIODevice::ReadOnly));
        const QByteArray original = source.readAll();
        source.close();
        Backend backend(dir.filePath("data"), true, false);
        backend.completeOnboarding();
        backend.scanFolder(dir.filePath("music"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 2, 5000);
        if (qEnvironmentVariableIsSet("OMED_TEST_GROUPING_LIGHT")) {
            QVERIFY(QDir().mkpath(dir.filePath("theme")));
            QVERIFY(write(dir.filePath("theme/colors.toml"),
                          "background = \"#f5f5f5\"\nforeground = \"#222222\"\n"
                          "accent = \"#345a94\"\nselection = \"#d0d8e0\"\nmuted = \"#555555\"\n"));
        }
        Theme theme(dir.path());
        if (qEnvironmentVariableIsSet("OMED_TEST_GROUPING_DA"))
            QVERIFY(write(dir.filePath("language"), "da\n"));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        const auto removeTranslator = qScopeGuard([&] { QCoreApplication::removeTranslator(&translator); });
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(1))));
        auto *find = item(window->contentItem(), "findAlbumSplits");
        QVERIFY(find && find->isVisible());
        QVERIFY(QMetaObject::invokeMethod(find, "click"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.albumGroupingSuggestionsState(), QString("ready"), 5000);
        QTRY_COMPARE(backend.albumGroupingSuggestions().size(), 1);
        const QString listScreenshot = qEnvironmentVariable("OMED_TEST_SUGGESTIONS_LIST_SHOT");
        if (!listScreenshot.isEmpty()) {
            QTest::qWait(300);
            QVERIFY(window->grabWindow().save(listScreenshot));
        }
        QQuickItem *review = nullptr;
        QTRY_VERIFY((review = item(window->contentItem(), "reviewAlbumSuggestion")));
        review->forceActiveFocus();
        QTRY_VERIFY(review->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Return);
        auto *dialog = window->findChild<QObject *>("albumArtistGroupingDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(dialog->property("rows").toList().size(), 1);
        QCOMPARE(dialog->property("destinationRows").toList().size(), 1);
        auto *input = window->findChild<QObject *>("groupingArtistInput");
        auto *apply = window->findChild<QObject *>("groupingApply");
        auto *back = window->findChild<QObject *>("groupingCancel");
        auto *suggestionsDialog = window->findChild<QObject *>("albumSuggestionsDialog");
        QVERIFY(input && apply && back && suggestionsDialog);
        QVERIFY(input->property("readOnly").toBool());
        QCOMPARE(input->property("text").toString(), QString("Main"));
        QCOMPARE(backend.database().albums().size(), 2);
        QVERIFY(QMetaObject::invokeMethod(back, "click"));
        QTRY_VERIFY(suggestionsDialog->property("opened").toBool());
        QCOMPARE(backend.database().albums().size(), 2);
        QTRY_VERIFY((review = item(window->contentItem(), "reviewAlbumSuggestion")));
        QTRY_VERIFY(review->isVisible());
        QVERIFY(QMetaObject::invokeMethod(review, "click"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        const QString screenshot = qEnvironmentVariable("OMED_TEST_SUGGESTION_SHOT");
        if (!screenshot.isEmpty()) {
            QTest::qWait(300);
            QVERIFY(window->grabWindow().save(screenshot));
        }
        Track changed = backend.database().trackByPath(secondPath);
        changed.title = "Updated elsewhere";
        QVERIFY(backend.database().updateTrackMetadata(changed.id, changed, &error));
        QVERIFY(QMetaObject::invokeMethod(apply, "click"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.albumGroupingApprovalState(), QString("error"), 5000);
        QCOMPARE(backend.albumGroupingSuggestionsState(), QString("stale"));
        QVERIFY(dialog->property("opened").toBool());
        QVERIFY(!apply->property("enabled").toBool());
        auto *checkAgain = window->findChild<QObject *>("groupingCheckAgain");
        QVERIFY(checkAgain && checkAgain->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(checkAgain, "click"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.albumGroupingSuggestionsState(), QString("ready"), 5000);
        QTRY_VERIFY((review = item(window->contentItem(), "reviewAlbumSuggestion")));
        QTRY_VERIFY(review->isVisible());
        QVERIFY(QMetaObject::invokeMethod(review, "click"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(apply, "click"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QCOMPARE(backend.database().albums().size(), 1);
        QCOMPARE(backend.database().albumTracks("Example", "Main").size(), 2);
        QTRY_VERIFY(suggestionsDialog->property("opened").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(backend.albumGroupingSuggestionsState(), QString("ready"), 5000);
        QVERIFY(backend.albumGroupingSuggestions().isEmpty());
        QVERIFY(!suggestionsDialog->property("completionNotice").toString().isEmpty());
        QVERIFY(source.open(QIODevice::ReadOnly));
        QCOMPARE(source.readAll(), original);
    }

    void groupingDialogRequiresReviewAndPreservesSelection() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("data"), true, false);
        backend.completeOnboarding();
        Track first;
        first.path = dir.filePath("one.flac");
        first.title = "First song";
        first.album = "Example album";
        first.artist = "Main artist";
        Track second = first;
        second.path = dir.filePath("two.flac");
        second.title = "Second song";
        second.artist = "Main artist, Guest";
        QString error;
        QVERIFY(backend.database().reconcileSource(dir.path(), {first, second}, &error).id > 0);
        const auto tracks = backend.database().allTracks();
        QCOMPARE(tracks.size(), 2);
        const QVariantList ids{tracks[0].id, tracks[1].id};
        backend.enqueueTracks(ids);
        const auto queueBefore = backend.database().loadQueue();
        if (qEnvironmentVariableIsSet("OMED_TEST_GROUPING_LIGHT")) {
            QVERIFY(QDir().mkpath(dir.filePath("theme")));
            QVERIFY(write(dir.filePath("theme/colors.toml"),
                          "background = \"#f5f5f5\"\nforeground = \"#222222\"\n"
                          "accent = \"#345a94\"\nselection = \"#d0d8e0\"\nmuted = \"#555555\"\n"));
        }
        Theme theme(dir.path());
        if (qEnvironmentVariableIsSet("OMED_TEST_GROUPING_DA"))
            QVERIFY(write(dir.filePath("language"), "da\n"));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        const auto removeTranslator = qScopeGuard([&] { QCoreApplication::removeTranslator(&translator); });
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        window->resize(780, 560);
        auto *dialog = window->findChild<QObject *>("albumArtistGroupingDialog");
        QVERIFY(dialog);
        auto open = [&] {
            return QMetaObject::invokeMethod(dialog, "openForTracks", Q_ARG(QVariant, ids));
        };
        QVERIFY(open());
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(dialog->property("rows").toList().size(), 2);
        auto *input = window->findChild<QObject *>("groupingArtistInput");
        auto *cancel = window->findChild<QObject *>("groupingCancel");
        auto *apply = window->findChild<QObject *>("groupingApply");
        auto *restore = window->findChild<QObject *>("groupingRestore");
        QVERIFY(input && cancel && apply && restore);
        auto *previewScrollBar = window->findChild<QQuickItem *>("groupingPreviewScrollBar");
        QVERIFY(previewScrollBar);
        QTRY_VERIFY(previewScrollBar->isVisible());
        QVERIFY(previewScrollBar->height() > previewScrollBar->width());
        QVERIFY(!apply->property("enabled").toBool());
        const QString screenshot = qEnvironmentVariable("OMED_TEST_GROUPING_SHOT");
        if (!screenshot.isEmpty()) {
            QTest::qWait(300);
            QVERIFY(window->grabWindow().save(screenshot));
        }
        auto *previewList = window->findChild<QQuickItem *>("groupingPreview");
        QVERIFY(previewList);
        QVariantList manyRows;
        for (int i = 0; i < 1000; ++i)
            manyRows.append(QVariantMap{{"title", QString("Track %1").arg(i)}, {"path", QString("/music/%1").arg(i)}});
        QVERIFY(dialog->setProperty("rows", manyRows));
        QTRY_VERIFY(item(previewList, "groupingPreviewRow"));
        std::function<int(QQuickItem *)> countPreviewRows = [&](QQuickItem *parent) {
            int count = 0;
            for (auto *child : parent->childItems()) {
                count += child->objectName() == "groupingPreviewRow" ? 1 : 0;
                count += countPreviewRows(child);
            }
            return count;
        };
        QVERIFY(countPreviewRows(previewList) < 50);
        window->setMinimumHeight(300);
        window->resize(780, 420);
        QTRY_COMPARE(window->height(), 420);
        auto *applyItem = qobject_cast<QQuickItem *>(apply);
        QVERIFY(applyItem);
        QTRY_VERIFY(applyItem->mapToScene(QPointF(0, applyItem->height())).y() <= window->height());
        QVERIFY(applyItem->mapToScene(QPointF()).y() >= 0);
        auto *formScroller = window->findChild<QQuickItem *>("groupingFormScroller");
        auto *inputItem = qobject_cast<QQuickItem *>(input);
        QVERIFY(formScroller && inputItem);
        inputItem->forceActiveFocus();
        QTRY_VERIFY(inputItem->mapToItem(formScroller, QPointF()).y() >= -1);
        QTRY_VERIFY(inputItem->mapToItem(formScroller, QPointF(0, inputItem->height())).y()
                    <= formScroller->height() + 1);
        window->resize(780, 560);
        QVERIFY(QMetaObject::invokeMethod(cancel, "click"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QVERIFY(backend.database().albumArtistOverride(tracks[0].id).isEmpty());
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(open());
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(input->setProperty("text", "Main artist"));
        QTRY_VERIFY(apply->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(apply, "click"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QCOMPARE(backend.database().albumTracks("Example album", "Main artist").size(), 2);
        const auto queueAfter = backend.database().loadQueue();
        QCOMPARE(queueAfter.items.size(), queueBefore.items.size());
        for (int i = 0; i < queueBefore.items.size(); ++i) {
            QCOMPARE(queueAfter.items[i].id, queueBefore.items[i].id);
            QCOMPARE(queueAfter.items[i].track.id, queueBefore.items[i].track.id);
        }
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(open());
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(restore, "click"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QVERIFY(backend.database().albumArtistOverride(tracks[0].id).isEmpty());
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(open());
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(input->setProperty("text", "New grouping"));
        QVERIFY(backend.database().setAlbumArtistOverride({tracks[0].id}, "Changed elsewhere", &error));
        QVERIFY(QMetaObject::invokeMethod(apply, "click"));
        QVERIFY(dialog->property("opened").toBool());
        QVERIFY(!dialog->property("operationError").toString().isEmpty());
        QCOMPARE(backend.database().albumArtistOverride(tracks[0].id), QString("Changed elsewhere"));
        QVERIFY(backend.database().albumArtistOverride(tracks[1].id).isEmpty());
    }

    void mouseWheelScrollIsFasterWithoutChangingTouchpad() {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import "."
            Window {
                width: 400; height: 400; visible: true
                Flickable {
                    id: viewport
                    objectName: "scroll"
                    anchors.fill: parent
                    contentHeight: 5000
                    interactive: false
                    SmoothWheelScroll { flickable: viewport; reducedMotion: true }
                }
            }
        )", QUrl("qrc:/WheelTest.qml"));
        QScopedPointer<QObject> instance(component.create());
        QVERIFY2(instance, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(instance.data());
        QVERIFY(window);
        auto *scroll = window->findChild<QQuickItem *>("scroll");
        QVERIFY(scroll);
        QTRY_VERIFY(window->isVisible());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        const QPointF position(100, 100);
        auto wheel = [&](const QPoint &pixel, const QPoint &angle, const QPointingDevice *device) {
            QWheelEvent event(position, window->mapToGlobal(position.toPoint()), pixel, angle,
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false,
                              Qt::MouseEventNotSynthesized, device);
            QCoreApplication::sendEvent(window, &event);
        };
        wheel(QPoint(0, -5), QPoint(0, -120), QPointingDevice::primaryPointingDevice());
        QCOMPARE(scroll->property("contentY").toDouble(), 336.0);
        scroll->setProperty("contentY", 0);
        QPointingDevice touchpad("test touchpad", 42, QInputDevice::DeviceType::TouchPad,
                                 QPointingDevice::PointerType::Finger,
                                 QInputDevice::Capability::Position, 1, 0);
        wheel(QPoint(0, -20), QPoint(0, -120), &touchpad);
        QCOMPARE(scroll->property("contentY").toDouble(), 29.0);
    }
    void trackListWheelAndScrollbarAllowNavigation() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        Backend backend(dir.filePath("data"), true, false);
        backend.setReducedMotion(true);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import "."
            Window {
                width: 800; height: 400; visible: true
                ListModel { id: tracks }
                function clearTracks() { tracks.clear() }
                Component.onCompleted: {
                    for (let i = 0; i < 100; ++i)
                        tracks.append({trackId: i + 1, title: "Song " + i, artist: "Artist",
                                       album: "Album", trackNumber: i + 1, durationSeconds: 180,
                                       artworkUrl: "", artworkAccent: "", favorite: false, hidden: false})
                }
                TrackListView { anchors.fill: parent; model: tracks }
            }
        )", QUrl("qrc:/TrackListTest.qml"));
        QScopedPointer<QObject> instance(component.create());
        QVERIFY2(instance, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(instance.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *list = window->findChild<QQuickItem *>("trackList");
        auto *bar = window->findChild<QQuickItem *>("trackScrollBar");
        QVERIFY(list && bar);
        QTRY_VERIFY(bar->isVisible());
        const QPointF local = list->mapToScene(QPointF(300, 80));
        QWheelEvent wheel(local, window->mapToGlobal(local.toPoint()), QPoint(0, -5), QPoint(0, -120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &wheel);
        QCOMPARE(list->property("contentY").toDouble(), 336.0);
        const QPointF start = bar->mapToScene(QPointF(bar->width() / 2, 10));
        const QPointF finish = bar->mapToScene(QPointF(bar->width() / 2, bar->height() - 10));
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start.toPoint());
        QTest::mouseMove(window, finish.toPoint(), 50);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, finish.toPoint());
        QVERIFY(list->property("contentY").toDouble() > 1000.0);
        const double beforeRowClick = list->property("contentY").toDouble();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          list->mapToScene(QPointF(300, 80)).toPoint());
        QCOMPARE(list->property("contentY").toDouble(), beforeRowClick);
        const double beforeFocusChange = list->property("contentY").toDouble();
        QQuickWindow other;
        other.resize(200, 200);
        other.show();
        QVERIFY(QTest::qWaitForWindowExposed(&other));
        other.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QCOMPARE(list->property("contentY").toDouble(), beforeFocusChange);
        QVERIFY(QMetaObject::invokeMethod(window, "clearTracks"));
        QTRY_VERIFY(!bar->isVisible());
    }
    void trackListPreservesVisibleTrackAcrossModelRefresh() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        Backend backend(dir.filePath("data"), true, false);
        TrackListModel tracks;
        QVector<Track> rows;
        for (int i = 0; i < 100; ++i) {
            Track track;
            track.id = i + 1;
            track.title = QString("Song %1").arg(i);
            rows.append(track);
        }
        tracks.setTracks(rows);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("testTracks", &tracks);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import "."
            Window {
                width: 800; height: 400; visible: true
                TrackListView { objectName: "trackRoot"; anchors.fill: parent; model: testTracks }
            }
        )", QUrl("qrc:/TrackRefreshTest.qml"));
        QScopedPointer<QObject> instance(component.create());
        QVERIFY2(instance, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(instance.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *list = window->findChild<QQuickItem *>("trackList");
        QVERIFY(list);
        QVERIFY(list->setProperty("contentY", 20 * 56 + 10));
        Track added;
        added.id = 1000;
        added.title = "New first song";
        rows.prepend(added);
        tracks.setTracks(rows);
        QTRY_COMPARE(list->property("contentY").toDouble(), 21 * 56.0 + 10);
        auto *root = window->findChild<QQuickItem *>("trackRoot");
        QVERIFY(root);
        QVERIFY(root->setProperty("selectedIds", QVariantList{qint64(21), qint64(5)}));
        QVERIFY(root->setProperty("anchorIndex", 4));
        rows.removeIf([](const Track &track) { return track.id == 5; });
        tracks.setTracks(rows);
        const QVariant selected = root->property("selectedIds");
        const QVariantList retained = selected.metaType().id() == qMetaTypeId<QJSValue>()
                                          ? selected.value<QJSValue>().toVariant().toList() : selected.toList();
        QCOMPARE(retained, (QVariantList{qint64(21)}));
        QCOMPARE(root->property("anchorIndex").toInt(), -1);
    }
    void importProgressCardShowsLiveStatus() {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import "."
            Window {
                width: 400; height: 160; visible: true
                ImportProgressCard {
                    anchors.left: parent.left; anchors.right: parent.right
                    status: "Item 2 of 10 - 45%"
                    foregroundColor: "white"
                    surfaceColor: "black"
                    accentColor: "coral"
                    reducedMotion: true
                }
            }
        )", QUrl("qrc:/ImportCardTest.qml"));
        QScopedPointer<QObject> instance(component.create());
        QVERIFY2(instance, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(instance.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *card = window->findChild<QQuickItem *>("importProgressCard");
        auto *text = window->findChild<QQuickItem *>("importProgressText");
        auto *track = window->findChild<QQuickItem *>("importActivityTrack");
        QVERIFY(card && text && track);
        QCOMPARE(text->property("text").toString(), QString("Item 2 of 10 - 45%"));
        QVERIFY(card->setProperty("status", "Indexing downloaded tracks…"));
        QCOMPARE(text->property("text").toString(), QString("Indexing downloaded tracks…"));
        QVERIFY(track->isVisible());
    }
    void libraryGridScrollbarAppearsOnlyWhenNeeded() {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import "."
            Window {
                id: gridWindow
                width: 400; height: 300; visible: true
                property int itemCount: 2
                GridView {
                    id: grid
                    anchors.fill: parent
                    cellWidth: 100; cellHeight: 100
                    model: gridWindow.itemCount
                    delegate: Item { width: 100; height: 100 }
                    ScrollBar.vertical: LibraryScrollBar {
                        objectName: "gridScrollBar"
                        flickable: grid
                        foregroundColor: "white"
                        accentColor: "coral"
                        reducedMotion: true
                    }
                }
            }
        )", QUrl("qrc:/LibraryScrollTest.qml"));
        QScopedPointer<QObject> instance(component.create());
        QVERIFY2(instance, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(instance.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *bar = window->findChild<QQuickItem *>("gridScrollBar");
        QVERIFY(bar);
        QTRY_VERIFY(!bar->isVisible());
        QVERIFY(window->setProperty("itemCount", 100));
        QTRY_VERIFY(bar->isVisible());
        QVERIFY(window->setProperty("itemCount", 2));
        QTRY_VERIFY(!bar->isVisible());
    }
    void trackContextMenuShowsReadableActions() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        Backend backend(dir.filePath("data"), true, false);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import "."
            Window {
                width: 800; height: 600; visible: true
                TrackContextMenu { }
            }
        )", QUrl("qrc:/MenuTest.qml"));
        QScopedPointer<QObject> instance(component.create());
        QVERIFY2(instance, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(instance.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *menu = window->findChild<QObject *>("trackContextMenu");
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(menu, "openForTracks",
            Q_ARG(QVariant, QVariantList{1}), Q_ARG(QVariant, 1), Q_ARG(QVariant, "Song"),
            Q_ARG(QVariant, "Artist"), Q_ARG(QVariant, "Album"), Q_ARG(QVariant, false),
            Q_ARG(QVariant, false), Q_ARG(QVariant, 0)));
        for (const char *name : {"contextPlayNow", "contextPlayNext", "contextEnqueue", "contextFavorite", "contextTrackInfo"}) {
            auto *action = menu->findChild<QObject *>(name);
            QVERIFY(action);
            auto *label = action->property("contentItem").value<QObject *>();
            QVERIFY(label);
            QVERIFY(action->property("visible").toBool());
            QVERIFY(action->property("height").toDouble() > 0);
            QCOMPARE(label->property("text"), action->property("text"));
            QCOMPARE(label->property("color").value<QColor>(), theme.foreground());
            auto *hover = action->findChild<QObject *>("contextActionHover");
            QVERIFY(hover);
            QCOMPARE(hover->property("cursorShape").toInt(), int(Qt::PointingHandCursor));
        }
        QCOMPARE(menu->findChild<QObject *>("contextTrackInfo")->property("text").toString(),
                 QString("Track info & tags"));
        auto *playNext = qobject_cast<QQuickItem *>(menu->findChild<QObject *>("contextPlayNext"));
        QVERIFY(playNext);
        auto *hover = playNext->findChild<QObject *>("contextActionHover");
        auto *background = playNext->property("background").value<QObject *>();
        QVERIFY(hover && background);
        QTest::qWait(300); // Allow the popup's opening animation to finish.
        QTest::mouseMove(window, playNext->mapToScene(QPointF(playNext->width() / 2, playNext->height() / 2)).toPoint());
        QTRY_VERIFY(hover->property("hovered").toBool());
        QTRY_VERIFY(background->property("color").value<QColor>().alpha() > 0);
    }
    void groupingContextMenuEmitsSelectedIds() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        Backend backend(dir.filePath("data"), true, false);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import "."
            Window {
                width: 800; height: 800; visible: true
                TrackContextMenu { }
            }
        )", QUrl("qrc:/GroupingMenuTest.qml"));
        QScopedPointer<QObject> instance(component.create());
        QVERIFY2(instance, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(instance.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *menu = window->findChild<QObject *>("trackContextMenu");
        QVERIFY(menu);
        QSignalSpy spy(menu, SIGNAL(groupingRequested(QVariant)));
        QVERIFY(spy.isValid());
        QVERIFY(QMetaObject::invokeMethod(menu, "openForTracks",
            Q_ARG(QVariant, (QVariantList{11, 22})), Q_ARG(QVariant, 11), Q_ARG(QVariant, "One"),
            Q_ARG(QVariant, "Artist"), Q_ARG(QVariant, "Album"), Q_ARG(QVariant, false),
            Q_ARG(QVariant, false), Q_ARG(QVariant, 0)));
        auto *action = qobject_cast<QQuickItem *>(menu->findChild<QObject *>("contextAlbumArtistGrouping"));
        QVERIFY(action);
        QTest::qWait(300);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          action->mapToScene(QPointF(action->width() / 2, action->height() / 2)).toPoint());
        QTRY_COMPARE(spy.size(), 1);
        const QVariant firstIds = spy.takeFirst().first();
        QCOMPARE(firstIds.metaType().id() == qMetaTypeId<QJSValue>()
                     ? firstIds.value<QJSValue>().toVariant().toList() : firstIds.toList(),
                 (QVariantList{11, 22}));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(menu, "openForTracks",
            Q_ARG(QVariant, QVariantList{33}), Q_ARG(QVariant, 33), Q_ARG(QVariant, "One"),
            Q_ARG(QVariant, "Artist"), Q_ARG(QVariant, "Album"), Q_ARG(QVariant, false),
            Q_ARG(QVariant, false), Q_ARG(QVariant, 0)));
        QTest::qWait(300);
        action->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(spy.size(), 1);
        const QVariant secondIds = spy.takeFirst().first();
        QCOMPARE(secondIds.metaType().id() == qMetaTypeId<QJSValue>()
                     ? secondIds.value<QJSValue>().toVariant().toList() : secondIds.toList(),
                 (QVariantList{33}));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QSignalSpy albumSpy(menu, SIGNAL(goToAlbumRequested(double)));
        QVERIFY(albumSpy.isValid());
        QVERIFY(QMetaObject::invokeMethod(menu, "openForTracks",
            Q_ARG(QVariant, QVariantList{33}), Q_ARG(QVariant, 33), Q_ARG(QVariant, "One"),
            Q_ARG(QVariant, "Featured artist"), Q_ARG(QVariant, "Album"), Q_ARG(QVariant, false),
            Q_ARG(QVariant, false), Q_ARG(QVariant, 0)));
        QTest::qWait(300);
        auto *albumAction = qobject_cast<QQuickItem *>(menu->findChild<QObject *>("contextGoToAlbum"));
        QVERIFY(albumAction);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          albumAction->mapToScene(QPointF(albumAction->width() / 2, albumAction->height() / 2)).toPoint());
        QTRY_COMPARE(albumSpy.size(), 1);
        QCOMPARE(albumSpy.first().first().toDouble(), 33.0);
    }
    void youtubeImportIndexesCompletedDownloadsInOrder() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir().mkpath(dir.filePath("bin")));
        QVERIFY(QDir().mkpath(dir.filePath("music")));
        QVERIFY(writeSineWav(dir.filePath("fixture.wav")));
        QVERIFY(writeSineWav(dir.filePath("music/unrelated.wav")));
        const QString downloader = dir.filePath("bin/yt-dlp");
        const QByteArray script = "#!/bin/sh\n"
            "while [ \"$#\" -gt 0 ]; do\n"
            "  if [ \"$1\" = \"-o\" ]; then shift; output=\"$1\"; fi\n"
            "  if [ \"$1\" = 'before_dl:OMED_ITEM:%(playlist_index)j,%(playlist_count)j' ]; then item_template=1; fi\n"
            "  shift\n"
            "done\n"
            "folder=\"${output%/*}\"\n"
            "if [ -n \"$OMED_TEST_FAIL\" ]; then echo 'ERROR: unavailable' >&2; exit 1; fi\n"
            "if [ -z \"$item_template\" ]; then echo 'ERROR: missing item template' >&2; exit 1; fi\n"
            "printf 'OMED_ITEM:null,null\\n[download] unknown total\\n'\n"
            "printf 'OMED_ITEM:1,2\\n[download] 20%%\\n'\n"
            "/bin/cp \"$OMED_TEST_WAV\" \"$folder/000002-second.wav\"\n"
            "/bin/cp \"$OMED_TEST_WAV\" \"$folder/000001-first.wav\"\n"
            "printf 'OMED_PATH:\"%s/000001-first.wav\"\\n' \"$folder\"\n"
            "printf 'OMED_ITEM:2,2\\n[download] 80%%\\n'\n"
            "printf 'OMED_PATH:\"%s/000002-second.wav\"\\n' \"$folder\"\n"
            "printf 'ERROR: [youtube] failed-id: Video unavailable\\n' >&2\n"
            "exit 1\n";
        QVERIFY(write(downloader, script));
        const QString ffmpeg = dir.filePath("bin/ffmpeg");
        QVERIFY(write(ffmpeg, "#!/bin/sh\nexit 0\n"));
        QVERIFY(QFile::setPermissions(downloader, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(ffmpeg, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QByteArray oldPath = qgetenv("PATH");
        qputenv("PATH", QFile::encodeName(dir.filePath("bin")) + ":" + oldPath);
        qputenv("OMED_TEST_WAV", QFile::encodeName(dir.filePath("fixture.wav")));
        const auto cleanup = qScopeGuard([&] { qputenv("PATH", oldPath); qunsetenv("OMED_TEST_WAV"); });
        Backend backend(dir.filePath("data"), true, false);
        QStringList progress;
        connect(&backend, &Backend::youtubeImportChanged, &backend, [&] {
            progress.append(backend.youtubeImportProgress());
        });
        qputenv("OMED_TEST_FAIL", "1");
        backend.importYoutubePlaylist("https://www.youtube.com/playlist?list=example", "Failed", dir.filePath("music"), "playlist");
        QTRY_VERIFY_WITH_TIMEOUT(!backend.youtubeImporting(), 15000);
        QVERIFY(backend.database().playlists().isEmpty());
        QVERIFY(backend.errorMessage().contains("unavailable"));
        QVERIFY(backend.youtubeImportFailures().contains("ERROR: unavailable"));
        qunsetenv("OMED_TEST_FAIL");
        backend.importYoutubePlaylist("https://evil.example/playlist?list=x", "Test", dir.filePath("music"));
        QVERIFY(!backend.youtubeImporting());
        QVERIFY(!backend.errorMessage().isEmpty());
        backend.importYoutubePlaylist("https://www.youtube.com/playlist?list=example", "Test", dir.filePath("music"), "playlist");
        QVERIFY(backend.youtubeImporting());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.youtubeImporting(), 15000);
        const auto playlists = backend.database().playlists();
        QVERIFY(progress.contains("Item 1 of 2 — [download] 20%"));
        QVERIFY(progress.contains("Item 2 of 2 — [download] 80%"));
        QVERIFY(progress.contains("[download] unknown total"));
        QVERIFY(backend.youtubeImportFailures().contains("failed-id"));
        QVERIFY(!backend.youtubeImportFailures().contains("ERROR: unavailable"));
        {
            Theme theme(dir.path());
            Translator translator(dir.filePath("language"));
            QQmlApplicationEngine engine;
            engine.rootContext()->setContextProperty("theme", &theme);
            engine.rootContext()->setContextProperty("backend", &backend);
            engine.rootContext()->setContextProperty("translator", &translator);
            engine.load(QUrl("qrc:/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());
            auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
            QVERIFY(window && QTest::qWaitForWindowExposed(window));
            auto *button = item(window->contentItem(), "importReportButton");
            QVERIFY(button && button->isVisible());
            QVERIFY(QMetaObject::invokeMethod(button, "click"));
            auto *details = item(window->contentItem(), "importFailuresText");
            QVERIFY(details);
            QVERIFY(details->property("text").toString().contains("failed-id"));
        }
        QCOMPARE(playlists.size(), 1);
        const auto tracks = backend.database().playlistTracks(playlists.first().id);
        QCOMPARE(tracks.size(), 2);
        QVERIFY(tracks[0].path.endsWith("000001-first.wav"));
        QVERIFY(tracks[1].path.endsWith("000002-second.wav"));
        QVERIFY(backend.errorMessage().contains("failed"));
        backend.importYoutubePlaylist("https://youtu.be/example", "", dir.filePath("music"));
        QVERIFY(backend.youtubeImporting());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.youtubeImporting(), 15000);
        QCOMPARE(backend.database().playlists().size(), 1);
        QCOMPARE(backend.database().trackCount(), 3);
    }
    void initTestCase() {
        QQuickStyle::setStyle("Material");
        qmlRegisterType<VisualizerItem>("Omelody", 1, 0, "VisualizerView");
    }

    // --- Scanner & Artwork Cache ---

    void scannerPreservesTaggedMetadataForDiscovery() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir().mkpath(dir.filePath("music")));
        const QString path = dir.filePath("music/tagged.wav");
        QVERIFY(writeSineWav(path));
        Track tagged;
        tagged.title = "Song";
        tagged.artist = "Guest Artist";
        tagged.albumArtist = "Album Artist";
        tagged.album = "Album";
        tagged.genre = "Jazz";
        tagged.year = 2020;
        tagged.trackNumber = 3;
        tagged.discNumber = 2;
        QString error;
        QVERIFY2(LibraryScanner::writeTrackTags(path, tagged, &error), qPrintable(error));
        QFile source(path);
        QVERIFY(source.open(QIODevice::ReadOnly));
        const QByteArray original = source.readAll();
        source.close();
        ArtworkCache artwork(dir.filePath("art"));
        const auto result = LibraryScanner::scanFolder(dir.filePath("music"), artwork);
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.tracks.size(), 1);
        const Track track = result.tracks.first();
        QCOMPARE(track.title, tagged.title);
        QCOMPARE(track.artist, tagged.artist);
        QCOMPARE(track.albumArtist, tagged.albumArtist);
        QCOMPARE(track.album, tagged.album);
        QCOMPARE(track.genre, tagged.genre);
        QCOMPARE(track.year, tagged.year);
        QCOMPARE(track.trackNumber, tagged.trackNumber);
        QCOMPARE(track.discNumber, tagged.discNumber);
        QVERIFY(source.open(QIODevice::ReadOnly));
        QCOMPARE(source.readAll(), original);
        Database database;
        QVERIFY2(database.open(dir.filePath("library.sqlite3"), &error), qPrintable(error));
        QVERIFY(database.reconcileSource(dir.filePath("music"), result.tracks, &error).id > 0);
        const auto stored = database.allTracks();
        QCOMPARE(stored.size(), 1);
        QCOMPARE(stored.first().albumArtist, tagged.albumArtist);
        QCOMPARE(stored.first().album, tagged.album);
        QCOMPARE(stored.first().genre, tagged.genre);
        QCOMPARE(stored.first().year, tagged.year);
        QCOMPARE(stored.first().trackNumber, tagged.trackNumber);
        QCOMPARE(stored.first().discNumber, tagged.discNumber);
    }

    void scannerIndexesRealAudioSidecarArtAndReusesCache() {
        QTemporaryDir musicDir;
        QTemporaryDir cacheDir;

        const QString wavPath = musicDir.filePath("quiet-intro.wav");
        QVERIFY(writeSineWav(wavPath, 440.0, 0.2));
        QFile origFile(wavPath);
        QVERIFY(origFile.open(QIODevice::ReadOnly));
        const QByteArray originalBytes = origFile.readAll();

        QImage cover(64, 64, QImage::Format_RGB888);
        cover.fill(QColor(40, 120, 200));
        QVERIFY(cover.save(musicDir.filePath("cover.png"), "PNG"));

        ArtworkCache art(cacheDir.path());
        const ScanOutcome first = LibraryScanner::scanFolder(musicDir.path(), art);
        QVERIFY(first.ok);
        QCOMPARE(first.report.discovered, 1);
        QCOMPARE(first.report.indexed, 1);
        QCOMPARE(first.tracks.size(), 1);
        QCOMPARE(first.tracks[0].title, QString("quiet-intro"));
        QVERIFY(!first.tracks[0].artworkPath.isEmpty());
        QVERIFY(QFileInfo::exists(first.tracks[0].artworkPath));
        QCOMPARE(first.tracks[0].artworkAccent, QString("#2878c8"));

        // Source audio file is never modified.
        QFile afterFile(wavPath);
        QVERIFY(afterFile.open(QIODevice::ReadOnly));
        QCOMPARE(afterFile.readAll(), originalBytes);

        // Incremental scan reuses cached track entry when unchanged.
        QHash<QString, Track> cache;
        Track cached = first.tracks[0];
        cached.title = QStringLiteral("Cached Title");
        cache.insert(cached.path, cached);

        const ScanOutcome second = LibraryScanner::scanFolder(musicDir.path(), art, cache);
        QVERIFY(second.ok);
        QCOMPARE(second.tracks.size(), 1);
        QCOMPARE(second.tracks[0].title, QString("Cached Title"));
    }

    // --- SQLite Database & Stable Queue IDs ---

    void exclusionFoundationRetainsOrphansAndTheirData() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString databasePath = dir.filePath("library.sqlite3");
        QString error;
        qint64 trackId = 0;
        qint64 playlistId = 0;
        qint64 queueId = 0;
        {
            Database db;
            QVERIFY2(db.open(databasePath, &error), qPrintable(error));
            Track track;
            track.path = QStringLiteral("/fixture/music/song.flac");
            track.title = QStringLiteral("Song");
            const auto first = db.reconcileSource("/fixture/music", {track}, &error);
            const auto second = db.reconcileSource("/fixture/music/nested", {track}, &error);
            QVERIFY2(first.id > 0 && second.id > 0, qPrintable(error));
            bool found = false;
            trackId = db.trackByPath(track.path, &found).id;
            QVERIFY(found);
            bool favorite = false;
            QVERIFY(db.toggleFavorite(trackId, &favorite, &error));
            QVERIFY(favorite);
            playlistId = db.createPlaylist("Saved", &error).id;
            QVERIFY(playlistId > 0);
            QVERIFY(db.addToPlaylist(playlistId, trackId, &error));
            queueId = db.insertQueueItem(trackId, 0, &error);
            QVERIFY(queueId > 0);
            QVERIFY(db.recordPlay(trackId, &error));

            QVERIFY2(db.excludeTrack(trackId, &error), qPrintable(error));
            QVERIFY(db.excludeTrack(trackId, &error)); // Idempotent.
            QVERIFY(!db.excludeTrack(-1, &error));
            QVERIFY(!error.isEmpty());

            QVERIFY2(db.reconcileSource("/fixture/music", {}, &error).id > 0, qPrintable(error));
            QVERIFY2(db.removeSource(second.id, &error), qPrintable(error));
            QCOMPARE(db.trackByPath(track.path, &found).id, trackId);
            QVERIFY(found);
            QCOMPARE(db.favoriteTracks().size(), 1);
            QCOMPARE(db.playlistTracks(playlistId).size(), 1);
            QCOMPARE(db.loadQueue().items.size(), 1);
            QCOMPARE(db.loadQueue().items[0].id, queueId);
            QCOMPARE(db.trackById(trackId).playCount, 1);
        }
        {
            Database db;
            QVERIFY2(db.open(databasePath, &error), qPrintable(error));
            bool found = false;
            QCOMPARE(db.trackByPath("/fixture/music/song.flac", &found).id, trackId);
            QVERIFY(found);
            QCOMPARE(db.favoriteTracks().size(), 1);
            QCOMPARE(db.playlistTracks(playlistId).size(), 1);
            QCOMPARE(db.loadQueue().items[0].id, queueId);
            QCOMPARE(db.trackById(trackId).playCount, 1);
        }
    }

    void exclusionRestoreRequiresAvailableSourceAndFile() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString filePath = dir.filePath("song.flac");
        QVERIFY(write(filePath, "fixture"));
        Database db;
        QString error;
        QVERIFY2(db.open(dir.filePath("library.sqlite3"), &error), qPrintable(error));
        Track track;
        track.path = QFileInfo(filePath).canonicalFilePath();
        track.title = "Song";
        const auto source = db.reconcileSource(dir.path(), {track}, &error);
        QVERIFY2(source.id > 0, qPrintable(error));
        bool found = false;
        const qint64 id = db.trackByPath(track.path, &found).id;
        QVERIFY(found);
        QVERIFY(db.excludeTrack(id, &error));
        QVERIFY(QFile::remove(filePath));
        QVERIFY(!db.restoreExcludedTrack(id, &error));
        QVERIFY(!error.isEmpty());
        // The retained exclusion still protects the row when its source goes.
        QVERIFY(db.removeSource(source.id, &error));
        QCOMPARE(db.trackById(id, &found).id, id);
        QVERIFY(found);
        QVERIFY(write(filePath, "fixture"));
        QVERIFY(!db.restoreExcludedTrack(id, &error)); // No source membership.
        QVERIFY2(db.reconcileSource(dir.path(), {track}, &error).id > 0, qPrintable(error));
        QVERIFY2(db.restoreExcludedTrack(id, &error), qPrintable(error));
        QVERIFY(!db.restoreExcludedTrack(id, &error));
        // Once restored, existing orphan cleanup semantics apply.
        QVERIFY(db.reconcileSource(dir.path(), {}, &error).id > 0);
        db.trackById(id, &found);
        QVERIFY(!found);
    }

    void exclusionFiltersLibraryCandidatesBeforeGroupingAndLimits() {
        QTemporaryDir dir;
        Database db;
        QString error;
        QVERIFY2(db.open(dir.filePath("library.sqlite3"), &error), qPrintable(error));
        Track one, two, three;
        one.path = "/fixture/one"; one.title = "Duplicate"; one.artist = "Artist"; one.album = "Album";
        two = one; two.path = "/fixture/two";
        three = one; three.path = "/fixture/three"; three.title = "Other";
        QVERIFY(db.reconcileSource("/fixture", {one, two, three}, &error).id > 0);
        bool found = false;
        const qint64 hidden = db.trackByPath(one.path, &found).id;
        QVERIFY(found);
        QVERIFY(db.toggleFavorite(hidden, nullptr, &error));
        const auto playlist = db.createPlaylist("Saved", &error);
        QVERIFY(db.addToPlaylist(playlist.id, hidden, &error));
        QVERIFY(db.insertQueueItem(hidden, 0, &error) > 0);
        QVERIFY(db.excludeTrack(hidden, &error));
        QCOMPARE(db.trackCount(), 2);
        QCOMPARE(db.allTracks().size(), 2);
        QCOMPARE(db.filteredTracks({}, {}, "duplicates", "title", true).size(), 0);
        QCOMPARE(db.duplicateTracks().size(), 0);
        QCOMPARE(db.search("Duplicate").tracks.size(), 1);
        QCOMPARE(db.albumTracks("Album", "Artist").size(), 2);
        QCOMPARE(db.artistTracks("Artist").size(), 2);
        QCOMPARE(db.albums().first().trackCount, 2);
        QCOMPARE(db.search("Album").albums.first().trackCount, 2);
        QCOMPARE(db.favoriteTracks().first().id, hidden);
        QCOMPARE(db.playlistTracks(playlist.id).first().id, hidden);
        QCOMPARE(db.loadQueue().items.first().track.id, hidden);
        QCOMPARE(db.trackById(hidden, &found).id, hidden);
        QVERIFY(found);
    }

    void exclusionFiltersHomeShelvesGenresRecentAndPreservesMetrics() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString dbPath = dir.filePath("library.sqlite3");
        const QString fileA = dir.filePath("a.wav");
        const QString fileB = dir.filePath("b.wav");
        QVERIFY(write(fileA, "a"));
        QVERIFY(write(fileB, "b"));
        QString error;
        qint64 idA = 0;
        qint64 idB = 0;
        {
            Database db;
            QVERIFY2(db.open(dbPath, &error), qPrintable(error));
            Track a, b;
            a.path = QFileInfo(fileA).canonicalFilePath();
            a.title = "Track A";
            a.artist = "Artist A";
            a.album = "Album A";
            a.genre = "Ambient";
            b.path = QFileInfo(fileB).canonicalFilePath();
            b.title = "Track B";
            b.artist = "Artist B";
            b.album = "Album B";
            b.genre = "Jazz";
            const auto src = db.reconcileSource(dir.path(), {a, b}, &error);
            QVERIFY2(src.id > 0, qPrintable(error));
            QCOMPARE(src.trackCount, 2);

            idA = db.trackByPath(a.path).id;
            idB = db.trackByPath(b.path).id;
            QVERIFY(idA > 0 && idB > 0);

            qint64 histA = 0, histB = 0;
            QVERIFY(db.recordPlay(idB, &error, &histB));
            QVERIFY(db.saveListeningTime(histB, 30000, &error));
            QVERIFY(db.recordPlay(idA, &error, &histA));
            QVERIFY(db.saveListeningTime(histA, 90000, &error));
            QVERIFY(db.recordPlay(idA, &error)); // A has 2 plays, B has 1
            QVERIFY(db.toggleFavorite(idA, nullptr, &error));
            QVERIFY(db.toggleFavorite(idB, nullptr, &error));

            QVERIFY2(db.excludeTrack(idA, &error), qPrintable(error));
            QVERIFY(db.isTrackExcluded(idA));
            QVERIFY(!db.isTrackExcluded(idB));
            QCOMPARE(db.excludedTrackIds(), QSet<qint64>{idA});

            // Source track count reflects visible tracks.
            QCOMPARE(db.sources().first().trackCount, 1);
            QCOMPARE(db.sourceById(src.id).trackCount, 1);

            // Genres, recent, most played, recently added, and Home shelves filter BEFORE limit.
            const QVariantList genres = db.homeGenres(&error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(genres.size(), 1);
            QCOMPARE(genres.first().toMap().value("tag").toString(), QString("Jazz"));

            const auto recent1 = db.recentlyPlayedTracks(1, &error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(recent1.size(), 1);
            QCOMPARE(recent1.first().id, idB);

            const auto most1 = db.mostPlayedTracks(1);
            QCOMPARE(most1.size(), 1);
            QCOMPARE(most1.first().id, idB);

            const auto added1 = db.recentlyAddedTracks(1, &error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(added1.size(), 1);
            QCOMPARE(added1.first().id, idB);

            const auto addedToday = db.recentlyAddedTracksForPeriod("today", QDateTime::currentDateTime(), 1, &error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(addedToday.size(), 1);
            QCOMPARE(addedToday.first().id, idB);

            const auto homeFavs = db.homeRecommendationTracks("favorites", 1, &error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(homeFavs.size(), 1);
            QCOMPARE(homeFavs.first().id, idB);

            const auto homeRot = db.homeRecommendationTracks("rotation", 1, &error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(homeRot.size(), 1);
            QCOMPARE(homeRot.first().id, idB);

            const auto homeFavAlbums = db.homeRecommendationAlbums(true, 10, &error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(homeFavAlbums.size(), 1);
            QCOMPARE(homeFavAlbums.first().title, QString("Album B"));

            // Aggregate listening metrics and milestones retain the excluded track's history.
            const auto stats = db.listeningStats();
            QCOMPARE(stats.totalPlays, 3);
            QCOMPARE(stats.totalSeconds, 120);
            QCOMPARE(stats.uniqueTracks, 2);
            const auto milestones = db.listeningMilestones(&error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(milestones.value("starts").toInt(), 3);
            QCOMPARE(milestones.value("milliseconds").toLongLong(), 120000);

            // Excluded track listing reports accurate availability.
            const auto excluded = db.excludedTracks();
            QCOMPARE(excluded.size(), 1);
            QCOMPARE(excluded.first().track.id, idA);
            QVERIFY(excluded.first().restorable());
            QCOMPARE(excluded.first().availabilityStatus(), QString("available"));
        }
        // Reopen database (restart) and verify metrics + exclusion survive.
        {
            Database db;
            QVERIFY2(db.open(dbPath, &error), qPrintable(error));
            QVERIFY(db.isTrackExcluded(idA));
            QCOMPARE(db.listeningStats().totalPlays, 3);
            QCOMPARE(db.listeningStats().totalSeconds, 120);
            QCOMPARE(db.excludedTracks().size(), 1);
        }
    }

    void backendExclusionGuardsScansImportsPreservesPlaybackAndRefreshesAsyncHome() {
        QTemporaryDir dir;
        QTemporaryDir musicDir;
        QTemporaryDir secondDir;
        QVERIFY(dir.isValid() && musicDir.isValid() && secondDir.isValid());
        const QString pathA = musicDir.filePath("alpha.wav");
        const QString pathB = musicDir.filePath("beta.wav");
        QVERIFY(writeSineWav(pathA, 440.0, 15.0));
        QVERIFY(writeSineWav(pathB, 520.0, 15.0));
        QVERIFY(writeSineWav(secondDir.filePath("gamma.wav"), 660.0, 1.0));

        Backend backend(dir.path() + "/data", true /* fakeAudio */, false /* noMpris */,
                        new FakeFilePicker(musicDir.path()));
        backend.scanFolder(musicDir.path());
        QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 2, 5000);
        QTRY_VERIFY(!backend.exclusionsBusy());

        const qint64 idA = backend.database().trackByPath(QFileInfo(pathA).canonicalFilePath()).id;
        const qint64 idB = backend.database().trackByPath(QFileInfo(pathB).canonicalFilePath()).id;
        QVERIFY(idA > 0 && idB > 0);

        backend.toggleFavorite(idA);
        backend.createPlaylist("KeepMe");
        const qint64 playlistId = backend.playlistsModel()->playlists().first().id;
        backend.addToPlaylist(playlistId, idA);
        backend.selectPlaylist(playlistId);

        // Play track A so it is active in queue and playing.
        backend.playLibraryTrack(idA);
        QTRY_COMPARE(backend.playbackStatus(), QString("playing"));
        const qint64 activeQueueId = backend.currentQueueItemId();
        const int activeQueueCount = backend.queueModel()->rowCount();

        // Start a scan and verify hide is refused without cancelling the scan.
        backend.scanFolder(secondDir.path());
        if (backend.exclusionsBusy()) {
            QVERIFY(!backend.hideTrackFromLibrary(idA));
            QVERIFY(!backend.errorMessage().isEmpty());
            QVERIFY(!backend.isTrackHidden(idA));
        }
        QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 3, 5000);
        QTRY_VERIFY(!backend.exclusionsBusy());

        // Start an async Home refresh, then hide track A immediately: stale snapshot must not keep track A.
        backend.requestHomeRecommendations();
        QSignalSpy queueReset(backend.queueModel(), &QAbstractItemModel::modelReset);
        QVERIFY(backend.hideTrackFromLibrary(idA));
        QCOMPARE(queueReset.count(), 0);
        QCOMPARE(backend.currentTrackId(), idA);
        QCOMPARE(backend.currentQueueItemId(), activeQueueId);
        QCOMPARE(backend.queueModel()->rowCount(), activeQueueCount);
        QCOMPARE(backend.playbackStatus(), QString("playing"));

        // Library hides track A, while Favorites and Playlist retain it with hidden=true.
        QCOMPARE(backend.totalTrackCount(), 2);
        QCOMPARE(backend.tracksModel()->indexOfTrackId(idA), -1);
        QCOMPARE(backend.favoritesModel()->rowCount(), 1);
        QCOMPARE(backend.favoritesModel()->data(backend.favoritesModel()->index(0), TrackListModel::HiddenRole).toBool(), true);
        QCOMPARE(backend.playlistTracksModel()->rowCount(), 1);
        QCOMPARE(backend.playlistTracksModel()->data(backend.playlistTracksModel()->index(0), TrackListModel::HiddenRole).toBool(), true);
        QCOMPARE(backend.hiddenTrackCount(), 1);
        QCOMPARE(backend.hiddenTracks().first().toMap().value("status").toString(), QString("available"));

        // Async Home snapshot completes without track A.
        QTRY_COMPARE_WITH_TIMEOUT(backend.homeRecommendationsState(), QString("ready"), 5000);
        const QVariantMap home = backend.homeRecommendations();
        for (const QString &section : {QStringLiteral("recent"), QStringLiteral("added"), QStringLiteral("favorites"),
                                       QStringLiteral("discover"), QStringLiteral("dailyMix")}) {
            for (const QVariant &v : home.value(section).toList())
                QVERIFY(v.toMap().value("id").toLongLong() != idA);
        }

        // Removing the file prevents restore and marks it missing_file.
        backend.stopPlayback();
        QVERIFY(QFile::remove(pathA));
        backend.refreshHiddenTracks();
        QCOMPARE(backend.hiddenTracks().first().toMap().value("status").toString(), QString("missing_file"));
        QCOMPARE(backend.hiddenTracks().first().toMap().value("restorable").toBool(), false);
        QVERIFY(!backend.restoreHiddenTrack(idA));
        QVERIFY(!backend.errorMessage().isEmpty());
        QVERIFY(backend.isTrackHidden(idA));

        // Recreate file, wait for scan/watcher, rescan, and restore.
        QVERIFY(writeSineWav(pathA, 440.0, 15.0));
        backend.scanFolder(musicDir.path());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.exclusionsBusy(), 5000);
        QVERIFY(backend.restoreHiddenTrack(idA));
        QCOMPARE(backend.hiddenTrackCount(), 0);
        QCOMPARE(backend.totalTrackCount(), 3);
        QVERIFY(backend.tracksModel()->indexOfTrackId(idA) >= 0);
        QCOMPARE(backend.favoritesModel()->data(backend.favoritesModel()->index(0), TrackListModel::HiddenRole).toBool(), false);
        QCOMPARE(backend.playlistTracksModel()->data(backend.playlistTracksModel()->index(0), TrackListModel::HiddenRole).toBool(), false);
    }

    void exclusionUiDialogsIndicatorsAndKeyboardAccessibility() {
        QTemporaryDir dir;
        QTemporaryDir musicDir;
        QVERIFY(dir.isValid() && musicDir.isValid());
        const QString pathA = musicDir.filePath("one.wav");
        const QString pathB = musicDir.filePath("two.wav");
        QVERIFY(writeSineWav(pathA, 440.0, 1.0));
        QVERIFY(writeSineWav(pathB, 520.0, 1.0));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path() + "/data", true /* fakeAudio */, false /* noMpris */,
                        new FakeFilePicker(musicDir.path()));
        backend.completeOnboarding();
        backend.scanFolder(musicDir.path());
        QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 2, 5000);
        QTRY_VERIFY(!backend.exclusionsBusy());

        const qint64 idA = backend.database().trackByPath(QFileInfo(pathA).canonicalFilePath()).id;
        const qint64 idB = backend.database().trackByPath(QFileInfo(pathB).canonicalFilePath()).id;
        backend.toggleFavorite(idA);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Context menu shows bulk hide for multi-selection and single-track hide for 1 track.
        auto *menu = window->findChild<QObject *>("trackContextMenu");
        auto *hideItem = window->findChild<QObject *>("contextHideFromLibrary");
        auto *manageItem = window->findChild<QObject *>("contextManageHidden");
        QVERIFY(menu && hideItem && manageItem);
        const QVariantList bothIds{idA, idB};
        const QVariantList singleId{idA};
        QVERIFY(QMetaObject::invokeMethod(menu, "openForTracks",
                                          Q_ARG(QVariant, bothIds),
                                          Q_ARG(QVariant, idA), Q_ARG(QVariant, QString("one")),
                                          Q_ARG(QVariant, QString()), Q_ARG(QVariant, QString()),
                                          Q_ARG(QVariant, true), Q_ARG(QVariant, false), Q_ARG(QVariant, 0)));
        QVERIFY(hideItem->property("visible").toBool());
        QVERIFY(hideItem->property("text").toString().contains("2"));
        QVERIFY(!manageItem->property("visible").toBool());
        QMetaObject::invokeMethod(menu, "close");

        QVERIFY(QMetaObject::invokeMethod(menu, "openForTracks",
                                          Q_ARG(QVariant, singleId),
                                          Q_ARG(QVariant, idA), Q_ARG(QVariant, QString("one")),
                                          Q_ARG(QVariant, QString()), Q_ARG(QVariant, QString()),
                                          Q_ARG(QVariant, true), Q_ARG(QVariant, false), Q_ARG(QVariant, 0)));
        QVERIFY(hideItem->property("visible").toBool());
        QVERIFY(!manageItem->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(hideItem, "click"));

        auto *hideDialog = window->findChild<QObject *>("hideTrackDialog");
        QVERIFY(hideDialog);
        QTRY_VERIFY(hideDialog->property("opened").toBool());
        auto *fileNotice = item(window->contentItem(), "hideTrackFileNotice");
        auto *pathLimits = item(window->contentItem(), "hideTrackPathLimitsLabel");
        QVERIFY(fileNotice && fileNotice->property("text").toString().contains("not be modified"));
        QVERIFY(pathLimits && pathLimits->property("text").toString().contains("file path"));

        // Escape cancels without hiding.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!hideDialog->property("opened").toBool());
        QCOMPARE(backend.hiddenTrackCount(), 0);

        // Reopen and confirm hide.
        QVERIFY(QMetaObject::invokeMethod(hideDialog, "openForTrack", Q_ARG(QVariant, idA)));
        QTRY_VERIFY(hideDialog->property("opened").toBool());
        auto *confirmBtn = item(window->contentItem(), "hideTrackConfirmButton");
        QVERIFY(confirmBtn && confirmBtn->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(confirmBtn, "click"));
        QTRY_VERIFY(!hideDialog->property("opened").toBool());
        QCOMPARE(backend.hiddenTrackCount(), 1);
        QCOMPARE(backend.totalTrackCount(), 1);

        // Switch to Favorites view and verify unambiguous Hidden from library badge is visible.
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(3))));
        auto *favoritesList = item(window->contentItem(), "favoritesTrackList");
        QVERIFY(favoritesList);
        auto hasVisibleHiddenBadge = [&]() {
            auto *badge = item(favoritesList, "hiddenTrackBadge");
            return badge && badge->isVisible();
        };
        QTRY_VERIFY(hasVisibleHiddenBadge());

        // Verify All songs toolbar no longer has Library Management pills, then open Library management sidebar tab -> Hidden tracks.
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(0))));
        QVERIFY(!item(window->contentItem(), "hiddenTracksButton"));
        QVERIFY(!item(window->contentItem(), "manageLibraryButton"));
        QVERIFY(!item(window->contentItem(), "reviewDuplicatesButton"));
        QVERIFY(QMetaObject::invokeMethod(window, "openLibraryManagement", Q_ARG(QVariant, QVariant(2))));
        QTRY_VERIFY(item(window->contentItem(), "libraryManagementView") != nullptr);
        auto *hiddenTab = item(window->contentItem(), "libraryTabHiddenTracks");
        QVERIFY(hiddenTab && hiddenTab->isVisible());
        QVERIFY(hiddenTab->property("text").toString().contains("1"));
        QTRY_VERIFY(item(window->contentItem(), "hiddenRowAvailability") != nullptr);
        auto *availLabel = item(window->contentItem(), "hiddenRowAvailability");
        auto *restoreBtn = item(window->contentItem(), "hiddenTrackRestoreButton");
        QVERIFY(availLabel && restoreBtn);
        QCOMPARE(availLabel->property("text").toString(), QString("Available to restore"));
        QVERIFY(restoreBtn->isEnabled());
        auto *restoreAccessible = QAccessible::queryAccessibleInterface(restoreBtn);
        QVERIFY(restoreAccessible && restoreAccessible->text(QAccessible::Name).contains("Restore"));

        // Remove file and refresh: must clearly mark not playable and disable Restore.
        QVERIFY(QFile::remove(pathA));
        auto *refreshBtn = item(window->contentItem(), "hiddenTracksRefreshButton");
        QVERIFY(refreshBtn);
        QVERIFY(QMetaObject::invokeMethod(refreshBtn, "click"));
        QTRY_COMPARE(item(window->contentItem(), "hiddenRowAvailability")->property("text").toString(),
                     QString("File missing or unreadable — not playable"));
        QVERIFY(!item(window->contentItem(), "hiddenTrackRestoreButton")->isEnabled());

        // Recreate file, rescan, refresh, and restore via UI button.
        QVERIFY(writeSineWav(pathA, 440.0, 1.0));
        backend.scanFolder(musicDir.path());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.exclusionsBusy(), 5000);
        QVERIFY(QMetaObject::invokeMethod(refreshBtn, "click"));
        QTRY_VERIFY(item(window->contentItem(), "hiddenTrackRestoreButton")->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(item(window->contentItem(), "hiddenTrackRestoreButton"), "click"));
        QTRY_COMPARE(backend.hiddenTrackCount(), 0);
        QCOMPARE(backend.totalTrackCount(), 2);
        QTRY_VERIFY(item(window->contentItem(), "hiddenTracksEmptyLabel")->isVisible());
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(3))));
        QTRY_VERIFY(!hasVisibleHiddenBadge());

        // Verify Danish translations resolve cleanly.
        QVERIFY(write(dir.path() + "/language", "da\n"));
        Translator daTranslator(dir.path() + "/language");
        QCOMPARE(daTranslator.translate("HideTrackDialog", "Hide track from library", nullptr, -1),
                 QString("Skjul nummer fra biblioteket"));
        QCOMPARE(daTranslator.translate("HiddenTracksDialog", "Hidden tracks", nullptr, -1),
                 QString("Skjulte numre"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void libraryManagementHubAndBulkContextHide() {
        QTemporaryDir dir;
        QTemporaryDir musicDir;
        QVERIFY(dir.isValid() && musicDir.isValid());
        const QString p1 = musicDir.filePath("t1.wav");
        const QString p2 = musicDir.filePath("t2.wav");
        QVERIFY(writeSineWav(p1, 440.0, 1.0));
        QVERIFY(writeSineWav(p2, 520.0, 1.0));
        qint64 id1 = 0, id2 = 0;
        {
            Database seed;
            QString err;
            QVERIFY2(seed.open(dir.filePath("data/omelody.sqlite3"), &err), qPrintable(err));
            Track t1, t2;
            t1.path = QFileInfo(p1).canonicalFilePath(); t1.title = "One"; t1.artist = "Art";
            t2.path = QFileInfo(p2).canonicalFilePath(); t2.title = "Two"; t2.artist = "Art";
            QVERIFY2(seed.reconcileSource(musicDir.path(), {t1, t2}, &err).id > 0, qPrintable(err));
            id1 = seed.trackByPath(t1.path).id;
            id2 = seed.trackByPath(t2.path).id;
        }

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path() + "/data", true /* fakeAudio */, false /* noMpris */);
        backend.completeOnboarding();

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        // Open Library management dedicated sidebar tab and switch to Hidden tracks section.
        auto *navManage = item(window->contentItem(), "sidebarNav_6");
        QVERIFY(navManage && navManage->isVisible());
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(6))));
        QTRY_VERIFY(item(window->contentItem(), "libraryManagementView") != nullptr);
        auto *hiddenTabBtn = item(window->contentItem(), "libraryTabHiddenTracks");
        QVERIFY(hiddenTabBtn && hiddenTabBtn->isVisible());
        QVERIFY(QMetaObject::invokeMethod(hiddenTabBtn, "click"));
        QTRY_VERIFY(item(window->contentItem(), "libraryHiddenTracksPane")->isVisible());
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(0))));

        // Trigger bulk hide from TrackContextMenu and confirm hiding both tracks.
        auto *menu = window->findChild<QObject *>("trackContextMenu");
        auto *hideItem = window->findChild<QObject *>("contextHideFromLibrary");
        const QVariantList bothIds{id1, id2};
        QVERIFY(QMetaObject::invokeMethod(menu, "openForTracks",
                                          Q_ARG(QVariant, bothIds),
                                          Q_ARG(QVariant, id1), Q_ARG(QVariant, QString("One")),
                                          Q_ARG(QVariant, QString("Art")), Q_ARG(QVariant, QString()),
                                          Q_ARG(QVariant, false), Q_ARG(QVariant, false), Q_ARG(QVariant, 0)));
        QVERIFY(QMetaObject::invokeMethod(hideItem, "click"));
        auto *hideDialog = window->findChild<QObject *>("hideTrackDialog");
        QVERIFY(hideDialog);
        QTRY_VERIFY(hideDialog->property("opened").toBool());
        QVERIFY(hideDialog->property("isBulk").toBool());
        auto *confirmBtn = item(window->contentItem(), "hideTrackConfirmButton");
        QVERIFY(confirmBtn && confirmBtn->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(confirmBtn, "click"));
        QTRY_COMPARE(backend.hiddenTrackCount(), 2);
        QCOMPARE(backend.totalTrackCount(), 0);
        // Even with 0 visible tracks, normal views stay accessible because hiddenTrackCount > 0.
        QCOMPARE(window->property("effectivePage").toInt(), 2);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void safeDesktopTrashHandlesSuccessSymlinksMissingAndPartialFailures() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString xdgData = dir.filePath("xdg-data");
        const QString musicDir = dir.filePath("music");
        QVERIFY(QDir().mkpath(xdgData));
        QVERIFY(QDir().mkpath(musicDir));

        const QByteArray prevXdg = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", xdgData.toUtf8());
        auto restoreEnv = qScopeGuard([prevXdg] {
            if (prevXdg.isEmpty())
                qunsetenv("XDG_DATA_HOME");
            else
                qputenv("XDG_DATA_HOME", prevXdg);
        });

        const QString validPath = musicDir + "/valid.wav";
        const QString missingPath = musicDir + "/missing.wav";
        const QString targetPath = musicDir + "/real_target.wav";
        const QString linkPath = musicDir + "/link.wav";
        QVERIFY(writeSineWav(validPath, 440.0, 1.0));
        QVERIFY(writeSineWav(missingPath, 520.0, 1.0));
        QVERIFY(writeSineWav(targetPath, 660.0, 1.0));
        QVERIFY(QFile::link(targetPath, linkPath));

        qint64 idValid = 0, idMissing = 0, idLink = 0;
        {
            Database seed;
            QString err;
            QVERIFY2(seed.open(dir.filePath("data/omelody.sqlite3"), &err), qPrintable(err));
            Track tValid, tMissing, tLink;
            tValid.path = QFileInfo(validPath).canonicalFilePath(); tValid.title = "Valid";
            tMissing.path = QFileInfo(missingPath).canonicalFilePath(); tMissing.title = "Missing";
            tLink.path = linkPath; tLink.title = "Link";
            QVERIFY2(seed.reconcileSource(musicDir, {tValid, tMissing, tLink}, &err).id > 0, qPrintable(err));
            idValid = seed.trackByPath(tValid.path).id;
            idMissing = seed.trackByPath(tMissing.path).id;
            idLink = seed.trackByPath(tLink.path).id;
            QVERIFY(seed.toggleFavorite(idValid, nullptr, &err));
            qint64 histId = 0;
            QVERIFY(seed.recordPlay(idValid, &err, &histId));
            QVERIFY(seed.saveListeningTime(histId, 45000, &err));
        }

        // Remove missing.wav before requesting Trash so we exercise missing-file failure.
        QVERIFY(QFile::remove(missingPath));

        Backend backend(dir.filePath("data"), true /* fakeAudio */, false /* noMpris */);
        QCOMPARE(backend.totalTrackCount(), 3);

        // Partial failure: 1 valid moved to isolated Trash & hidden; missing + symlink refused & NOT hidden.
        const QVariantMap result = backend.removeTracksFromLibrary(QVariantList{idValid, idMissing, idLink}, true);
        QCOMPARE(result.value("ok").toBool(), false);
        QCOMPARE(result.value("succeededCount").toInt(), 1);
        QCOMPARE(result.value("failedCount").toInt(), 2);
        QCOMPARE(result.value("failures").toList().size(), 2);

        // Valid file was moved out of musicDir into isolated Trash, hidden, and retained favorites + history.
        QVERIFY(!QFileInfo::exists(validPath));
        QVERIFY(backend.isTrackHidden(idValid));
        QCOMPARE(backend.favoritesModel()->rowCount(), 1);
        QCOMPARE(backend.database().listeningStats().totalSeconds, 45);
        QCOMPARE(backend.hiddenTrackCount(), 1);
        QCOMPARE(backend.hiddenTracks().first().toMap().value("status").toString(), QString("missing_file"));

        // Missing and symlink tracks were NOT silently hidden, and symlink target is untouched!
        QVERIFY(!backend.isTrackHidden(idMissing));
        QVERIFY(!backend.isTrackHidden(idLink));
        QVERIFY(QFileInfo::exists(targetPath));
        QVERIFY(QFileInfo(linkPath).isSymLink());

        // Verify UI dialog defaults moveToTrash to false every time it opens and shows failures on error.
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        backend.completeOnboarding();
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto *hideDialog = window->findChild<QObject *>("hideTrackDialog");
        QVERIFY(hideDialog);
        QVERIFY(QMetaObject::invokeMethod(hideDialog, "openForTrack", Q_ARG(QVariant, idMissing)));
        QTRY_VERIFY(hideDialog->property("opened").toBool());
        auto *trashBox = item(window->contentItem(), "moveToTrashCheckBox");
        QVERIFY(trashBox && !trashBox->property("checked").toBool());
        trashBox->setProperty("checked", true);
        hideDialog->setProperty("moveToTrash", true);
        auto *confirmBtn = item(window->contentItem(), "hideTrackConfirmButton");
        QVERIFY(confirmBtn);
        QVERIFY(QMetaObject::invokeMethod(confirmBtn, "click"));
        // Dialog stays open and lists the failure because missing.wav could not be moved to Trash.
        QTRY_VERIFY(item(window->contentItem(), "hideTrackFailuresList")->isVisible());
        QVERIFY(hideDialog->property("opened").toBool());
        QVERIFY(!backend.isTrackHidden(idMissing));
        QMetaObject::invokeMethod(hideDialog, "close");

        // Reopening resets moveToTrash back to unchecked by default.
        QVERIFY(QMetaObject::invokeMethod(hideDialog, "openForTrack", Q_ARG(QVariant, idMissing)));
        QTRY_VERIFY(hideDialog->property("opened").toBool());
        QVERIFY(!hideDialog->property("moveToTrash").toBool());
        QVERIFY(!trashBox->property("checked").toBool());
        QMetaObject::invokeMethod(hideDialog, "close");

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void sidebarHoverStaysInsidePaneAtNarrowAndCollapsedWidths() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path() + "/data", true /* fakeAudio */, false /* noMpris */);
        backend.completeOnboarding();
        backend.setReducedMotion(true);

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto *sidebar = item(window->contentItem(), "librarySidebar");
        QVERIFY(sidebar);
        QVERIFY(sidebar->clip());

        for (bool collapsed : {false, true}) {
            window->setProperty("sidebarCollapsed", collapsed);
            for (int w : {500, 720, 860, 1000}) {
                window->resize(w, 640);
                QCoreApplication::processEvents();
                const qreal expectedWidth = collapsed ? 64.0 : (w < 880 ? 184.0 : 206.0);
                QTRY_COMPARE(sidebar->width(), expectedWidth);
                for (int idx : {5, 0, 1, 2, 3, 4, 6}) {
                    auto *nav = item(window->contentItem(), QString("sidebarNav_%1").arg(idx));
                    QVERIFY(nav);
                    const qreal rightEdge = nav->mapToItem(sidebar, QPointF(nav->width(), 0)).x();
                    QVERIFY2(nav->width() > 0 && rightEdge <= sidebar->width() + 0.5,
                             qPrintable(QString("collapsed=%1 w=%2 nav=%3 rightEdge=%4 sidebarW=%5")
                                            .arg(collapsed).arg(w).arg(idx).arg(rightEdge).arg(sidebar->width())));
                }
            }
        }
        QCoreApplication::removeTranslator(&translator);
    }

    void duplicateReviewVerifiesByteIdenticalDistinguishesDifferentAndBulkHidesSafely() {
        QTemporaryDir dir;
        QTemporaryDir musicDir;
        QVERIFY(dir.isValid() && musicDir.isValid());
        const QString copy1 = musicDir.filePath("same_a.wav");
        const QString copy2 = musicDir.filePath("same_b.wav");
        const QString copy3 = musicDir.filePath("same_diff.wav");
        const QString meta1 = musicDir.filePath("meta_a.wav");
        const QString meta2 = musicDir.filePath("meta_b.wav");
        QVERIFY(writeSineWav(copy1, 440.0, 1.0));
        QVERIFY(QFile::copy(copy1, copy2)); // exact byte-identical copy
        QVERIFY(writeSineWav(copy3, 660.0, 1.5)); // different size/content
        QVERIFY(writeSineWav(meta1, 330.0, 1.0));
        QVERIFY(writeSineWav(meta2, 330.0, 2.0));

        Backend backend(dir.path() + "/data", true /* fakeAudio */, false /* noMpris */);
        QString err;
        Track t1, t2, t3, m1, m2;
        t1.path = QFileInfo(copy1).canonicalFilePath(); t1.title = "Same Song"; t1.artist = "Artist"; t1.codec = "wav"; t1.bitrate = 705; t1.fileSize = QFileInfo(copy1).size();
        t2.path = QFileInfo(copy2).canonicalFilePath(); t2.title = "same song"; t2.artist = "artist"; t2.codec = "wav"; t2.bitrate = 705; t2.fileSize = QFileInfo(copy2).size();
        t3.path = QFileInfo(copy3).canonicalFilePath(); t3.title = "Same Song"; t3.artist = "Artist"; t3.codec = "mp3"; t3.bitrate = 128; t3.fileSize = QFileInfo(copy3).size();
        m1.path = QFileInfo(meta1).canonicalFilePath(); m1.title = "Meta Only"; m1.artist = "Band"; m1.codec = "mp3"; m1.bitrate = 320; m1.fileSize = QFileInfo(meta1).size();
        m2.path = QFileInfo(meta2).canonicalFilePath(); m2.title = "Meta Only"; m2.artist = "Band"; m2.codec = "mp3"; m2.bitrate = 192; m2.fileSize = QFileInfo(meta2).size();
        QVERIFY2(backend.database().reconcileSource(musicDir.path(), {t1, t2, t3, m1, m2}, &err).id > 0, qPrintable(err));
        backend.refreshHiddenTracks();

        const qint64 id1 = backend.database().trackByPath(t1.path).id;
        const qint64 id2 = backend.database().trackByPath(t2.path).id;
        const qint64 id3 = backend.database().trackByPath(t3.path).id;
        const qint64 idM1 = backend.database().trackByPath(m1.path).id;

        // Loading review never hashes automatically.
        backend.loadDuplicateReview();
        QTRY_COMPARE_WITH_TIMEOUT(backend.duplicateReviewState(), QString("ready"), 5000);
        QCOMPARE(backend.duplicateGroups().size(), 2);
        for (const QVariant &gv : backend.duplicateGroups()) {
            const QVariantMap g = gv.toMap();
            QCOMPARE(g.value("verificationState").toString(), QString("unverified"));
            if (g.value("title").toString() == "Meta Only") {
                QCOMPARE(g.value("suggestedKeepId").toLongLong(), idM1);
                QCOMPARE(g.value("suggestedReasonKey").toString(), QString("bitrate"));
            }
        }

        // Opt-in verification distinguishes byte-identical copies from different files.
        backend.verifyAllDuplicates();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.verifyingDuplicates(), 5000);
        bool sawPartial = false;
        bool sawDifferent = false;
        for (const QVariant &gv : backend.duplicateGroups()) {
            const QVariantMap g = gv.toMap();
            if (g.value("title").toString().toLower() == "same song") {
                QCOMPARE(g.value("verificationState").toString(), QString("partial_identical"));
                sawPartial = true;
                int identicalRows = 0;
                int differentRows = 0;
                for (const QVariant &tv : g.value("tracks").toList()) {
                    const QString st = tv.toMap().value("verificationStatus").toString();
                    if (st == "identical") ++identicalRows;
                    if (st == "different") ++differentRows;
                }
                QCOMPARE(identicalRows, 2);
                QCOMPARE(differentRows, 1);
            } else if (g.value("title").toString() == "Meta Only") {
                QCOMPARE(g.value("verificationState").toString(), QString("different"));
                sawDifferent = true;
            }
        }
        QVERIFY(sawPartial && sawDifferent);

        // Atomic bulk hide rejects invalid selections without partial writes.
        QVERIFY(!backend.hideTracksFromLibrary(QVariantList{id2, 999999}));
        QCOMPARE(backend.hiddenTrackCount(), 0);
        QVERIFY(!backend.hideTracksFromLibrary(QVariantList{id2, id2}));
        QCOMPARE(backend.hiddenTrackCount(), 0);

        // Bulk hide hides the two extra copies while leaving files untouched on disk.
        QVERIFY(backend.hideTracksFromLibrary(QVariantList{id2, id3}));
        QCOMPARE(backend.hiddenTrackCount(), 2);
        QCOMPARE(backend.duplicateReviewState(), QString("stale"));
        QVERIFY(QFileInfo::exists(copy2) && QFileInfo::exists(copy3));
        QVERIFY(!backend.isTrackHidden(id1));

        // Reloading duplicate review now shows only the remaining group.
        backend.loadDuplicateReview();
        QTRY_COMPARE_WITH_TIMEOUT(backend.duplicateReviewState(), QString("ready"), 5000);
        QCOMPARE(backend.duplicateGroups().size(), 1);
        QCOMPARE(backend.duplicateGroups().first().toMap().value("title").toString(), QString("Meta Only"));
    }

    void duplicateReviewDialogUiFlowAndKeepSelection() {
        QTemporaryDir dir;
        QTemporaryDir musicDir;
        QVERIFY(dir.isValid() && musicDir.isValid());
        const QString copy1 = musicDir.filePath("dup1.wav");
        const QString copy2 = musicDir.filePath("dup2.wav");
        QVERIFY(writeSineWav(copy1, 440.0, 1.0));
        QVERIFY(QFile::copy(copy1, copy2));

        {
            Database seed;
            QString err;
            QVERIFY2(seed.open(dir.filePath("data/omelody.sqlite3"), &err), qPrintable(err));
            Track t1, t2;
            t1.path = QFileInfo(copy1).canonicalFilePath(); t1.title = "Twin"; t1.artist = "Duo"; t1.codec = "wav"; t1.fileSize = QFileInfo(copy1).size();
            t2.path = QFileInfo(copy2).canonicalFilePath(); t2.title = "Twin"; t2.artist = "Duo"; t2.codec = "wav"; t2.fileSize = QFileInfo(copy2).size();
            QVERIFY2(seed.reconcileSource(musicDir.path(), {t1, t2}, &err).id > 0, qPrintable(err));
        }

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path() + "/data", true /* fakeAudio */, false /* noMpris */);
        backend.completeOnboarding();
        QCOMPARE(backend.totalTrackCount(), 2);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        // Open Library management sidebar tab -> Duplicate review section.
        QVERIFY(QMetaObject::invokeMethod(window, "openLibraryManagement", Q_ARG(QVariant, QVariant(1))));
        QTRY_VERIFY(item(window->contentItem(), "libraryManagementView") != nullptr);
        QTRY_COMPARE(backend.duplicateReviewState(), QString("ready"));

        // Verify files via button and confirm verified byte-identical label.
        auto *verifyBtn = item(window->contentItem(), "verifyAllDuplicatesButton");
        QVERIFY(verifyBtn && verifyBtn->isVisible());
        QVERIFY(QMetaObject::invokeMethod(verifyBtn, "click"));
        QTRY_VERIFY(!backend.verifyingDuplicates());
        QTRY_COMPARE(item(window->contentItem(), "duplicateGroupVerification")->property("text").toString(),
                     QString("Verified byte-identical (SHA-256)"));

        // Open hide confirmation and confirm hiding the other copy.
        auto *hideOthersBtn = item(window->contentItem(), "hideOthersButton");
        QVERIFY(hideOthersBtn && hideOthersBtn->isVisible());
        QVERIFY(QMetaObject::invokeMethod(hideOthersBtn, "click"));
        QTRY_VERIFY(item(window->contentItem(), "duplicateHideConfirmPane")->isVisible());
        auto *confirmBtn = item(window->contentItem(), "duplicateHideConfirmButton");
        QVERIFY(confirmBtn && confirmBtn->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(confirmBtn, "click"));
        QTRY_COMPARE(backend.hiddenTrackCount(), 1);
        QTRY_COMPARE(backend.duplicateReviewState(), QString("ready"));
        QCOMPARE(backend.duplicateGroups().size(), 0);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }


    void databasePersistsSourcesAlbumsPlaylistsAndStableQueueIds() {
        QTemporaryDir dir;
        Database db;
        QString err;
        QVERIFY2(db.open(dir.filePath("omelody.sqlite3"), &err), qPrintable(err));

        auto makeTrack = [](const QString &path, const QString &title, const QString &artist,
                            const QString &albumArtist, const QString &album, int disc, int num) {
            Track t;
            t.path = path;
            t.title = title;
            t.artist = artist;
            t.albumArtist = albumArtist;
            t.album = album;
            t.discNumber = disc;
            t.trackNumber = num;
            t.durationSeconds = 180;
            t.fileSize = 1024;
            t.modifiedAt = 123456;
            return t;
        };

        const Track t1 = makeTrack("/music/02.flac", "Second Track", "Aster feat. Guest", "Aster", "Dawn", 1, 2);
        const Track t2 = makeTrack("/music/01.flac", "First Track", "Aster", "Aster", "Dawn", 1, 1);
        const Track t3 = makeTrack("/music/03.flac", "Nightfall", "Beryl", "Beryl", "Dusk", 1, 1);

        const LibrarySource s1 = db.reconcileSource("/music/one", {t1, t2, t3}, &err);
        QVERIFY2(s1.id > 0, qPrintable(err));
        const LibrarySource s2 = db.reconcileSource("/music/two", {t3}, &err);
        QVERIFY2(s2.id > 0, qPrintable(err));

        // Album grouping uses album_artist (so feat. guest doesn't shatter the album)
        // and orders tracks by disc/track number.
        const QVector<Album> albums = db.albums();
        QCOMPARE(albums.size(), 2);
        const QVector<Track> dawnTracks = db.albumTracks("Dawn", "Aster");
        QCOMPARE(dawnTracks.size(), 2);
        QCOMPARE(dawnTracks[0].title, QString("First Track"));
        QCOMPARE(dawnTracks[1].title, QString("Second Track"));

        // Removing source 1 keeps shared track t3 owned by source 2, removes orphans t1 & t2.
        QVERIFY(db.removeSource(s1.id, &err));
        QCOMPARE(db.allTracks().size(), 1);
        QCOMPARE(db.allTracks()[0].title, QString("Nightfall"));

        // Re-add tracks for queue & playlist tests.
        db.reconcileSource("/music/one", {t1, t2, t3}, &err);
        const QVector<Track> all = db.allTracks();
        QCOMPARE(all.size(), 3);

        // Favorites & playlists
        bool liked = false;
        QVERIFY(db.toggleFavorite(all[0].id, &liked, &err));
        QVERIFY(liked);
        QCOMPARE(db.favoriteTracks().size(), 1);

        const Playlist pl = db.createPlaylist("Road Trip", &err);
        QVERIFY(pl.id > 0);
        QVERIFY(db.addToPlaylist(pl.id, all[0].id, &err));
        QVERIFY(db.addToPlaylist(pl.id, all[1].id, &err));
        QVERIFY(db.movePlaylistTrack(pl.id, all[1].id, 0, &err));
        const QVector<Track> plTracks = db.playlistTracks(pl.id);
        QCOMPARE(plTracks.size(), 2);
        QCOMPARE(plTracks[0].id, all[1].id);

        // Stable queue item IDs: saveSettings must NEVER regenerate queue_items IDs!
        QVector<QueueItem> queue = {{0, all[0]}, {0, all[1]}, {0, all[2]}};
        PlaybackSettings settings;
        settings.volume = 0.65;
        settings.shuffle = true;
        settings.repeatMode = QStringLiteral("all");
        QVERIFY(db.replaceQueue(queue, settings, &err));
        const qint64 id0 = queue[0].id;
        const qint64 id1 = queue[1].id;
        const qint64 id2 = queue[2].id;
        QVERIFY(id0 > 0 && id1 > 0 && id2 > 0);

        settings.currentQueueItemId = id1;
        settings.volume = 0.42;
        QVERIFY(db.saveSettings(settings, &err));

        const StoredQueue loaded = db.loadQueue();
        QCOMPARE(loaded.items.size(), 3);
        QCOMPARE(loaded.items[0].id, id0);
        QCOMPARE(loaded.items[1].id, id1);
        QCOMPARE(loaded.items[2].id, id2);
        QCOMPARE(loaded.settings.currentQueueItemId, id1);
        QCOMPARE(loaded.settings.volume, 0.42);

        // Move and remove preserve remaining item IDs.
        QVERIFY(db.moveQueueItem(id2, 0, &err));
        const StoredQueue moved = db.loadQueue();
        QCOMPARE(moved.items[0].id, id2);
        QCOMPARE(moved.items[1].id, id0);
        QVERIFY(db.removeQueueItem(id0, &err));
        const StoredQueue afterRemove = db.loadQueue();
        QCOMPARE(afterRemove.items.size(), 2);
        QCOMPARE(afterRemove.items[0].id, id2);
        QCOMPARE(afterRemove.items[1].id, id1);
    }

    void importDatesSurviveRescansAndOverlappingSources() {
        QTemporaryDir dir;
        const QString path = dir.filePath("library.sqlite3");
        Database db;
        QString err;
        QVERIFY2(db.open(path, &err), qPrintable(err));
        Track older;
        older.path = "/music/old.flac";
        older.title = "Old";
        Track newer;
        newer.path = "/music/new.flac";
        newer.title = "New";
        const auto source = db.reconcileSource("/music", {older, newer}, &err);
        QVERIFY2(source.id > 0, qPrintable(err));

        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        const auto closeSql = qScopeGuard([&] { sqlite3_close(sql); });
        // Deterministic historical imports, without sleeping for the wall clock.
        QCOMPARE(sqlite3_exec(sql,
            "UPDATE tracks SET added_at = CASE title WHEN 'Old' THEN 100 ELSE 200 END",
            nullptr, nullptr, nullptr), SQLITE_OK);
        const qint64 oldId = db.trackByPath(older.path).id;
        const qint64 newId = db.trackByPath(newer.path).id;

        older.title = "Updated title";
        QVERIFY(db.reconcileSource("/music", {older, newer}, &err).id > 0);
        const auto overlap = db.reconcileSource("/music/overlap", {older}, &err);
        QVERIFY(overlap.id > 0);
        auto recent = db.recentlyAddedTracks();
        QCOMPARE(recent.size(), 2);
        QCOMPARE(recent[0].id, newId);
        QCOMPARE(recent[1].id, oldId);
        QCOMPARE(recent[1].title, older.title);
        QCOMPARE(db.allTracks("added", true)[0].id, oldId);
        QCOMPARE(db.allTracks("added", false)[0].id, newId);

        sqlite3_stmt *stmt = nullptr;
        QCOMPARE(sqlite3_prepare_v2(sql, "SELECT added_at FROM tracks ORDER BY added_at",
                                   -1, &stmt, nullptr), SQLITE_OK);
        const auto finalize = qScopeGuard([&] { sqlite3_finalize(stmt); });
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(sqlite3_column_int64(stmt, 0), sqlite3_int64(100));
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(sqlite3_column_int64(stmt, 0), sqlite3_int64(200));
        QCOMPARE(sqlite3_step(stmt), SQLITE_DONE);

        // Removing one source preserves a shared track's original import date.
        QVERIFY(db.removeSource(source.id, &err));
        QCOMPARE(db.recentlyAddedTracks().size(), 1);
        QCOMPARE(db.recentlyAddedTracks()[0].id, oldId);
        // Once all memberships are removed the track is deleted. Reimport is
        // a new library addition, not a reconstruction of lost historical data.
        QVERIFY(db.removeSource(overlap.id, &err));
        QCOMPARE(db.trackCount(), 0);
        QVERIFY(db.reconcileSource("/music", {older}, &err).id > 0);
        QCOMPARE(sqlite3_reset(stmt), SQLITE_OK);
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QVERIFY(sqlite3_column_int64(stmt, 0) > 200);
        QCOMPARE(sqlite3_step(stmt), SQLITE_DONE);
        QCOMPARE(db.recentlyAddedTracks().size(), 1);
    }

    void recentAdditionPeriodsUseLocalCalendarBoundaries() {
        QTemporaryDir dir;
        const QString path = dir.filePath("periods.sqlite");
        Database db;
        QString error;
        QVERIFY(db.open(path, &error));
        QVector<Track> tracks;
        for (int i = 0; i < 8; ++i) {
            Track track;
            track.path = QString("/music/%1.flac").arg(i);
            track.title = QString::number(i);
            tracks.append(track);
        }
        QVERIFY(db.reconcileSource("/music", tracks, &error).id > 0);
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        const auto closeSql = qScopeGuard([&] { sqlite3_close(sql); });
        for (const QByteArray &zoneId : {QByteArray("Europe/Copenhagen"), QByteArray("America/New_York")}) {
            const QTimeZone zone(zoneId);
            QVERIFY(zone.isValid());
            // March 31 crosses a DST transition in Copenhagen; the supplied
            // zone, not the machine's zone, determines each midnight.
            const QDateTime now(QDate(2024, 3, 31), QTime(12, 0), zone);
            const qint64 today = QDate(2024, 3, 31).startOfDay(zone).toSecsSinceEpoch();
            const qint64 week = QDate(2024, 3, 25).startOfDay(zone).toSecsSinceEpoch();
            const qint64 month = QDate(2024, 3, 1).startOfDay(zone).toSecsSinceEpoch();
            const QList<qint64> dates{today, today - 1, week, week - 1, month, month - 1, now.toSecsSinceEpoch() + 1};
            for (int i = 0; i < dates.size(); ++i) {
                const QByteArray statement = QString("UPDATE tracks SET added_at=%1 WHERE title='%2'")
                                                 .arg(dates[i]).arg(i).toUtf8();
                QCOMPARE(sqlite3_exec(sql, statement.constData(), nullptr, nullptr, nullptr), SQLITE_OK);
            }
            QCOMPARE(sqlite3_exec(sql, "UPDATE tracks SET added_at=NULL WHERE title='7'", nullptr, nullptr, nullptr), SQLITE_OK);
            QCOMPARE(db.recentlyAddedTracksForPeriod("today", now, 100, &error).size(), 1);
            QVERIFY(error.isEmpty());
            QCOMPARE(db.recentlyAddedTracksForPeriod("week", now).size(), 3);
            QCOMPARE(db.recentlyAddedTracksForPeriod("month", now).size(), 5);
            QCOMPARE(db.recentlyAddedTracksForPeriod("all", now).size(), 7);
            QVERIFY(db.recentlyAddedTracksForPeriod("invalid", now, 100, &error).isEmpty());
            QVERIFY(!error.isEmpty());
        }
    }

    void legacyImportDatesRemainUnknownAfterMigration() {
        QTemporaryDir dir;
        const QString path = dir.filePath("library.sqlite3");
        QString err;
        Track legacy;
        legacy.path = "/music/legacy.flac";
        legacy.title = "Legacy";
        qint64 legacyId = 0;
        qint64 playlistId = 0;
        {
            Database db;
            QVERIFY2(db.open(path, &err), qPrintable(err));
            QVERIFY(db.reconcileSource("/music", {legacy}, &err).id > 0);
            legacyId = db.trackByPath(legacy.path).id;
            QVERIFY(db.toggleFavorite(legacyId, nullptr, &err));
            playlistId = db.createPlaylist("Keep me", &err).id;
            QVERIFY(db.addToPlaylist(playlistId, legacyId, &err));
        }
        // Reconstitute the previous schema, including a misleading last-scan
        // timestamp that the migration must not turn into an import date.
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        const auto closeSql = qScopeGuard([&] { sqlite3_close(sql); });
        QCOMPARE(sqlite3_exec(sql,
            "DROP INDEX idx_tracks_added_at;"
            "ALTER TABLE tracks DROP COLUMN added_at;"
            "ALTER TABLE play_history DROP COLUMN listened_ms;"
            "ALTER TABLE play_history DROP COLUMN outcome;"
            "DROP TABLE home_preferences;"
            "DROP INDEX idx_favorites_added_at;"
            "ALTER TABLE tracks DROP COLUMN album_artist_override;"
            "DELETE FROM schema_migrations WHERE version >= 11;"
            "UPDATE tracks SET indexed_at = 9999999999;",
            nullptr, nullptr, nullptr), SQLITE_OK);
        {
            Database db;
            QVERIFY2(db.open(path, &err), qPrintable(err));
            QCOMPARE(db.trackCount(), 1);
            QCOMPARE(db.favoriteTracks()[0].id, legacyId);
            QCOMPARE(db.playlistTracks(playlistId)[0].id, legacyId);
            QVERIFY(db.recentlyAddedTracks().isEmpty());
            QVERIFY(db.reconcileSource("/music", {legacy}, &err).id > 0);
            QVERIFY(db.recentlyAddedTracks().isEmpty());

            Track fresh;
            fresh.path = "/music/fresh.flac";
            fresh.title = "Fresh";
            QVERIFY(db.reconcileSource("/music", {legacy, fresh}, &err).id > 0);
            const auto recent = db.recentlyAddedTracks();
            QCOMPARE(recent.size(), 1);
            QCOMPARE(recent[0].title, fresh.title);
            // Unknown dates sort last in either direction.
            QCOMPARE(db.allTracks("added", true).last().id, legacyId);
            QCOMPARE(db.allTracks("added", false).last().id, legacyId);
        }
        Database reopened;
        QVERIFY2(reopened.open(path, &err), qPrintable(err));
        QCOMPARE(reopened.recentlyAddedTracks().size(), 1);
        QCOMPARE(reopened.favoriteTracks()[0].id, legacyId);
    }

    void favoritesOrderingIndexMigratesFromVersion14() {
        QTemporaryDir dir;
        const QString path = dir.filePath("favorites.sqlite3");
        QString error;
        qint64 id = 0;
        {
            Database db;
            QVERIFY2(db.open(path, &error), qPrintable(error));
            QCOMPARE(db.listeningMilestones(&error).value("starts").toLongLong(), 0);
            QCOMPARE(db.listeningMilestones(&error).value("milliseconds").toLongLong(), 0);
            QVERIFY(error.isEmpty());
            Track track;
            track.path = "/music/favorite.flac";
            track.title = "Favorite";
            QVERIFY(db.reconcileSource("/music", {track}, &error).id > 0);
            id = db.trackByPath(track.path).id;
            QVERIFY(db.toggleFavorite(id, nullptr, &error));
        }
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        const auto closeSql = qScopeGuard([&] { sqlite3_close(sql); });
        QCOMPARE(sqlite3_exec(sql, "DROP INDEX idx_favorites_added_at;"
                                  "ALTER TABLE tracks DROP COLUMN album_artist_override;"
                                  "DELETE FROM schema_migrations WHERE version >= 15;",
                              nullptr, nullptr, nullptr), SQLITE_OK);
        for (int i = 0; i < 2; ++i) {
            Database db;
            QVERIFY2(db.open(path, &error), qPrintable(error));
            QCOMPARE(db.homeRecommendationTracks("favorites").size(), 1);
            QCOMPARE(db.homeRecommendationTracks("favorites")[0].id, id);
        }
        sqlite3_stmt *stmt = nullptr;
        QCOMPARE(sqlite3_prepare_v2(sql, "SELECT name, desc FROM pragma_index_xinfo('idx_favorites_added_at') "
                                        "WHERE key = 1 ORDER BY seqno", -1, &stmt, nullptr), SQLITE_OK);
        const auto finalize = qScopeGuard([&] { sqlite3_finalize(stmt); });
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0))), QString("added_at"));
        QCOMPARE(sqlite3_column_int(stmt, 1), 1);
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0))), QString("track_id"));
        QCOMPARE(sqlite3_column_int(stmt, 1), 1);
        QCOMPARE(sqlite3_step(stmt), SQLITE_DONE);
    }

    // --- GStreamer Playback & Logarithmic FFT ---

    void audioEngineLogSpectrumSeparatesLowAndHighFrequencies() {
        constexpr int N = 1024;
        std::array<float, N> lowTone{};
        std::array<float, N> highTone{};
        for (int i = 0; i < N; ++i) {
            lowTone[i] = static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * 220.0 * i / 44100.0));
            highTone[i] = static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * 6000.0 * i / 44100.0));
        }

        std::array<float, AudioAnalysisFrame::kSpectrumBands> lowSpec{};
        std::array<float, AudioAnalysisFrame::kSpectrumBands> highSpec{};
        AudioEngine::computeLogSpectrum(lowTone.data(), N, 44100, lowSpec);
        AudioEngine::computeLogSpectrum(highTone.data(), N, 44100, highSpec);

        const int lowPeak = static_cast<int>(
            std::distance(lowSpec.begin(), std::max_element(lowSpec.begin(), lowSpec.end())));
        const int highPeak = static_cast<int>(
            std::distance(highSpec.begin(), std::max_element(highSpec.begin(), highSpec.end())));

        QVERIFY2(lowPeak >= 15 && lowPeak <= 25, qPrintable(QString("lowPeak=%1").arg(lowPeak)));
        QVERIFY2(highPeak >= 50 && highPeak <= 58, qPrintable(QString("highPeak=%1").arg(highPeak)));
        QVERIFY(lowSpec[static_cast<size_t>(lowPeak)] > 0.7f);
        QVERIFY(highSpec[static_cast<size_t>(highPeak)] > 0.7f);
    }

    void audioEnginePlaysRealWavAndStreamsPcmToAnalyzer() {
        QTemporaryDir dir;
        const QString wav = dir.filePath("tone.wav");
        QVERIFY(writeSineWav(wav, 440.0, 1.5));

        AudioEngine engine(true /* useFakeSink */);
        engine.setAnalysisEnabled(true);

        QString err;
        QVERIFY2(engine.playFile(wav, 1, 0.0, false, &err), qPrintable(err));
        QCOMPARE(engine.status(), AudioEngine::Status::Playing);

        bool gotSignal = false;
        QTRY_VERIFY_WITH_TIMEOUT((gotSignal = engine.sampleAnalysis().active), 3000);
        QVERIFY(gotSignal);

        QVERIFY(engine.pause(&err));
        QCOMPARE(engine.status(), AudioEngine::Status::Paused);
        QVERIFY(engine.resume(&err));
        QCOMPARE(engine.status(), AudioEngine::Status::Playing);
        engine.stop();
        QCOMPARE(engine.status(), AudioEngine::Status::Stopped);
    }

    void listeningProgressRejectsSeeksStallsAndPausedIntervals() {
        ListeningProgress progress;
        QCOMPARE(progress.sample(0, 0), qint64(0));
        QCOMPARE(progress.sample(250, 250), qint64(250));
        QCOMPARE(progress.sample(250, 500), qint64(0)); // stalled pipeline
        QCOMPARE(progress.sample(500, 750), qint64(250));
        QCOMPARE(progress.sample(20000, 1000), qint64(0)); // unannounced jump
        QCOMPARE(progress.sample(20250, 1250), qint64(250));
        QCOMPARE(progress.sample(100, 1500), qint64(0)); // backwards seek
        progress.reset(); // pause, buffering, explicit seek or track transition
        QCOMPARE(progress.sample(100, 10000), qint64(0));
        QCOMPARE(progress.sample(350, 10250), qint64(250));
        // Position jitter cannot credit more than elapsed monotonic time.
        QCOMPARE(progress.sample(650, 10500), qint64(250));
        progress.reset();
        QCOMPARE(progress.sample(9000, 11000), qint64(0)); // restored position
        QCOMPARE(progress.sample(9250, 11250), qint64(250));
    }

    void measuredHistoryCheckpointsAndLegacyMigration() {
        QTemporaryDir dir;
        const QString path = dir.filePath("history.sqlite3");
        QString error;
        qint64 trackId = 0;
        {
            Database db;
            QVERIFY2(db.open(path, &error), qPrintable(error));
            Track track;
            track.path = "/music/history.wav";
            track.title = "History";
            track.artist = "Artist";
            track.album = "Album";
            track.durationSeconds = 600;
            QVERIFY(db.reconcileSource("/music", {track}, &error).id > 0);
            trackId = db.allTracks()[0].id;
            QVERIFY(db.recordPlay(trackId, &error));
        }
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        const auto closeSql = qScopeGuard([&] { sqlite3_close(sql); });
        // A real v11 schema has no measurement column.
        QCOMPARE(sqlite3_exec(sql,
            "ALTER TABLE play_history DROP COLUMN listened_ms;"
            "ALTER TABLE play_history DROP COLUMN outcome;"
            "DROP TABLE home_preferences;"
            "DROP INDEX idx_favorites_added_at;"
            "ALTER TABLE tracks DROP COLUMN album_artist_override;"
            "DELETE FROM schema_migrations WHERE version >= 12;",
            nullptr, nullptr, nullptr), SQLITE_OK);
        qint64 measuredId = 0;
        {
            Database db;
            QVERIFY2(db.open(path, &error), qPrintable(error));
            QCOMPARE(db.listeningStats().unmeasuredPlays, 1);
            QCOMPARE(db.listeningStats().totalSeconds, qint64(0));
            QCOMPARE(db.listeningMilestones(&error).value("starts").toLongLong(), 1);
            QCOMPARE(db.listeningMilestones(&error).value("milliseconds").toLongLong(), 0);
            QVERIFY(db.recordPlay(trackId, &error, &measuredId));
            QVERIFY(measuredId > 0);
            QVERIFY(db.saveListeningTime(measuredId, 12500, &error));
            QVERIFY(db.saveListeningTime(measuredId, 12500, &error)); // retry
            QVERIFY(db.saveListeningTime(measuredId, 1000, &error)); // stale checkpoint
            QVERIFY(!db.saveListeningTime(measuredId, -1, &error));
            QVERIFY(!db.saveListeningTime(measuredId - 1, 1000, &error)); // legacy stays unknown
            const auto stats = db.listeningStats();
            QCOMPARE(db.listeningMilestones(&error).value("starts").toLongLong(), 2);
            QCOMPARE(db.listeningMilestones(&error).value("milliseconds").toLongLong(), 12500);
            QCOMPARE(stats.totalPlays, 2);
            QCOMPARE(stats.unmeasuredPlays, 1);
            QCOMPARE(stats.totalSeconds, qint64(12));
            QCOMPARE(stats.topTracks[0].seconds, qint64(12));
            QCOMPARE(stats.topArtists[0].seconds, qint64(12));
            QCOMPARE(stats.topAlbums[0].seconds, qint64(12));
            QCOMPARE(stats.dailyActivity.last().seconds, qint64(12));
        }
        Database reopened;
        QVERIFY2(reopened.open(path, &error), qPrintable(error));
        QCOMPARE(reopened.listeningStats().totalSeconds, qint64(12));
        QCOMPARE(reopened.listeningStats().unmeasuredPlays, 1);
        QCOMPARE(reopened.trackById(trackId).playCount, 2);
        QVERIFY(reopened.saveListeningTime(measuredId, 15500, &error));
        QCOMPARE(reopened.listeningStats(7).totalSeconds, qint64(15));
    }

    void milestoneSnapshotKeepsCheckpointBaselineAndRespectsDeletion() {
        QTemporaryDir dir;
        const QString path = dir.filePath("milestones.sqlite");
        QString error;
        Database writer;
        QVERIFY2(writer.open(path, &error), qPrintable(error));
        Track track;
        track.path = "/music/snapshot.wav";
        track.title = "Snapshot";
        QVERIFY(writer.reconcileSource("/music", {track}, &error).id > 0);
        const qint64 trackId = writer.allTracks().first().id;
        qint64 historyId = 0;
        QVERIFY(writer.recordPlay(trackId, &error, &historyId));
        QVERIFY(writer.saveListeningTime(historyId, 10000, &error));
        {
            Database reader;
            QVERIFY2(reader.openReadOnly(path, &error), qPrintable(error));
            QVERIFY2(reader.beginReadSnapshot(&error), qPrintable(error));
            const auto snapshot = reader.listeningMilestones(&error, historyId);
            QCOMPARE(snapshot.value("milliseconds").toLongLong(), 10000);
            QCOMPARE(snapshot.value("_checkpoint").toLongLong(), 10000);
            QVERIFY(writer.saveListeningTime(historyId, 15000, &error));
            QVERIFY(writer.saveListeningTime(historyId, 20000, &error));
            const auto stillSnapshot = reader.listeningMilestones(&error, historyId);
            QCOMPARE(stillSnapshot, snapshot);
            QCOMPARE(snapshot.value("milliseconds").toLongLong() + 20000
                         - snapshot.value("_checkpoint").toLongLong(), 20000);
        }
        QCOMPARE(writer.listeningMilestones(&error, historyId).value("_checkpoint").toLongLong(), 20000);
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        QCOMPARE(sqlite3_exec(sql, "PRAGMA foreign_keys=ON; DELETE FROM tracks", nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(sql);
        const auto retained = writer.listeningMilestones(&error);
        QCOMPARE(retained.value("starts").toLongLong(), 0);
        QCOMPARE(retained.value("milliseconds").toLongLong(), 0);
    }

    void milestoneRefreshUsesTotalAcrossTracks() {
        QTemporaryDir dataDir;
        QTemporaryDir musicDir;
        QVERIFY(writeSineWav(musicDir.filePath("a.wav"), 330.0, 20.0));
        Backend backend(dataDir.path(), true, false, new FakeFilePicker({}));
        QVariantMap prefs = backend.homePreferences();
        QVariantList prefsSections = prefs["sections"].toList();
        for (QVariant &entry : prefsSections) {
            QVariantMap section = entry.toMap();
            if (section["id"] == "milestones") section["visible"] = true;
            entry = section;
        }
        prefs["sections"] = prefsSections;
        QVERIFY(backend.setHomePreferences(prefs));
        backend.scanFolder(musicDir.path());
        QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 1, 5000);
        const qint64 track = backend.tracksModel()->trackIdAt(0);
        qint64 previous = 0;
        QString error;
        QVERIFY(backend.database().recordPlay(track, &error, &previous));
        QVERIFY(backend.database().saveListeningTime(previous, 59000, &error));
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(backend.homeRecommendations().value("milestones").toMap().value("milliseconds").toLongLong(), 59000);
        connect(&backend, &Backend::homeHistoryChanged, &backend, &Backend::requestHomeRecommendations);
        backend.playLibraryTrack(track);
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QSignalSpy changed(&backend, &Backend::homeRecommendationsChanged);
        QSignalSpy stateChanged(&backend, &Backend::homeRecommendationsStateChanged);
        QSignalSpy historyChanged(&backend, &Backend::homeHistoryChanged);
        QTRY_VERIFY_WITH_TIMEOUT(backend.homeRecommendations().value("milestones").toMap().value("milliseconds").toLongLong() >= 60000, 8000);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(stateChanged.size(), 0);
        QCOMPARE(historyChanged.size(), 0);
        const qint64 firstCheckpoint = backend.homeRecommendations().value("milestones").toMap().value("milliseconds").toLongLong();
        QTRY_VERIFY_WITH_TIMEOUT(backend.homeRecommendations().value("milestones").toMap().value("milliseconds").toLongLong() > firstCheckpoint, 8000);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(stateChanged.size(), 0);
        QCOMPARE(historyChanged.size(), 0);
        QVERIFY(backend.database().listeningStats().totalSeconds < 80);
    }

    void backendMeasuresPlaybackWithoutCreditingPausesSeeksOrRestart() {
        QTemporaryDir dataDir;
        QTemporaryDir musicDir;
        QVERIFY(writeSineWav(musicDir.filePath("a.wav"), 330.0, 20.0));
        QVERIFY(writeSineWav(musicDir.filePath("b.wav"), 440.0, 20.0));
        qint64 savedSeconds = 0;
        qint64 firstId = 0;
        {
            Backend backend(dataDir.path(), true, false, new FakeFilePicker({}));
            backend.scanFolder(musicDir.path());
            QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 2, 5000);
            backend.setGapless(false);
            firstId = backend.tracksModel()->trackIdAt(0);
            backend.playLibraryTrack(firstId);
            auto measuredSeconds = [&] {
                backend.loadListeningStats("all");
                return backend.statsData().value("totalSeconds").toLongLong();
            };
            // Query the database directly: this must persist through the
            // periodic checkpoint, without opening Stats or pausing first.
            QTRY_VERIFY_WITH_TIMEOUT(backend.database().listeningStats().totalSeconds >= 1, 6500);
            backend.pausePlayback();
            const qint64 paused = measuredSeconds();
            QTest::qWait(400);
            QCOMPARE(measuredSeconds(), paused);
            backend.seekPlayback(10.0);
            QCOMPARE(measuredSeconds(), paused);
            backend.resumePlayback();
            QTRY_VERIFY_WITH_TIMEOUT(measuredSeconds() > paused, 5000);
            backend.seekPlayback(2.0);
            const qint64 beforeForwardSeek = measuredSeconds();
            backend.seekPlayback(15.0);
            QCOMPARE(measuredSeconds(), beforeForwardSeek);
            backend.nextTrack();
            QVERIFY(backend.currentTrackId() != firstId);
            const qint64 beforeSecond = measuredSeconds();
            QTRY_VERIFY_WITH_TIMEOUT(measuredSeconds() > beforeSecond, 5000);
            savedSeconds = measuredSeconds();
            QVERIFY(savedSeconds < 15); // seeks / full durations aren't credited
            // Destructor checkpoints active playback without an explicit stop.
        }
        Backend reopened(dataDir.path(), true, false, new FakeFilePicker({}));
        QCOMPARE(reopened.database().listeningStats().totalSeconds, savedSeconds);
        QTest::qWait(400);
        QCOMPARE(reopened.database().listeningStats().totalSeconds, savedSeconds);
        reopened.resumePlayback();
        QTRY_VERIFY_WITH_TIMEOUT(reopened.positionSeconds() > 0.5, 5000);
        reopened.stopPlayback();
        const auto stats = reopened.database().listeningStats();
        QVERIFY(stats.totalSeconds >= savedSeconds);
        QVERIFY(stats.totalSeconds < savedSeconds + 5);
        QCOMPARE(stats.totalPlays, 3);
        QCOMPARE(stats.unmeasuredPlays, 0);
    }

    void homeRecommendationsUseLocalHistoryAndFavorites() {
        QTemporaryDir dir;
        const QString path = dir.filePath("omelody.sqlite3");
        Database db;
        QString error;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        Track track;
        track.path = "/music/example.flac";
        track.title = "Example";
        QVERIFY(db.reconcileSource("/music", {track}, &error).id > 0);
        const qint64 id = db.trackByPath(track.path).id;
        QVERIFY(db.toggleFavorite(id, nullptr, &error));
        QCOMPARE(db.homeRecommendationTracks("favorites").size(), 1);
        QVERIFY(db.homeRecommendationTracks("forgotten").isEmpty()); // never played is unknown
        QVERIFY(db.recordPlay(id, &error));
        QCOMPARE(db.homeRecommendationTracks("rotation").size(), 1);
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        const auto closeSql = qScopeGuard([&] { sqlite3_close(sql); });
        QCOMPARE(sqlite3_exec(sql, "UPDATE tracks SET last_played_at = unixepoch() - 40 * 86400",
                              nullptr, nullptr, nullptr), SQLITE_OK);
        const auto forgotten = db.homeRecommendationTracks("forgotten");
        QCOMPARE(forgotten.size(), 1);
        QCOMPARE(forgotten[0].id, id);
        QVERIFY(db.homeRecommendationTracks("unsupported").isEmpty());
    }

    void homeAlbumRecommendationsRespectAlbumGroups() {
        QTemporaryDir dir;
        Database db;
        QString error;
        QVERIFY(db.open(dir.filePath("albums.sqlite"), &error));
        QVector<Track> tracks;
        const auto add = [&](const QString &path, const QString &album, const QString &artist, const QString &albumArtist) {
            Track t;
            t.path = path; t.title = path; t.album = album; t.artist = artist; t.albumArtist = albumArtist;
            tracks.append(t);
        };
        add("/music/1", "Mixed", "Singer", "Band");
        add("/music/2", "Mixed", "Other", "Band");
        add("/music/3", "Fresh", "Band", "");
        add("/music/4", "Fresh", "Band", "");
        add("/music/5", "fresh", "Band", "");
        add("/music/6", "", "Band", "");
        add("/music/7", "Unknown album", "Band", "");
        add("/music/8", "No artist", "", "");
        QVERIFY(db.reconcileSource("/music", tracks, &error).id > 0);
        QVERIFY(db.recordPlay(db.trackByPath("/music/1").id, &error));
        QVERIFY(db.toggleFavorite(db.trackByPath("/music/2").id, nullptr, &error));
        QVERIFY(db.toggleFavorite(db.trackByPath("/music/3").id, nullptr, &error));
        const auto unplayed = db.homeRecommendationAlbums(false, 24, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(unplayed.size(), 2);
        QCOMPARE(unplayed[0].title, QString("Fresh"));
        QCOMPARE(unplayed[0].trackCount, 2);
        QCOMPARE(unplayed[1].title, QString("fresh"));
        const auto favorites = db.homeRecommendationAlbums(true, 24, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(favorites.size(), 2);
        QCOMPARE(favorites[0].title, QString("Fresh"));
        QCOMPARE(favorites[1].title, QString("Mixed"));
        QCOMPARE(favorites[1].artist, QString("Band"));
        QCOMPARE(db.albumTracks(favorites[1].title, favorites[1].artist).size(), 2);
        QCOMPARE(db.homeRecommendationAlbums(true, 1, &error).size(), 1);
        Database closed;
        QVERIFY(closed.homeRecommendationAlbums(false, 1, &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void suggestedAlbumsUseExactAlbumArtistAndExcludeOtherShelves() {
        QTemporaryDir dir;
        Database db;
        QString error;
        QVERIFY(db.open(dir.filePath("suggestions.sqlite"), &error));
        QVector<Track> tracks;
        const auto add = [&](const char *album, const char *artist, const char *albumArtist) {
            Track t;
            t.path = QString("/music/%1").arg(tracks.size());
            t.title = t.path; t.album = album; t.artist = artist; t.albumArtist = albumArtist;
            tracks.append(t);
        };
        add("Seed", "Singer", "Band");
        add("Candidate", "Other", "Band");
        add("Candidate", "Singer", "Band");
        add("Unplayed", "Band", "");
        add("Wrong case", "band", "");
        add("Unknown album", "Band", "");
        add("Compilation seed", "Singer", "Various Artists");
        add("Compilation candidate", "Someone", "Various Artists");
        QVERIFY(db.reconcileSource("/music", tracks, &error).id > 0);
        for (int i : {1, 2, 4, 5, 7})
            QVERIFY(db.recordPlay(db.trackByPath(QString("/music/%1").arg(i)).id, &error));
        QVERIFY(db.homeRecommendationAlbums(false, 24, &error, true).isEmpty());
        QVERIFY(db.toggleFavorite(db.trackByPath("/music/0").id, nullptr, &error));
        auto albums = db.homeRecommendationAlbums(false, 24, &error, true);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(albums.size(), 1);
        QCOMPARE(albums[0].title, QString("Candidate"));
        QCOMPARE(albums[0].artist, QString("Band"));
        QCOMPARE(db.albumTracks(albums[0].title, albums[0].artist).size(), 2);
        QVERIFY(db.toggleFavorite(db.trackByPath("/music/6").id, nullptr, &error));
        albums = db.homeRecommendationAlbums(false, 1, &error, true);
        QCOMPARE(albums.size(), 1);
        QCOMPARE(albums[0].title, QString("Candidate"));
        QCOMPARE(db.homeRecommendationAlbums(false, 24, &error, true).size(), 2);
        QVERIFY(db.toggleFavorite(db.trackByPath("/music/2").id, nullptr, &error));
        albums = db.homeRecommendationAlbums(false, 24, &error, true);
        QCOMPARE(albums.size(), 1);
        QCOMPARE(albums[0].title, QString("Compilation candidate"));
    }

    void homeGenreGroupsAndBrowseAreReadOnly() {
        QTemporaryDir dir;
        QString error;
        {
            Database db;
            QVERIFY(db.open(dir.filePath("omelody.sqlite3"), &error));
            QVector<Track> tracks;
            for (const auto &genre : {QString("Rock/Pop"), QString("Rock/Pop"), QString("Rock"), QString(""), QString("R&B; Soul")}) {
                Track t;
                t.path = QString("/music/%1").arg(tracks.size());
                t.title = t.path;
                t.genre = genre;
                tracks.append(t);
            }
            QVERIFY(db.reconcileSource("/music", tracks, &error).id > 0);
            const auto genres = db.homeGenres(&error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(genres.size(), 3);
            QCOMPARE(genres[0].toMap().value("tag").toString(), QString("Rock/Pop"));
            QCOMPARE(genres[0].toMap().value("count").toInt(), 2);
            Database closed;
            QVERIFY(closed.homeGenres(&error).isEmpty());
            QVERIFY(!error.isEmpty());
        }
        Backend backend(dir.path(), true, false, new FakeFilePicker({}));
        const int queueCount = backend.queueModel()->rowCount();
        const auto currentId = backend.currentTrackId();
        backend.requestHomeRecommendations();
        QTRY_COMPARE_WITH_TIMEOUT(backend.homeRecommendationsState(), QString("ready"), 5000);
        backend.setGenreFilter("Rock/Pop");
        QCOMPARE(backend.tracksModel()->rowCount(), 2);
        QCOMPARE(backend.queueModel()->rowCount(), queueCount);
        QCOMPARE(backend.currentTrackId(), currentId);
        backend.setGenreFilter("Rock");
        QCOMPARE(backend.tracksModel()->rowCount(), 1);
        backend.setGenreFilter("");
        QCOMPARE(backend.tracksModel()->rowCount(), 5);
        QCOMPARE(backend.queueModel()->rowCount(), queueCount);
    }

    void genreSmartFiltersPrecedeLimitsAndSearchClearsFilter() {
        QTemporaryDir dir;
        const QString path = dir.filePath("omelody.sqlite3");
        QString error;
        {
            Database db;
            QVERIFY(db.open(path, &error));
            QVector<Track> tracks;
            for (int i = 0; i < 125; ++i) {
                Track t;
                t.path = QString("/music/%1").arg(i);
                t.title = QString("Song %1").arg(i);
                t.genre = i < 5 ? "Rare 'genre/one" : "Common";
                tracks.append(t);
            }
            QVERIFY(db.reconcileSource("/music", tracks, &error).id > 0);
        }
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        QCOMPARE(sqlite3_exec(sql, "UPDATE tracks SET last_played_at=id, play_count=id, added_at=id",
                              nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(sql);
        Backend backend(dir.path(), true, false, new FakeFilePicker({}));
        QSignalSpy resets(backend.tracksModel(), &QAbstractItemModel::modelReset);
        QSignalSpy queueResets(backend.queueModel(), &QAbstractItemModel::modelReset);
        const int queueCount = backend.queueModel()->rowCount();
        const auto currentId = backend.currentTrackId();
        backend.browseGenre("Rare 'genre/one");
        QCOMPARE(resets.count(), 1);
        for (const QString filter : {"recent", "most_played", "added"}) {
            backend.setSmartFilter(filter);
            QCOMPARE(backend.tracksModel()->rowCount(), 5);
        }
        backend.setSearchQuery("Song");
        QVERIFY(backend.genreFilter().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(backend.searchTracksModel()->rowCount() > 5, 5000);
        backend.clearSearch();
        backend.browseGenre("Rare 'genre/one");
        backend.browseGenre("");
        QCOMPARE(backend.smartFilter(), QString("all"));
        QVERIFY(backend.genreFilter().isEmpty());
        QCOMPARE(backend.tracksModel()->rowCount(), 125);
        QCOMPARE(backend.queueModel()->rowCount(), queueCount);
        QCOMPARE(backend.currentTrackId(), currentId);
        QCOMPARE(queueResets.count(), 0);
    }

    void sourceAndGenreSmartFiltersPrecedeLimits() {
        QTemporaryDir dir;
        const QString path = dir.filePath("omelody.sqlite3");
        const QString root = QStringLiteral("/music%_");
        QString error;
        qint64 sourceId = 0;
        {
            Database db;
            QVERIFY(db.open(path, &error));
            QVector<Track> inside;
            for (int i = 0; i < 4; ++i) {
                Track t;
                t.path = root + QString("/%1").arg(i);
                t.title = t.path;
                t.genre = "Rock";
                inside.append(t);
            }
            sourceId = db.reconcileSource(root, inside, &error).id;
            QVERIFY(sourceId > 0);
            // This nested track belongs only to the nested source, but the
            // existing folder view includes all tracks below the chosen path.
            Track nested;
            nested.path = root + "/nested/one";
            nested.title = nested.path;
            nested.genre = "Rock";
            QVERIFY(db.reconcileSource(root + "/nested", {nested}, &error).id > 0);
            QVector<Track> outside;
            for (int i = 0; i < 125; ++i) {
                Track t;
                t.path = root + QString("sibling/%1").arg(i);
                t.title = t.path;
                t.genre = "Rock";
                outside.append(t);
            }
            QVERIFY(db.reconcileSource(root + "sibling", outside, &error).id > 0);
        }
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        QCOMPARE(sqlite3_exec(sql, "UPDATE tracks SET last_played_at=id, play_count=id, added_at=id",
                              nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(sql);
        Backend backend(dir.path(), true, false, new FakeFilePicker({}));
        QSignalSpy queueResets(backend.queueModel(), &QAbstractItemModel::modelReset);
        const auto queueCount = backend.queueModel()->rowCount();
        const auto currentId = backend.currentTrackId();
        backend.openSourceFolder(sourceId);
        QCOMPARE(backend.tracksModel()->rowCount(), 5);
        for (const QString filter : {"recent", "most_played", "added"}) {
            backend.setSmartFilter(filter);
            QCOMPARE(backend.tracksModel()->rowCount(), 5);
            backend.setGenreFilter("Rock");
            QCOMPARE(backend.tracksModel()->rowCount(), 5);
            backend.setGenreFilter("");
        }
        QCOMPARE(backend.queueModel()->rowCount(), queueCount);
        QCOMPARE(backend.currentTrackId(), currentId);
        QCOMPARE(queueResets.count(), 0);
    }

    void completionThresholdRequiresMeaningfulMeasuredTime() {
        QVERIFY(!qualifiesAsCompleted(0, 0));
        QVERIFY(!qualifiesAsCompleted(300000, std::numeric_limits<double>::quiet_NaN()));
        QVERIFY(!qualifiesAsCompleted(89999, 180));
        QVERIFY(qualifiesAsCompleted(90000, 180));
        QVERIFY(!qualifiesAsCompleted(239999, 3600));
        QVERIFY(qualifiesAsCompleted(240000, 3600));
        QVERIFY(!qualifiesAsCompleted(-1, 1));
    }

    void playbackOutcomesRespectNaturalEndAndManualSkip() {
        QTemporaryDir dataDir;
        QTemporaryDir musicDir;
        QVERIFY(writeSineWav(musicDir.filePath("a.wav"), 330.0, 3.0));
        QVERIFY(writeSineWav(musicDir.filePath("b.wav"), 440.0, 3.0));
        Backend backend(dataDir.path(), true, false, new FakeFilePicker({}));
        backend.scanFolder(musicDir.path());
        QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 2, 5000);
        backend.setGapless(false);
        backend.playLibraryTrack(backend.tracksModel()->trackIdAt(0));
        backend.nextTrack();
        QTRY_COMPARE_WITH_TIMEOUT(backend.playbackStatus(), QString("stopped"), 5500);

        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(dataDir.filePath("omelody.sqlite3").toUtf8().constData(), &sql), SQLITE_OK);
        const auto closeSql = qScopeGuard([&] { sqlite3_close(sql); });
        sqlite3_stmt *stmt = nullptr;
        QCOMPARE(sqlite3_prepare_v2(sql, "SELECT outcome FROM play_history ORDER BY id", -1, &stmt, nullptr), SQLITE_OK);
        const auto finalize = qScopeGuard([&] { sqlite3_finalize(stmt); });
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(QByteArray(reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0))), QByteArray("skipped"));
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(QByteArray(reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0))), QByteArray("completed"));
        QCOMPARE(sqlite3_step(stmt), SQLITE_DONE);

        // Seek to near the end without meaningful listening; natural end alone
        // does not classify the attempt as completed or skipped.
        backend.playLibraryTrack(backend.tracksModel()->trackIdAt(0));
        QTest::qWait(350);
        backend.seekPlayback(2.7);
        QTRY_COMPARE_WITH_TIMEOUT(backend.currentQueueIndex(), 1, 4000);
        backend.stopPlayback();
        QCOMPARE(sqlite3_reset(stmt), SQLITE_OK);
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(sqlite3_column_type(stmt, 0), SQLITE_NULL);
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(sqlite3_column_type(stmt, 0), SQLITE_NULL);
        backend.playQueueItem(backend.queueModel()->data(
            backend.queueModel()->index(1, 0), QueueListModel::QueueItemIdRole).toLongLong());
        backend.nextTrack(); // no following item: stop, not skip
        QCOMPARE(backend.playbackStatus(), QString("stopped"));
        QCOMPARE(sqlite3_reset(stmt), SQLITE_OK);
        for (int i = 0; i < 5; ++i)
            QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(sqlite3_column_type(stmt, 0), SQLITE_NULL);
    }

    void gaplessListeningTimeBelongsToEachTrack() {
        QTemporaryDir dataDir;
        QTemporaryDir musicDir;
        QVERIFY(writeSineWav(musicDir.filePath("a.wav"), 330.0, 2.0));
        QVERIFY(writeSineWav(musicDir.filePath("b.wav"), 440.0, 2.0));
        Backend backend(dataDir.path(), true, false, new FakeFilePicker({}));
        backend.scanFolder(musicDir.path());
        QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 2, 5000);
        backend.setGapless(true);
        backend.setRepeatMode("off");
        QSignalSpy transitions(&backend.audioEngine(), &AudioEngine::gaplessTransitioned);
        backend.playLibraryTrack(backend.tracksModel()->trackIdAt(0));
        QTRY_COMPARE_WITH_TIMEOUT(backend.playbackStatus(), QString("stopped"), 6500);
        QCOMPARE(transitions.size(), 1);
        const auto stats = backend.database().listeningStats();
        QCOMPARE(stats.totalPlays, 2);
        QCOMPARE(stats.topTracks.size(), 2);
        for (const auto &track : stats.topTracks) {
            QCOMPARE(track.plays, 1);
            QVERIFY(track.seconds >= 1);
            QVERIFY(track.seconds <= 2);
        }
        QVERIFY(stats.totalSeconds >= 2);
        QVERIFY(stats.totalSeconds <= 4);
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(dataDir.filePath("omelody.sqlite3").toUtf8().constData(), &sql), SQLITE_OK);
        const auto closeSql = qScopeGuard([&] { sqlite3_close(sql); });
        sqlite3_stmt *stmt = nullptr;
        QCOMPARE(sqlite3_prepare_v2(sql, "SELECT COUNT(*) FROM play_history WHERE outcome = 'completed'", -1, &stmt, nullptr), SQLITE_OK);
        const auto finalize = qScopeGuard([&] { sqlite3_finalize(stmt); });
        QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
        QCOMPARE(sqlite3_column_int(stmt, 0), 2);
    }

    // --- Backend Shuffle & Missing-File Protection ---

    void backendShuffleCompletesCycleAndStopsSafelyOnMissingFiles() {
        QTemporaryDir dataDir;
        QTemporaryDir musicDir;
        QVERIFY(writeSineWav(musicDir.filePath("a.wav"), 330.0, 0.5));
        QVERIFY(writeSineWav(musicDir.filePath("b.wav"), 440.0, 0.5));
        QVERIFY(writeSineWav(musicDir.filePath("c.wav"), 550.0, 0.5));

        Backend backend(dataDir.path(), true /* fakeAudio */, false /* noMpris */, new FakeFilePicker({}));
        backend.scanFolder(musicDir.path());
        QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 3, 5000);

        backend.setShuffle(true);
        backend.setRepeatMode("off");
        backend.playLibraryTrack(backend.tracksModel()->trackIdAt(0));
        QCOMPARE(backend.playbackStatus(), QString("playing"));
        QVERIFY(backend.currentIsLossless());
        QVERIFY(backend.currentAudioBadge().contains("WAV"));

        // Verify Up Next queue order matches the EXACT shuffled playback order!
        QCOMPARE(backend.currentQueueIndex(), 0);
        const qint64 expectedSecond = backend.queueModel()->data(
            backend.queueModel()->index(1, 0), QueueListModel::QueueItemIdRole).toLongLong();
        const qint64 expectedThird = backend.queueModel()->data(
            backend.queueModel()->index(2, 0), QueueListModel::QueueItemIdRole).toLongLong();

        QSet<qint64> visited;
        visited.insert(backend.currentQueueItemId());
        backend.nextTrack();
        QCOMPARE(backend.currentQueueItemId(), expectedSecond);
        visited.insert(backend.currentQueueItemId());
        backend.nextTrack();
        QCOMPARE(backend.currentQueueItemId(), expectedThird);
        visited.insert(backend.currentQueueItemId());
        QCOMPARE(visited.size(), 3);

        // Play Next while Shuffle is ON inserts right after current and plays immediately next!
        const qint64 firstTrackId = backend.tracksModel()->trackIdAt(0);
        backend.enqueueTrack(firstTrackId, true);
        backend.nextTrack();
        QCOMPARE(backend.currentTrackId(), firstTrackId);

        // Next after visiting all items with repeat=off stops cleanly.
        backend.nextTrack();
        QCOMPARE(backend.playbackStatus(), QString("stopped"));

        // Now delete every audio file and turn on repeat=all: must NOT infinite-loop!
        QFile::remove(musicDir.filePath("a.wav"));
        QFile::remove(musicDir.filePath("b.wav"));
        QFile::remove(musicDir.filePath("c.wav"));
        backend.setRepeatMode("all");
        backend.resumePlayback();
        QCOMPARE(backend.playbackStatus(), QString("stopped"));
        QVERIFY(!backend.errorMessage().isEmpty());
    }

    void artworkFetcherNormalizesKeysConservatively() {
        QCOMPARE(ArtworkFetcher::normalizedKey("The Rise & Fall"), ArtworkFetcher::normalizedKey("the rise fall"));
        QVERIFY(ArtworkFetcher::normalizedKey("Discovery") != ArtworkFetcher::normalizedKey("Discovery (Deluxe)"));
        // Punctuation-only titles like XXXTENTACION's "?" must remain non-empty.
        QCOMPARE(ArtworkFetcher::normalizedKey("?"), QString("?"));
        QCOMPARE(ArtworkFetcher::primaryArtist("XXXTENTACION, Trippie Redd"), QString("XXXTENTACION"));
        QCOMPARE(ArtworkFetcher::primaryArtist("Kota The Friend feat. Liana Banks"), QString("Kota The Friend"));
        QCOMPARE(ArtworkFetcher::cleanAlbumTitle("24 (feat. Lil Baby) - Single"), QString("24"));
        QCOMPARE(ArtworkFetcher::cleanAlbumTitle("Discovery (Deluxe Edition)"), QString("Discovery"));
        // Fuzzy match scoring handles multi-artist tags and remaster/deluxe editions cleanly.
        QVERIFY(ArtworkFetcher::matchScore("24", "Moneybagg Yo, Lil Baby", "24 - Single", "Moneybagg Yo") >= 0.85);
        QVERIFY(ArtworkFetcher::matchScore("?", "XXXTENTACION", "?", "XXXTENTACION") >= 0.95);
        QCOMPARE(ArtworkFetcher::matchScore("Random Album", "Artist A", "Totally Different", "Artist B"), 0.0);
    }

    void themeCustomizationPersistsAcrossRestarts() {
        QTemporaryDir dataDir;
        {
            Backend backend(dataDir.path(), true, false, new FakeFilePicker({}));
            QCOMPARE(backend.themeMode(), QString("desktop"));
            QCOMPARE(backend.customAccent(), QString(""));
            QCOMPARE(backend.ambientGlow(), true);

            backend.setThemeMode("amoled");
            backend.setCustomAccent("#1db954");
            backend.setAmbientGlow(false);
            QCOMPARE(backend.themeMode(), QString("amoled"));
            QCOMPARE(backend.customAccent(), QString("#1db954"));
            QCOMPARE(backend.ambientGlow(), false);

            // Invalid hex is safely rejected without clobbering the saved accent.
            backend.setCustomAccent("not-a-color");
            QCOMPARE(backend.customAccent(), QString("#1db954"));
        }

        Backend restored(dataDir.path(), true, false, new FakeFilePicker({}));
        QCOMPARE(restored.themeMode(), QString("amoled"));
        QCOMPARE(restored.customAccent(), QString("#1db954"));
        QCOMPARE(restored.ambientGlow(), false);

        // Visualizer Studio settings persist cleanly across restarts.
        QTemporaryDir vizDir;
        {
            Backend v(vizDir.path(), true, false, new FakeFilePicker({}));
            v.setVisualizerMode(8);
            v.setVisualizerPalette("neon");
            v.setVisualizerBarStyle("mirror");
            v.setVisualizerSensitivity(1.5);
            v.setVisualizerPeakCaps(false);
            v.setVisualizerShowGrid(false);
            v.setVisualizerBloomSpin(false);
            v.setVisualizerLyricsOverlay(false);
            v.setVisualizerCustomColor("#ff00aa");
            QCOMPARE(v.visualizerPalette(), QString("custom"));
            QCOMPARE(v.visualizerCustomColor(), QString("#ff00aa"));
        }
        Backend v2(vizDir.path(), true, false, new FakeFilePicker({}));
        QCOMPARE(v2.visualizerMode(), 8);
        QCOMPARE(v2.visualizerPalette(), QString("custom"));
        QCOMPARE(v2.visualizerCustomColor(), QString("#ff00aa"));
        QCOMPARE(v2.visualizerBarStyle(), QString("mirror"));
        QCOMPARE(v2.visualizerSensitivity(), 1.5);
        QCOMPARE(v2.visualizerPeakCaps(), false);
        QCOMPARE(v2.visualizerShowGrid(), false);
        QCOMPARE(v2.visualizerBloomSpin(), false);
        QCOMPARE(v2.visualizerLyricsOverlay(), false);

        // Vibrant album accent extraction ignores black borders and keeps vivid hue.
        QImage cover(64, 64, QImage::Format_RGB32);
        cover.fill(QColor("#0a0a0a"));
        for (int y = 16; y < 48; ++y)
            for (int x = 16; x < 48; ++x)
                cover.setPixelColor(x, y, QColor("#e11d48"));
        const QColor extracted(ArtworkCache::computeAccent(cover));
        QVERIFY(extracted.isValid());
        QVERIFY2(extracted.hslSaturationF() >= 0.50f, qPrintable(extracted.name()));
        QVERIFY2(extracted.red() > extracted.green() + 80, qPrintable(extracted.name()));

        // Album palette ("auto") applies album accent to TubeAmp/Nightrider/LED Burst; "classic" keeps vintage colors.
        VisualizerItem viz;
        viz.setBackground(QColor("#101015"));
        viz.setAccent(QColor("#2563eb"));
        viz.setMode(8); // TubeAmp
        viz.setColorPalette(QStringLiteral("auto"));
        QVERIFY(viz.primaryColor().blue() > viz.primaryColor().red());
        viz.setColorPalette(QStringLiteral("classic"));
        QCOMPARE(viz.primaryColor(), QColor("#f59e0b"));
    }

    void lrclibLyricsCacheAndUnknownAlbumMatcherWorkSafely() {
        // 1. Cached LRC lyrics save & reload cleanly without touching audio files.
        QTemporaryDir dir;
        const QString fakeAudio = dir.filePath("song.opus");
        const QString lyricsCache = dir.filePath("lyrics");
        QVERIFY(LyricsParser::saveCachedLyrics(lyricsCache, fakeAudio, "[00:01.20]First line\n[00:04.50]Second line\n"));
        QVERIFY(LyricsParser::hasLocalOrCachedLyrics(fakeAudio, lyricsCache));
        const LoadedLyrics loaded = LyricsParser::loadForAudioFile(fakeAudio, lyricsCache);
        QVERIFY(loaded.synced);
        QCOMPARE(loaded.source, QString("lrclib"));
        QCOMPARE(loaded.lines.size(), 2);
        QCOMPARE(loaded.lines[0].text, QString("First line"));

        // 2. LRCLIB candidate selection prefers synced lyrics and checks duration.
        Track wanted;
        wanted.title = QStringLiteral("All My Life (feat. J. Cole)");
        wanted.artist = QStringLiteral("Lil Durk, J. Cole");
        wanted.durationSeconds = 223;

        QVariantMap plainCand{{"trackName", "All My Life"}, {"artistName", "Lil Durk"}, {"duration", 223.0},
                              {"plainLyrics", "Plain only"}, {"syncedLyrics", ""}};
        QVariantMap wrongDurCand{{"trackName", "All My Life"}, {"artistName", "Lil Durk"}, {"duration", 310.0},
                                 {"plainLyrics", ""}, {"syncedLyrics", "[00:01.00]Wrong remix"}};
        QVariantMap syncedCand{{"trackName", "All My Life"}, {"artistName", "Lil Durk"}, {"duration", 224.0},
                               {"plainLyrics", "Plain"}, {"syncedLyrics", "[00:00.72]Synced line"}};

        bool synced = false;
        const QString picked = LyricsFetcher::selectBestCandidate({plainCand, wrongDurCand, syncedCand}, wanted, &synced);
        QVERIFY(synced);
        QCOMPARE(picked, QString("[00:00.72]Synced line"));

        // 3. Unknown-album metadata matcher extracts Artist - Title from filenames and enforces duration tolerance.
        Track untagged;
        untagged.path = QStringLiteral("/music/03 - Daft Punk - Digital Love (Official Audio).mp3");
        untagged.title = QStringLiteral("03 - Daft Punk - Digital Love (Official Audio)");
        untagged.artist = QString();
        untagged.album = QString();
        untagged.durationSeconds = 298;

        const TrackMatchHint hint = MetadataMatcher::extractSearchHint(untagged);
        QCOMPARE(hint.artist, QString("Daft Punk"));
        QCOMPARE(hint.title, QString("Digital Love"));

        TrackMetadataCandidate goodCand;
        goodCand.title = QStringLiteral("Digital Love");
        goodCand.artist = QStringLiteral("Daft Punk");
        goodCand.album = QStringLiteral("Discovery");
        goodCand.durationSeconds = 301;

        TrackMetadataCandidate badRemix;
        badRemix.title = QStringLiteral("Digital Love");
        badRemix.artist = QStringLiteral("Daft Punk");
        badRemix.album = QStringLiteral("Discovery Remix");
        badRemix.durationSeconds = 420;

        QVERIFY(MetadataMatcher::scoreCandidate(untagged, hint, goodCand) >= 0.85);
        QCOMPARE(MetadataMatcher::scoreCandidate(untagged, hint, badRemix), 0.0);

        // 4. Database tracksNeedingAlbumMetadata + non-destructive applyMatchedTrackMetadata + autoFetchLyrics persistence.
        Database db;
        QString err;
        QVERIFY2(db.open(dir.filePath("meta.sqlite3"), &err), qPrintable(err));
        db.reconcileSource("/music", {untagged}, &err);
        const QVector<Track> needing = db.tracksNeedingAlbumMetadata();
        QCOMPARE(needing.size(), 1);

        Track matched = needing[0];
        matched.artist = QStringLiteral("Daft Punk");
        matched.albumArtist = QStringLiteral("Daft Punk");
        matched.album = QStringLiteral("Discovery");
        matched.year = 2001;
        matched.trackNumber = 3;
        QVERIFY(db.applyMatchedTrackMetadata(needing[0].id, matched, &err));
        QVERIFY(db.tracksNeedingAlbumMetadata().isEmpty());
        const Track updated = db.trackById(needing[0].id);
        QCOMPARE(updated.album, QString("Discovery"));
        QCOMPARE(updated.year, 2001);
        QCOMPARE(updated.trackNumber, 3);

        // autoFetchLyrics, autoFetchMissingOnLaunch, and onboardingCompleted default to opt-in (false)
        // and persist cleanly across Backend restarts.
        QTemporaryDir backendDir;
        {
            Backend b(backendDir.path(), true, false, new FakeFilePicker({}));
            QCOMPARE(b.autoFetchLyrics(), false);
            QCOMPARE(b.autoFetchMissingOnLaunch(), false);
            QCOMPARE(b.onboardingCompleted(), false);
            b.setAutoFetchLyrics(true);
            b.setAutoFetchMissingOnLaunch(true);
            b.completeOnboarding();
            QCOMPARE(b.autoFetchLyrics(), true);
            QCOMPARE(b.autoFetchMissingOnLaunch(), true);
            QCOMPARE(b.onboardingCompleted(), true);

            // Launch summary detects unknown albums cleanly without network calls.
            QString dbErr;
            b.database().reconcileSource("/music", {untagged}, &dbErr);
            const QVariantMap summary = b.missingDataSummary();
            QCOMPARE(summary.value("unknownAlbums").toInt(), 1);
            QCOMPARE(summary.value("missingArtwork").toInt(), 0);
        }
        Backend b2(backendDir.path(), true, false, new FakeFilePicker({}));
        QCOMPARE(b2.autoFetchLyrics(), true);
        QCOMPARE(b2.autoFetchMissingOnLaunch(), true);
        QCOMPARE(b2.onboardingCompleted(), true);

        // Recently-unavailable marker suppresses repeated automatic lyrics retries until cleared.
        const QString missAudio = dir.filePath("instrumental.opus");
        QVERIFY(!LyricsParser::wasRecentlyUnavailable(lyricsCache, missAudio));
        LyricsParser::markLyricsUnavailable(lyricsCache, missAudio);
        QVERIFY(LyricsParser::wasRecentlyUnavailable(lyricsCache, missAudio));
        QVERIFY(LyricsParser::saveCachedLyrics(lyricsCache, missAudio, "[00:01.00]Found later\n"));
        QVERIFY(!LyricsParser::wasRecentlyUnavailable(lyricsCache, missAudio));
    }

    void securityHardeningUrlValidatorImageFormatsAndDebouncedFlush() {
        // 1. Remote artwork URL allowlist blocks SSRF, plaintext HTTP, file://, credentials, and non-CDN hosts.
        QVERIFY(NetGuard::isSafeArtworkUrl(QUrl("https://is1-ssl.mzstatic.com/image/thumb/cover/600x600bb.jpg")));
        QVERIFY(NetGuard::isSafeArtworkUrl(QUrl("https://e-cdns-images.dzcdn.net/images/cover/abc/1000x1000.jpg")));
        QVERIFY(!NetGuard::isSafeArtworkUrl(QUrl("http://is1-ssl.mzstatic.com/image/thumb/cover.jpg")));
        QVERIFY(!NetGuard::isSafeArtworkUrl(QUrl("file:///etc/passwd")));
        QVERIFY(!NetGuard::isSafeArtworkUrl(QUrl("https://127.0.0.1/cover.jpg")));
        QVERIFY(!NetGuard::isSafeArtworkUrl(QUrl("https://169.254.169.254/latest/meta-data")));
        QVERIFY(!NetGuard::isSafeArtworkUrl(QUrl("https://user:pass@is1-ssl.mzstatic.com/cover.jpg")));
        QVERIFY(!NetGuard::isSafeArtworkUrl(QUrl("https://is1-ssl.mzstatic.com:8443/cover.jpg")));
        QVERIFY(!NetGuard::isSafeArtworkUrl(QUrl("https://evil.example.com/cover.jpg")));

        // 2. ArtworkCache rejects SVG payloads even when remote Content-Type claims JPEG.
        QTemporaryDir dir;
        ArtworkCache cache(dir.filePath("art"));
        const QByteArray fakeSvg = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"64\" height=\"64\"></svg>";
        const ArtworkResult rejected = cache.storeRemote(fakeSvg, QStringLiteral("image/jpeg"));
        QVERIFY(rejected.path.isEmpty());

        // 3. LyricsParser rejects oversized cache writes (>512 KB).
        const QString hugeLyrics(600 * 1024, QLatin1Char('A'));
        QVERIFY(!LyricsParser::saveCachedLyrics(dir.filePath("lyrics"), dir.filePath("song.flac"), hugeLyrics));

        // 4. Non-finite volume/seek inputs are ignored safely, and debounced slider writes flush on shutdown.
        QTemporaryDir dataDir;
        {
            Backend b(dataDir.path(), true, false, new FakeFilePicker({}));
            b.setVolume(0.42);
            b.setVolume(std::numeric_limits<double>::quiet_NaN());
            b.setVolume(std::numeric_limits<double>::infinity());
            QVERIFY(qAbs(b.volume() - 0.42) < 0.001);
            b.setEqBand(0, 3.5);
            b.setVisualizerSensitivity(1.4);
        }
        Backend b2(dataDir.path(), true, false, new FakeFilePicker({}));
        QVERIFY(qAbs(b2.volume() - 0.42) < 0.001);
        QVERIFY(qAbs(b2.eqBands().at(0).toDouble() - 3.5) < 0.001);
        QVERIFY(qAbs(b2.visualizerSensitivity() - 1.4) < 0.001);
    }

    void milestone4CliParsingOpenExternalPathAndTenThousandTrackStressBenchmark() {
        // 1. Headless CLI parser coverage
        QCOMPARE(Cli::parse({"omelody"}).command, Cli::Command::LaunchGui);
        QCOMPARE(Cli::parse({"omelody", "--help"}).command, Cli::Command::Help);
        QCOMPARE(Cli::parse({"omelody", "--version"}).command, Cli::Command::Version);
        QCOMPARE(Cli::parse({"omelody", "play"}).command, Cli::Command::Play);
        QCOMPARE(Cli::parse({"omelody", "pause"}).command, Cli::Command::Pause);
        QCOMPARE(Cli::parse({"omelody", "toggle"}).command, Cli::Command::Toggle);
        QCOMPARE(Cli::parse({"omelody", "stop"}).command, Cli::Command::Stop);
        QCOMPARE(Cli::parse({"omelody", "next"}).command, Cli::Command::Next);
        QCOMPARE(Cli::parse({"omelody", "prev"}).command, Cli::Command::Prev);
        {
            const auto st = Cli::parse({"omelody", "status", "--json"});
            QCOMPARE(st.command, Cli::Command::Status);
            QVERIFY(st.json);
        }
        {
            const auto op = Cli::parse({"omelody", "open", "/tmp/demo.flac"});
            QCOMPARE(op.command, Cli::Command::Open);
            QVERIFY(op.path.endsWith("/demo.flac"));
        }
        QCOMPARE(Cli::parse({"omelody", "--unknown-flag"}).command, Cli::Command::Invalid);

        // 2. openExternalPath() indexes & plays a real audio file and exposes controlStatus()
        QTemporaryDir openDir, openData;
        const QString wavPath = openDir.filePath("direct_open.wav");
        QVERIFY(writeSineWav(wavPath, 440.0, 0.35));
        {
            Backend b(openData.path(), true, false, new FakeFilePicker({}));
            QVERIFY(b.openExternalPath(wavPath));
            QTRY_COMPARE_WITH_TIMEOUT(b.totalTrackCount(), 1, 5000);
            QTRY_COMPARE_WITH_TIMEOUT(b.playbackStatus(), QString("playing"), 3000);
            const QVariantMap st = b.controlStatus();
            QCOMPARE(st.value("status").toString(), QString("playing"));
            QCOMPARE(st.value("title").toString(), QString("direct_open"));
            QCOMPARE(st.value("trackCount").toInt(), 1);
            b.stopPlayback();
        }

        // 3. 10,000-track stress & performance benchmark
        QTemporaryDir stressDir;
        const QString dbPath = stressDir.filePath("omelody.sqlite3");
        {
            Database db;
            QString err;
            QVERIFY2(db.open(dbPath, &err), qPrintable(err));

            QVector<Track> tracks;
            tracks.reserve(10000);
            for (int i = 0; i < 10000; ++i) {
                Track t;
                t.path = QStringLiteral("/stress/artist_%1/album_%2/track_%3.flac")
                             .arg(i % 100)
                             .arg(i % 500)
                             .arg(i);
                t.title = QStringLiteral("Track %1").arg(i, 5, 10, QLatin1Char('0'));
                t.artist = QStringLiteral("Artist %1").arg(i % 100);
                t.albumArtist = t.artist;
                t.album = QStringLiteral("Album %1").arg(i % 500);
                t.trackNumber = (i % 20) + 1;
                t.discNumber = 1;
                t.durationSeconds = 180 + (i % 90);
                t.fileSize = 25000000;
                t.modifiedAt = 1700000000;
                t.year = 2000 + (i % 25);
                t.codec = QStringLiteral("FLAC");
                t.sampleRate = 44100;
                tracks.append(std::move(t));
            }
            QElapsedTimer ingestTimer;
            ingestTimer.start();
            db.reconcileSource(QStringLiteral("/stress"), tracks, &err);
            QVERIFY2(err.isEmpty(), qPrintable(err));
            const qint64 ingestMs = ingestTimer.elapsed();

            for (int i = 1; i <= 250; ++i)
                QVERIFY(db.recordPlay(i));

            QElapsedTimer sortTimer;
            sortTimer.start();
            const QVector<Track> all = db.allTracks(QStringLiteral("title"), true);
            const qint64 sortMs = sortTimer.elapsed();
            QCOMPARE(all.size(), 10000);

            QElapsedTimer searchTimer;
            searchTimer.start();
            const SearchResults sr = db.search(QStringLiteral("Track 04242"));
            const qint64 searchMs = searchTimer.elapsed();
            QVERIFY(!sr.tracks.isEmpty());
            QCOMPARE(sr.tracks.first().title, QString("Track 04242"));

            QElapsedTimer statsTimer;
            statsTimer.start();
            const ListeningStats stats = db.listeningStats(0);
            const qint64 statsMs = statsTimer.elapsed();
            QCOMPARE(stats.totalPlays, 250);
            QElapsedTimer albumTimer;
            albumTimer.start();
            db.homeRecommendationAlbums(false, 24, &err);
            QVERIFY2(err.isEmpty(), qPrintable(err));
            db.homeRecommendationAlbums(true, 24, &err);
            QVERIFY2(err.isEmpty(), qPrintable(err));
            qInfo() << "[10k Benchmark] both Home album shelves:" << albumTimer.elapsed() << "ms";

            qInfo().noquote() << QStringLiteral(
                                     "[10k Benchmark] reconcile=%1ms, allTracks=%2ms, search=%3ms, stats=%4ms")
                                     .arg(ingestMs)
                                     .arg(sortMs)
                                     .arg(searchMs)
                                     .arg(statsMs);
            QVERIFY2(searchMs < 50, qPrintable(QString("Search took %1ms").arg(searchMs)));
            QVERIFY2(statsMs < 50, qPrintable(QString("Stats took %1ms").arg(statsMs)));
        }

        // Measure full Backend cold startup against the 10,000-track SQLite database.
        QElapsedTimer backendStartup;
        backendStartup.start();
        Backend loaded(stressDir.path(), true, false, new FakeFilePicker({}));
        const qint64 loadMs = backendStartup.elapsed();
        qInfo().noquote() << QStringLiteral("[10k Benchmark] Backend cold load (10k tracks / 500 albums / 100 artists)=%1ms")
                                 .arg(loadMs);
        QCOMPARE(loaded.totalTrackCount(), 10000);
        QCOMPARE(loaded.albumsModel()->rowCount(), 500);
        QCOMPARE(loaded.artistsModel()->rowCount(), 100);
        QVERIFY2(loadMs < 500, qPrintable(QString("Backend 10k load took %1ms").arg(loadMs)));
    }

    // --- Milestone 1: DSP, Gapless, Resume Position & Play History ---

    void databasePersistsDspSettingsResumePositionAndPlayHistory() {
        QTemporaryDir dir;
        Database db;
        QString err;
        QVERIFY2(db.open(dir.filePath("m1.sqlite3"), &err), qPrintable(err));

        Track t;
        t.path = "/music/hi-res.flac";
        t.title = "Hi-Res Track";
        t.durationSeconds = 240;
        t.fileSize = 4096;
        t.modifiedAt = 1000;
        db.reconcileSource("/music", {t}, &err);
        const QVector<Track> all = db.allTracks();
        QCOMPARE(all.size(), 1);

        QVERIFY(db.recordPlay(all[0].id, &err));
        QVERIFY(db.recordPlay(all[0].id, &err));
        const QVector<Track> recent = db.recentlyPlayedTracks(10);
        QCOMPARE(recent.size(), 1);
        QCOMPARE(recent[0].playCount, 2);
        QVERIFY(recent[0].lastPlayedAt > 0);

        PlaybackSettings settings;
        settings.positionSeconds = 47.5;
        settings.gapless = false;
        settings.crossfadeSeconds = 4.5;
        settings.replayGainMode = QStringLiteral("album");
        settings.replayGainPreamp = 3.0;
        settings.eqEnabled = true;
        settings.eqPreset = QStringLiteral("Custom");
        settings.eqBands = {4.0, 3.0, 1.5, 0.0, -1.0, 0.5, 2.0, 2.5, 3.0, 1.0};
        settings.outputDevice = QStringLiteral("alsa_output.test");
        QVERIFY(db.saveSettings(settings, &err));

        const StoredQueue loaded = db.loadQueue();
        QCOMPARE(loaded.settings.positionSeconds, 47.5);
        QCOMPARE(loaded.settings.gapless, false);
        QCOMPARE(loaded.settings.crossfadeSeconds, 4.5);
        QCOMPARE(loaded.settings.replayGainMode, QString("album"));
        QCOMPARE(loaded.settings.replayGainPreamp, 3.0);
        QCOMPARE(loaded.settings.eqEnabled, true);
        QCOMPARE(loaded.settings.eqPreset, QString("Custom"));
        QCOMPARE(loaded.settings.eqBands.size(), 10);
        QCOMPARE(loaded.settings.eqBands[0], 4.0);
        QCOMPARE(loaded.settings.eqBands[4], -1.0);
        QCOMPARE(loaded.settings.outputDevice, QString("alsa_output.test"));
    }

    void backendDspSettingsPersistAndGaplessCrossfadeAreMutuallyExclusive() {
        QTemporaryDir dataDir;
        QTemporaryDir musicDir;
        QVERIFY(writeSineWav(musicDir.filePath("track1.wav"), 440.0, 0.35));
        QVERIFY(writeSineWav(musicDir.filePath("track2.wav"), 660.0, 0.50));

        {
            Backend backend(dataDir.path(), true, false, new FakeFilePicker({}));
            backend.scanFolder(musicDir.path());
            QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 2, 5000);

            // Gapless starts enabled; enabling crossfade disables gapless and vice versa.
            QVERIFY(backend.gapless());
            backend.setCrossfadeSeconds(3.5);
            QVERIFY(!backend.gapless());
            QCOMPARE(backend.crossfadeSeconds(), 3.5);
            backend.setGapless(true);
            QVERIFY(backend.gapless());
            QCOMPARE(backend.crossfadeSeconds(), 0.0);

            // Equalizer presets + custom band editing.
            backend.setEqEnabled(true);
            backend.applyEqPreset("Bass Boost");
            QCOMPARE(backend.eqPreset(), QString("Bass Boost"));
            QCOMPARE(backend.eqBands().first().toDouble(), 5.5);
            backend.setEqBand(0, 6.5);
            QCOMPARE(backend.eqPreset(), QString("Custom"));
            QCOMPARE(backend.eqBands().first().toDouble(), 6.5);

            // ReplayGain mode + preamp.
            backend.setReplayGainMode("track");
            backend.setReplayGainPreamp(2.0);
            QCOMPARE(backend.replayGainMode(), QString("track"));
            QCOMPARE(backend.replayGainPreamp(), 2.0);

            // Real gapless transition from track1 -> track2.
            backend.playLibraryTrack(backend.tracksModel()->trackIdAt(0));
            QCOMPARE(backend.currentTitle(), QString("track1"));
            QTRY_COMPARE_WITH_TIMEOUT(backend.currentTitle(), QString("track2"), 4000);
            QCOMPARE(backend.playbackStatus(), QString("playing"));
            QVERIFY(backend.database().recentlyPlayedTracks(10).size() >= 2);
            backend.stopPlayback();
        }

        // Fresh Backend instance restores all persisted DSP settings.
        Backend restored(dataDir.path(), true, false, new FakeFilePicker({}));
        QVERIFY(restored.gapless());
        QVERIFY(restored.eqEnabled());
        QCOMPARE(restored.eqPreset(), QString("Custom"));
        QCOMPARE(restored.eqBands().first().toDouble(), 6.5);
        QCOMPARE(restored.replayGainMode(), QString("track"));
        QCOMPARE(restored.replayGainPreamp(), 2.0);
    }

    // --- Milestone 2: Sorting, Smart Views, Tag Editor, M3U8, Artwork Prune ---

    void milestone2SortingSmartViewsDuplicatesTagEditorM3uAndCachePrune() {
        QTemporaryDir dataDir;
        QTemporaryDir musicDir;
        QVERIFY(QDir(musicDir.path()).mkpath("sub"));
        QVERIFY(writeSineWav(musicDir.filePath("alpha.wav"), 330.0, 0.3));
        QVERIFY(writeSineWav(musicDir.filePath("beta.wav"), 440.0, 0.9));
        QVERIFY(writeSineWav(musicDir.filePath("sub/alpha_copy.wav"), 330.0, 0.3));

        Backend backend(dataDir.path(), true, false, new FakeFilePicker({}));
        backend.scanFolder(musicDir.path());
        QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 3, 5000);

        // Extended technical metadata indexed from WAV.
        const qint64 alphaId = backend.tracksModel()->trackIdAt(0);
        backend.inspectTrack(alphaId);
        QCOMPARE(backend.inspectedTrack().value("codec").toString(), QString("WAV"));
        QCOMPARE(backend.inspectedTrack().value("sampleRate").toInt(), 44100);

        // Explicit opt-in Tag Editor writes tags directly to WAV and updates SQLite.
        QVERIFY(backend.saveTrackTags(alphaId, "Same Song", "Aster", "Aster", "Horizons", "Ambient", 2024, 1, 1));
        QCOMPARE(backend.inspectedTrack().value("title").toString(), QString("Same Song"));
        QCOMPARE(backend.inspectedTrack().value("year").toInt(), 2024);

        // Give the second copy identical title+artist so Duplicate Detector catches both.
        qint64 copyId = 0;
        for (const Track &t : backend.database().allTracks()) {
            if (t.path.endsWith("alpha_copy.wav"))
                copyId = t.id;
        }
        QVERIFY(copyId > 0);
        QVERIFY(backend.saveTrackTags(copyId, "Same Song", "Aster", "Aster", "Horizons", "Ambient", 2024, 2, 1));

        // Duplicate smart view finds the 2 matching tracks.
        backend.setSmartFilter("duplicates");
        QCOMPARE(backend.tracksModel()->rowCount(), 2);

        // Sorting by year descending puts 2024 tracks first.
        backend.setSmartFilter("all");
        backend.setTrackSort("year", false);
        QCOMPARE(backend.tracksModel()->data(backend.tracksModel()->index(0), TrackListModel::YearRole).toInt(), 2024);

        // M3U8 export & re-import round-trip.
        backend.createPlaylist("Road Mix");
        const qint64 plId = backend.selectedPlaylistId();
        QVERIFY(plId > 0);
        backend.addToPlaylist(plId, alphaId);
        backend.addToPlaylist(plId, copyId);

        const QString m3uPath = dataDir.filePath("road_mix.m3u8");
        backend.exportPlaylistFile(plId, m3uPath);
        QVERIFY(QFileInfo::exists(m3uPath));

        backend.importPlaylistFile(m3uPath);
        QCOMPARE(backend.playlistsModel()->rowCount(), 2);
        QCOMPARE(backend.playlistTracksModel()->rowCount(), 2);

        // Manual album cover + orphan artwork cache pruning.
        const QString imgPath = dataDir.filePath("custom.png");
        QImage cover(64, 64, QImage::Format_RGB888);
        cover.fill(QColor(180, 70, 120));
        QVERIFY(cover.save(imgPath, "PNG"));

        backend.setAlbumCoverFile("Horizons", "Aster", imgPath);
        QVERIFY(!backend.database().referencedArtworkPaths().isEmpty());

        const QString orphanPath = dataDir.filePath("artwork/orphan_unused.jpg");
        QVERIFY(write(orphanPath, "stale"));
        QVERIFY(QFileInfo::exists(orphanPath));
        backend.pruneArtworkCache();
        QVERIFY(!QFileInfo::exists(orphanPath));
    }

    // --- Milestone 3: Synchronized Lyrics, Visualizer Modes, Notifications & Reduced Motion ---

    void milestone3LyricsParserSidecarAndSettingsPersistence() {
        // Parse multi-timestamp LRC with [offset] header and sort chronologically.
        const QString lrc = QStringLiteral(
            "[ar:Aster]\n"
            "[offset:500]\n"
            "[00:05.00][00:20.00]Repeated chorus\n"
            "[00:01.00]Opening verse\n");
        const LoadedLyrics parsed = LyricsParser::parseText(lrc, QStringLiteral("sidecar"));
        QVERIFY(parsed.synced);
        QCOMPARE(parsed.lines.size(), 3);
        QCOMPARE(parsed.lines[0].text, QString("Opening verse"));
        QCOMPARE(parsed.lines[0].timeSeconds, 1.5);
        QCOMPARE(parsed.lines[1].text, QString("Repeated chorus"));
        QCOMPARE(parsed.lines[1].timeSeconds, 5.5);
        QCOMPARE(parsed.lines[2].timeSeconds, 20.5);

        // LyricsModel updates activeIndex cleanly as position advances.
        LyricsModel model;
        model.setLyrics(parsed);
        model.updatePosition(0.5);
        QCOMPARE(model.activeIndex(), -1);
        model.updatePosition(2.0);
        QCOMPARE(model.activeIndex(), 0);
        model.updatePosition(6.0);
        QCOMPARE(model.activeIndex(), 1);
        QCOMPARE(model.previousLine(), QString("Opening verse"));
        QCOMPARE(model.activeLine(), QString("Repeated chorus"));
        QCOMPARE(model.nextLine(), QString("Repeated chorus"));
        model.updatePosition(22.0);
        QCOMPARE(model.activeIndex(), 2);

        // Sidecar .lrc discovery + persistence of notifications, reducedMotion, visualizerMode.
        QTemporaryDir dataDir;
        QTemporaryDir musicDir;
        QVERIFY(writeSineWav(musicDir.filePath("starlight.wav"), 440.0, 0.5));
        QVERIFY(write(musicDir.filePath("starlight.lrc"), "[00:00.10]Hello starlight\n[00:02.00]Second line\n"));

        {
            Backend backend(dataDir.path(), true, false, new FakeFilePicker({}));
            backend.scanFolder(musicDir.path());
            QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 1, 5000);
            backend.playLibraryTrack(backend.tracksModel()->trackIdAt(0));
            QVERIFY(backend.lyricsModel()->hasLyrics());
            QVERIFY(backend.lyricsModel()->synced());
            QCOMPARE(backend.lyricsModel()->rowCount(), 2);

            backend.setNotificationsEnabled(false);
            backend.setReducedMotion(true);
            backend.setVisualizerMode(4);
            backend.stopPlayback();
        }

        Backend restored(dataDir.path(), true, false, new FakeFilePicker({}));
        QCOMPARE(restored.notificationsEnabled(), false);
        QCOMPARE(restored.reducedMotion(), true);
        QCOMPARE(restored.visualizerMode(), 4);
        QVERIFY(QFile::exists(":/shaders/nebula.frag.qsb"));
        QVERIFY(QFile::exists(":/shaders/tunnel.frag.qsb"));
    }

    // --- Theme & Translator (Omarchy Shared Contracts) ---

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json",
                      R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void homePreferencesPersistAndRejectInvalidData() {
        QTemporaryDir dir;
        const QString path = dir.filePath("home.sqlite");
        QString error;
        QVariantMap defaults;
        {
            Database db;
            QVERIFY2(db.open(path, &error), qPrintable(error));
            defaults = db.homePreferences();
            QCOMPARE(defaults.value("version").toInt(), 3);
            QStringList visible;
            for (const QVariant &entry : defaults.value("sections").toList())
                if (entry.toMap().value("visible").toBool())
                    visible << entry.toMap().value("id").toString();
            QCOMPARE(visible, (QStringList{"continue", "mixes", "recent", "added", "dailyMix", "discover"}));
            QVariantMap changed = defaults;
            QVariantList sections = changed.value("sections").toList();
            // Continue listening is always pinned at index 0; move a movable section instead.
            QVariantMap movable = sections.takeAt(1).toMap();
            movable["visible"] = false;
            movable["pinned"] = true;
            sections.append(movable);
            changed["sections"] = sections;
            changed["density"] = "compact";
            QVERIFY2(db.saveHomePreferences(changed, &error), qPrintable(error));
            QVariantMap invalid = changed;
            invalid["version"] = 4;
            QVERIFY(!db.saveHomePreferences(invalid, &error));
            QCOMPARE(db.homePreferences(), changed);
            QVariantMap legacy = changed;
            legacy["version"] = 1;
            QVariantList oldSections = legacy["sections"].toList();
            for (int i = oldSections.size() - 1; i >= 0; --i)
                if (oldSections[i].toMap().value("id").toString().endsWith("Albums")
                    || oldSections[i].toMap().value("id").toString() == "dailyMix")
                    oldSections.removeAt(i);
            legacy["sections"] = oldSections;
            QVERIFY(db.saveHomePreferences(legacy, &error));
            const QVariantMap migrated = db.homePreferences();
            QCOMPARE(migrated.value("version").toInt(), 3);
            QCOMPARE(migrated.value("density").toString(), QString("compact"));
            QCOMPARE(migrated.value("sections").toList().size(), oldSections.size() + 4);
            for (const QVariant &entry : migrated.value("sections").toList()) {
                const QVariantMap section = entry.toMap();
                if (section.value("id") == "suggestedAlbums")
                    QVERIFY(!section.value("visible").toBool());
                else if (section.value("id") == "dailyMix" || section.value("id").toString().endsWith("Albums"))
                    QVERIFY(section.value("visible").toBool());
            }
            QVariantList hidden = defaults.value("sections").toList();
            for (QVariant &entry : hidden) {
                QVariantMap section = entry.toMap();
                section["visible"] = false;
                entry = section;
            }
            for (int i = hidden.size() - 1; i >= 0; --i)
                if (hidden[i].toMap().value("id") == "milestones" || hidden[i].toMap().value("id") == "genres"
                    || hidden[i].toMap().value("id") == "dailyMix")
                    hidden.removeAt(i);
            legacy["sections"] = hidden;
            QVERIFY(db.saveHomePreferences(legacy, &error));
            const auto migratedHidden = db.homePreferences().value("sections").toList();
            bool foundMilestones = false;
            bool foundGenres = false;
            for (const QVariant &entry : migratedHidden) {
                const auto section = entry.toMap();
                if (section.value("id") == "milestones") foundMilestones = true;
                if (section.value("id") == "genres") foundGenres = true;
                QCOMPARE(section.value("visible").toBool(), false);
            }
            QVERIFY(foundMilestones);
            QVERIFY(foundGenres);
        }
        {
            Database db;
            QVERIFY2(db.open(path, &error), qPrintable(error));
            QCOMPARE(db.homePreferences().value("density").toString(), QString("compact"));
        }
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        QCOMPARE(sqlite3_exec(sql, "UPDATE home_preferences SET data = '{bad' WHERE id = 1", nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(sql);
        Database db;
        QVERIFY2(db.open(path, &error), qPrintable(error));
        QCOMPARE(db.homePreferences(), defaults);
    }

    void homeWorkerQueriesOnlyVisibleSections() {
        QTemporaryDir dir;
        Backend backend(dir.path(), true, false);
        const QVariantMap defaults = backend.homePreferences();
        const int queueSize = backend.queueModel()->rowCount();
        // Hide mixes too so default non-favorite shelves do not touch favorites table.
        QVariantMap noMixesPrefs = defaults;
        {
            QVariantList secs = noMixesPrefs["sections"].toList();
            for (QVariant &entry : secs) {
                QVariantMap s = entry.toMap();
                if (s["id"] == "mixes") s["visible"] = false;
                entry = s;
            }
            noMixesPrefs["sections"] = secs;
        }
        QVERIFY(backend.setHomePreferences(noMixesPrefs));
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(backend.database().path().toUtf8().constData(), &sql), SQLITE_OK);
        QCOMPARE(sqlite3_exec(sql, "ALTER TABLE favorites RENAME TO hidden_favorites", nullptr, nullptr, nullptr), SQLITE_OK);
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        const QVariantMap focused = backend.homeRecommendations();
        for (const QString key : {"recent", "added", "added_today", "added_week", "added_month", "dailyMix", "discover"})
            QVERIFY2(focused.contains(key), qPrintable(key));
        for (const QString key : {"mixes", "favorites", "forgotten", "rotation", "onThisDay", "unplayedAlbums", "favoriteAlbums", "genres", "milestones"})
            QVERIFY2(!focused.contains(key), qPrintable(key));

        QVariantMap prefs = defaults;
        QVariantList sections = prefs["sections"].toList();
        for (QVariant &entry : sections) {
            QVariantMap section = entry.toMap();
            section["visible"] = section["id"] == "favorites";
            entry = section;
        }
        prefs["sections"] = sections;
        QVERIFY(backend.setHomePreferences(prefs));
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("error"));
        QVERIFY(backend.setHomePreferences(noMixesPrefs));
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QVERIFY(!backend.homeRecommendations().contains("favorites"));
        QVERIFY(backend.errorMessage().isEmpty());

        // A preference change while a job is in flight must discard its result.
        backend.requestHomeRecommendations();
        QVERIFY(backend.setHomePreferences(prefs));
        QVERIFY(backend.setHomePreferences(noMixesPrefs));
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QVERIFY(backend.homeRecommendations().contains("dailyMix"));
        QVERIFY(!backend.homeRecommendations().contains("favorites"));
        for (QVariant &entry : sections) {
            QVariantMap section = entry.toMap();
            section["visible"] = false;
            entry = section;
        }
        prefs["sections"] = sections;
        QVERIFY(backend.setHomePreferences(prefs));
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        for (const QString key : {"recent", "added", "added_today", "dailyMix", "discover", "milestones", "genres"})
            QVERIFY(!backend.homeRecommendations().contains(key));
        QCOMPARE(backend.queueModel()->rowCount(), queueSize);
        backend.resetHomePreferences();
        QCOMPARE(backend.homePreferences(), defaults);
        sqlite3_close(sql);
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    // --- Real Window UI Test ---

    void homeTimezoneChangesInvalidateSnapshots() {
        const bool hadTz = qEnvironmentVariableIsSet("TZ");
        const QByteArray oldTz = qgetenv("TZ");
        const auto restoreTz = qScopeGuard([&] {
            if (hadTz) qputenv("TZ", oldTz); else qunsetenv("TZ");
            tzset();
        });
        const QTimeZone utc("Etc/UTC");
        const QTimeZone west("Etc/GMT+1");
        const QTimeZone east("Etc/GMT-1");
        if (!utc.isValid() || !west.isValid() || !east.isValid())
            QSKIP("Required time zones are unavailable");
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const QDate utcDate = QDateTime::fromSecsSinceEpoch(now, utc).date();
        const QTimeZone other = QDateTime::fromSecsSinceEpoch(now, west).date() == utcDate ? west : east;
        if (QDateTime::fromSecsSinceEpoch(now, other).date() != utcDate)
            QSKIP("Could not select two zones on the same local date");
        qputenv("TZ", utc.id());
        tzset();
        if (QTimeZone::systemTimeZone().id() != utc.id())
            QSKIP("System time zone cannot be changed through TZ on this platform");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Backend backend(dir.path(), true, false);
        QSignalSpy changed(&backend, &Backend::homeRecommendationsChanged);
        backend.requestHomeRecommendations();
        qputenv("TZ", other.id());
        tzset();
        if (QTimeZone::systemTimeZone().id() != other.id())
            QSKIP("System time zone changes are not observable on this platform");
        // The worker completion is delivered only after this thread returns to
        // the event loop, so the first result must never be published.
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(changed.size(), 1);
        QCOMPARE(backend.homeRecommendations().value("_timeZone").toString(), QString::fromUtf8(other.id()));
        qputenv("TZ", utc.id());
        tzset();
        backend.checkHomeCalendar(); // same path as the periodic timer
        QCOMPARE(backend.homeRecommendationsState(), QString("loading"));
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(changed.size(), 2);
        QCOMPARE(backend.homeRecommendations().value("_timeZone").toString(), QString::fromUtf8(utc.id()));
    }

    void homeTrackCandidateBudgetCoversDisplayedOverlap() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir().mkpath(dir.filePath("data")));
        Database db;
        QString error;
        const QString path = dir.filePath("data/omelody.sqlite3");
        QVERIFY2(db.open(path, &error), qPrintable(error));
        QVector<Track> tracks;
        for (int i = 0; i < 60; ++i) {
            Track track;
            track.path = dir.filePath(QString("music/%1.wav").arg(i));
            track.title = QString::number(i);
            tracks.append(track);
        }
        QVERIFY2(db.reconcileSource(dir.filePath("music"), tracks, &error).id > 0, qPrintable(error));
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        const char *setup = R"SQL(
            UPDATE tracks SET added_at = unixepoch(), last_played_at = NULL;
            UPDATE tracks SET last_played_at = unixepoch() WHERE id BETWEEN 55 AND 60;
            UPDATE tracks SET last_played_at = 1 WHERE id BETWEEN 49 AND 54;
            INSERT INTO favorites(track_id, added_at) SELECT id, 1 FROM tracks;
            INSERT INTO play_history(track_id, played_at)
                SELECT id, unixepoch() FROM tracks WHERE id BETWEEN 43 AND 48;
        )SQL";
        QCOMPARE(sqlite3_exec(sql, setup, nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(sql);
        Backend backend(dir.filePath("data"), true, false);
        QVariantMap preferences = backend.homePreferences();
        const QVariantList original = preferences.value("sections").toList();
        QVariantList sections;
        const QStringList order{"recent", "forgotten", "rotation", "added", "favorites"};
        for (const QString &id : order) {
            for (const QVariant &entry : original) {
                QVariantMap section = entry.toMap();
                if (section.value("id").toString() != id)
                    continue;
                section["visible"] = true;
                section["pinned"] = false;
                sections.append(section);
            }
        }
        for (const QVariant &entry : original) {
            QVariantMap section = entry.toMap();
            if (order.contains(section.value("id").toString()))
                continue;
            section["visible"] = false;
            section["pinned"] = false;
            sections.append(section);
        }
        preferences["sections"] = sections;
        QVERIFY(backend.setHomePreferences(preferences));
        Translator translator(dir.filePath("language"));
        Theme theme(dir.path());
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(5))));
        QTRY_VERIFY(item(window->contentItem(), "homeView"));
        auto *home = item(window->contentItem(), "homeView");
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(backend.homeRecommendations().value("favorites").toList().size(), 53);
        const auto ids = [home](const char *property) {
            QSet<qint64> result;
            for (const QVariant &entry : home->property(property).toList())
                result.insert(entry.toMap().value("id").toLongLong());
            return result;
        };
        QCOMPARE(ids("recent"), (QSet<qint64>{55, 56, 57, 58, 59, 60}));
        QCOMPARE(ids("forgotten"), (QSet<qint64>{49, 50, 51, 52, 53, 54}));
        QCOMPARE(ids("rotationTracks"), (QSet<qint64>{43, 44, 45, 46, 47, 48}));
        QCOMPARE(ids("added"), (QSet<qint64>{37, 38, 39, 40, 41, 42}));
        // The first 24 favorite candidates are all claimed. The next six
        // must still fill the later shelf rather than producing an empty state.
        QCOMPARE(ids("favorites"), (QSet<qint64>{31, 32, 33, 34, 35, 36}));
        const int queueSize = backend.queueModel()->rowCount();
        QSignalSpy queueResets(backend.queueModel(), &QAbstractItemModel::modelReset);

        // A hidden shelf must not claim anything; a pinned shelf moves ahead
        // of the others without changing stored order or the playback queue.
        for (QVariant &entry : sections) {
            QVariantMap section = entry.toMap();
            if (section.value("id").toString() == "recent")
                section["visible"] = false;
            if (section.value("id").toString() == "favorites")
                section["pinned"] = true;
            entry = section;
        }
        preferences["sections"] = sections;
        QVERIFY(backend.setHomePreferences(preferences));
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(ids("favorites"), (QSet<qint64>{55, 56, 57, 58, 59, 60}));
        QVERIFY(ids("recent").isEmpty());
        QCOMPARE(ids("forgotten"), (QSet<qint64>{49, 50, 51, 52, 53, 54}));
        QCOMPARE(backend.queueModel()->rowCount(), queueSize);
        QCOMPARE(queueResets.count(), 0);
    }

    void homeRecentlyAddedDeduplicatesBeyondFirst24Candidates() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        QVERIFY(QDir().mkpath(dir.filePath("data")));
        Database db;
        QString error;
        const QString path = dir.filePath("data/omelody.sqlite3");
        QVERIFY2(db.open(path, &error), qPrintable(error));
        QVector<Track> tracks;
        QVERIFY(QDir().mkpath(dir.filePath("music")));
        for (int i = 1; i <= 25; ++i) {
            Track track;
            track.path = dir.filePath(QString("music/%1.wav").arg(i));
            track.title = QString::number(i);
            tracks.append(track);
        }
        QVERIFY2(db.reconcileSource(dir.filePath("music"), tracks, &error).id > 0, qPrintable(error));

        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &sql), SQLITE_OK);
        const auto closeSql = qScopeGuard([&] { sqlite3_close(sql); });
        // Equal import times make descending IDs the deterministic candidate order.
        // The four earlier shelves consume IDs 25..2, leaving ID 1 eligible.
        const char *setup = R"SQL(
            UPDATE tracks SET added_at = unixepoch(), last_played_at = NULL;
            UPDATE tracks SET last_played_at = unixepoch() WHERE id BETWEEN 20 AND 25;
            UPDATE tracks SET last_played_at = 1 WHERE id BETWEEN 14 AND 19;
            INSERT INTO favorites(track_id) SELECT id FROM tracks WHERE id BETWEEN 8 AND 19;
            INSERT INTO play_history(track_id, played_at)
                SELECT id, unixepoch() FROM tracks WHERE id BETWEEN 2 AND 7;
        )SQL";
        QCOMPARE(sqlite3_exec(sql, setup, nullptr, nullptr, nullptr), SQLITE_OK);
        const QDate today = QDate::currentDate();
        QDate past(today.year() - 1, today.month(), today.day());
        if (!past.isValid())
            past = QDate(today.year() - 4, today.month(), today.day());
        const qint64 historicalPlay = past.startOfDay(QTimeZone::systemTimeZone()).toSecsSinceEpoch() + 3600;
        const QByteArray historySql = QByteArray("INSERT INTO play_history(track_id, played_at) VALUES(25,")
                                      + QByteArray::number(historicalPlay) + ")";
        QCOMPARE(sqlite3_exec(sql, historySql.constData(), nullptr, nullptr, nullptr), SQLITE_OK);

        Backend backend(dir.path() + "/data", true, false);
        QVariantMap preferences = backend.homePreferences();
        const QVariantList original = preferences.value("sections").toList();
        QVariantList sections;
        for (const QString &id : {QStringLiteral("recent"), QStringLiteral("onThisDay"), QStringLiteral("forgotten"),
                                  QStringLiteral("favorites"), QStringLiteral("rotation"),
                                  QStringLiteral("added")}) {
            for (const QVariant &entry : original) {
                QVariantMap section = entry.toMap();
                if (section.value("id").toString() == id) {
                    section["visible"] = true;
                    section["pinned"] = false;
                    sections.append(section);
                }
            }
        }
        for (const QVariant &entry : original) {
            QVariantMap section = entry.toMap();
            const QString id = section.value("id").toString();
            if (id != "recent" && id != "onThisDay" && id != "forgotten" && id != "favorites"
                && id != "rotation" && id != "added") {
                section["visible"] = false;
                section["pinned"] = false;
                sections.append(section);
            }
        }
        preferences["sections"] = sections;
        QVERIFY(backend.setHomePreferences(preferences));

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(5))));
        QTRY_VERIFY(item(window->contentItem(), "homeView"));
        auto *home = item(window->contentItem(), "homeView");
        QTRY_VERIFY(backend.homeRecommendations().contains("added_today"));
        const int queueSize = backend.queueModel()->rowCount();
        QSignalSpy queueInserts(backend.queueModel(), &QAbstractItemModel::rowsInserted);
        QSignalSpy queueRemovals(backend.queueModel(), &QAbstractItemModel::rowsRemoved);
        backend.setGenreFilter("Rock");
        QVERIFY(QMetaObject::invokeMethod(home, "browseRequested"));
        QVERIFY(backend.genreFilter().isEmpty());
        QCOMPARE(backend.smartFilter(), QString("all"));
        backend.setGenreFilter("Rock");
        backend.setSearchQuery("track");
        QVERIFY(backend.genreFilter().isEmpty());
        QTRY_VERIFY(item(window->contentItem(), "searchGenreNotice"));
        QVERIFY(item(window->contentItem(), "searchGenreNotice")->isVisible());
        backend.clearSearch();
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(5))));
        QTRY_VERIFY(item(window->contentItem(), "homeView"));
        home = item(window->contentItem(), "homeView");
        QCOMPARE(backend.homeRecommendations().value("added_today").toList().size(), 25);
        QTRY_COMPARE_WITH_TIMEOUT(home->property("recent").toList().size(), 6, 5000);
        QCOMPARE(backend.homeRecommendations().value("onThisDay").toList().size(), 1);
        QCOMPARE(home->property("onThisDay").toList().size(), 0);
        auto *onThisDayEmpty = item(window->contentItem(), "homeEmpty_onThisDay");
        QVERIFY(onThisDayEmpty && onThisDayEmpty->isVisible());
        QCOMPARE(onThisDayEmpty->property("text").toString(),
                 QString("Items in this selection are already shown in earlier Home sections."));
        QCOMPARE(home->property("forgotten").toList().size(), 6);
        QCOMPARE(home->property("favorites").toList().size(), 6);
        QCOMPARE(home->property("rotationTracks").toList().size(), 6);
        const QMap<QString, QString> reasons = {
            {"recent", "Recently recorded play"},
            {"added", "Recently added with a known import date"},
            {"favorites", "Saved as a favorite"},
            {"forgotten", "Favorite last played over 30 days ago"},
            {"rotation", "Recorded plays in the last 30 days"},
            {"discover", "Few or no recorded plays"},
            {"dailyMix", "Selected for today's deterministic Daily Mix"},
            {"onThisDay", "Recorded play on this date in a previous year"},
            {"unplayedAlbums", "No recorded plays in this album group"},
            {"favoriteAlbums", "Contains a favorite track"},
            {"suggestedAlbums", "Shares a library artist group with an album containing a favorite track."}
        };
        for (auto it = reasons.cbegin(); it != reasons.cend(); ++it) {
            QVariant reason;
            QVERIFY(QMetaObject::invokeMethod(home, "cardReason", Q_RETURN_ARG(QVariant, reason),
                                              Q_ARG(QVariant, QVariant(it.key()))));
            QCOMPARE(reason.toString(), it.value());
        }
        auto *card = item(window->contentItem(), "homeTrackCard");
        QVERIFY(card);
        QVERIFY(!card->property("reason").toString().isEmpty());
        auto *accessible = QAccessible::queryAccessibleInterface(card);
        QVERIFY(accessible);
        QCOMPARE(accessible->role(), QAccessible::Button);
        QVERIFY(accessible->text(QAccessible::Name).contains(card->property("reason").toString()));
        QVERIFY(card->property("activeFocusOnTab").toBool());
        auto *reasonLabel = item(card, "homeCardReason");
        QVERIFY(reasonLabel);
        QCOMPARE(reasonLabel->property("text"), card->property("reason"));
        QVERIFY(write(dir.filePath("danish-language"), "da\n"));
        Translator danish(dir.filePath("danish-language"));
        for (auto it = reasons.cbegin(); it != reasons.cend(); ++it) {
            const QByteArray source = it.value().toUtf8();
            const QString translated = danish.translate("HomeView", source.constData());
            QVERIFY2(!translated.isEmpty(), source.constData());
            QVERIFY2(translated != it.value(), source.constData());
        }
        for (const QString &period : {QStringLiteral("all"), QStringLiteral("today"),
                                      QStringLiteral("week"), QStringLiteral("month")}) {
            QVERIFY(home->setProperty("addedPeriod", period));
            const QVariantList added = home->property("added").toList();
            QCOMPARE(added.size(), 1);
            QCOMPARE(added.first().toMap().value("title").toString(), QString("1"));
        }
        QCOMPARE(backend.queueModel()->rowCount(), queueSize);
        QCOMPARE(queueInserts.size(), 0);
        QCOMPARE(queueRemovals.size(), 0);
        // Updating a period rebuilds track delegates. Do not retain their
        // pointers across the model change.
        card = item(window->contentItem(), "homeTrackCard");
        QVERIFY(card);
        reasonLabel = item(card, "homeCardReason");
        QVERIFY(reasonLabel);

        auto blend = [](const QColor &front, const QColor &back) {
            const double a = front.alphaF();
            return QColor::fromRgbF(front.redF() * a + back.redF() * (1 - a),
                                    front.greenF() * a + back.greenF() * (1 - a),
                                    front.blueF() * a + back.blueF() * (1 - a));
        };
        auto contrast = [](const QColor &a, const QColor &b) {
            auto luminance = [](const QColor &c) {
                auto linear = [](double x) { return x <= .04045 ? x / 12.92 : std::pow((x + .055) / 1.055, 2.4); };
                return .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
            };
            const double x = luminance(a), y = luminance(b);
            return (std::max(x, y) + .05) / (std::min(x, y) + .05);
        };
        for (const QColor &background : {QColor("#101014"), QColor("#f5f5f2")}) {
            QVERIFY(home->setProperty("appBackground", background));
            QVERIFY(home->setProperty("mutedColor", QColor("#777777")));
            // Deliberately opposite to the base so ignoring alpha gives a
            // dramatically wrong result. Hover uses surface, not panel.
            QColor panel = background.lightness() < 128 ? QColor("#ffffff") : QColor("#000000");
            QColor hover = panel;
            panel.setAlphaF(.12);
            hover.setAlphaF(.42);
            QVERIFY(home->setProperty("panelColor", panel));
            QVERIFY(home->setProperty("surfaceColor", hover));
            const QColor plain = home->property("secondaryText").value<QColor>();
            const QColor panelText = home->property("panelSecondaryText").value<QColor>();
            const QColor hoverText = home->property("surfaceSecondaryText").value<QColor>();
            QVERIFY(contrast(plain, background) >= 4.5);
            QVERIFY(contrast(panelText, blend(panel, background)) >= 4.5);
            QVERIFY(contrast(hoverText, blend(hover, background)) >= 4.5);
            QCOMPARE(reasonLabel->property("color").value<QColor>().rgba(), panelText.rgba());
            const QPoint position = card->mapToScene(QPointF(card->width() / 2, card->height() / 2)).toPoint();
            QTest::mouseMove(window, position);
            QTRY_COMPARE(reasonLabel->property("color").value<QColor>().rgba(), hoverText.rgba());
            QTest::mouseMove(window, QPoint(1, 1));
            QTRY_COMPARE(reasonLabel->property("color").value<QColor>().rgba(), panelText.rgba());
        }

        // Each visible shelf claims tracks in display order.
        auto configure = [&](bool mixVisible, bool continueVisible, bool mixFirst) {
            QVariantList ordered;
            for (const QVariant &entry : original) {
                QVariantMap section = entry.toMap();
                const QString id = section.value("id").toString();
                section["visible"] = id == "added" || (id == "dailyMix" && mixVisible)
                                     || (id == "continue" && continueVisible);
                section["pinned"] = false;
                if (id == "dailyMix" && mixFirst) ordered.prepend(section);
                else ordered.append(section);
            }
            QVariantMap prefs = backend.homePreferences();
            prefs["sections"] = ordered;
            return backend.setHomePreferences(prefs);
        };
        QSignalSpy refreshed(&backend, &Backend::homeRecommendationsChanged);
        QVERIFY(configure(true, false, false));
        QTRY_VERIFY(refreshed.size() > 0);
        const QVariantList addedFirstMix = home->property("dailyMix").toList();
        QCOMPARE(addedFirstMix.size(), 8);
        const QVariantList generated = backend.homeRecommendations().value("dailyMix").toList();
        auto ids = [](const QVariantList &items) {
            QSet<qint64> result;
            for (const QVariant &value : items) result.insert(value.toMap().value("id").toLongLong());
            return result;
        };
        QVERIFY((ids(addedFirstMix) & ids(home->property("added").toList())).isEmpty());
        refreshed.clear();
        QVERIFY(configure(true, false, true));
        QTRY_VERIFY(refreshed.size() > 0);
        const QVariantList stableMix = home->property("dailyMix").toList();
        QCOMPARE(stableMix.size(), 8);
        QCOMPARE(backend.homeRecommendations().value("dailyMix").toList(), generated);
        QVERIFY((ids(stableMix) & ids(home->property("added").toList())).isEmpty());
        refreshed.clear();
        QVERIFY(configure(false, false, true));
        QTRY_VERIFY(refreshed.size() > 0);
        QVERIFY(home->property("dailyMix").toList().isEmpty());
        QVERIFY(!home->property("added").toList().isEmpty());

        const qint64 playingId = stableMix.first().toMap().value("id").toLongLong();
        const Track playingTrack = db.trackById(playingId);
        QVERIFY(writeSineWav(playingTrack.path, 440.0, 20.0));
        backend.playTrack(playingId);
        QTRY_COMPARE(backend.currentTrackId(), playingId);
        refreshed.clear();
        QVERIFY(configure(true, true, false));
        QTRY_VERIFY(refreshed.size() > 0);
        QTRY_VERIFY(!home->property("dailyMix").toList().isEmpty());
        QVERIFY(!ids(home->property("dailyMix").toList()).contains(playingId));
        QVERIFY(!ids(home->property("added").toList()).contains(playingId));
        QVERIFY(home->property("showContinue").toBool());
        refreshed.clear();
        // Continue listening is always pinned at the top, so it keeps priority even if dailyMix is ordered first.
        QVERIFY(configure(true, true, true));
        QTRY_VERIFY(refreshed.size() > 0);
        QVERIFY(!ids(home->property("dailyMix").toList()).contains(playingId));
        QVERIFY(home->property("showContinue").toBool());
        refreshed.clear();
        // Hiding Continue listening allows dailyMix to claim the playing track.
        QVERIFY(configure(true, false, true));
        QTRY_VERIFY(refreshed.size() > 0);
        QTRY_VERIFY(ids(home->property("dailyMix").toList()).contains(playingId));
        QCOMPARE(home->property("dailyMix").toList(), stableMix);
    }

    void homeSuggestedAlbumCardIsAccessibleAndPreservesQueue() {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.filePath("data")));
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Database db;
        QString error;
        QVERIFY(db.open(dir.filePath("data/omelody.sqlite3"), &error));
        QVector<Track> tracks;
        for (const QString &album : {QStringLiteral("Seed"), QStringLiteral("Candidate")}) {
            Track t;
            t.path = "/music/" + album;
            t.title = album;
            t.album = album;
            t.artist = "Singer";
            t.albumArtist = "Various Artists";
            tracks.append(t);
        }
        QVERIFY(db.reconcileSource("/music", tracks, &error).id > 0);
        const qint64 seedId = db.trackByPath("/music/Seed").id;
        QVERIFY(db.toggleFavorite(seedId, nullptr, &error));
        QVERIFY(db.recordPlay(db.trackByPath("/music/Candidate").id, &error));
        Backend backend(dir.filePath("data"), true, false);
        QVariantMap preferences = backend.homePreferences();
        QVariantList sections = preferences["sections"].toList();
        for (QVariant &entry : sections) {
            QVariantMap section = entry.toMap();
            section["visible"] = section["id"] == "suggestedAlbums";
            entry = section;
        }
        preferences["sections"] = sections;
        QVERIFY(backend.setHomePreferences(preferences));
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(5))));
        QTRY_VERIFY(item(window->contentItem(), "homeView"));
        auto *home = item(window->contentItem(), "homeView");
        QTRY_COMPARE(home->property("suggestedAlbums").toList().size(), 1);
        auto *card = item(window->contentItem(), "homeAlbumCard");
        QVERIFY(card && card->isVisible());
        const QString reason = "Shares a library artist group with an album containing a favorite track.";
        QCOMPARE(card->property("reason").toString(), reason);
        auto *accessible = QAccessible::queryAccessibleInterface(card);
        QVERIFY(accessible);
        QCOMPARE(accessible->role(), QAccessible::Button);
        QVERIFY(accessible->text(QAccessible::Name).contains(reason));
        QVERIFY(card->property("activeFocusOnTab").toBool());
        QCOMPARE(item(card, "homeCardReason")->property("text").toString(), reason);
        QSignalSpy requested(home, SIGNAL(albumRequested(QString,QString)));
        backend.enqueueTrack(seedId);
        const int queueSize = backend.queueModel()->rowCount();
        QVERIFY(queueSize > 0);
        QSignalSpy inserts(backend.queueModel(), &QAbstractItemModel::rowsInserted);
        QSignalSpy removals(backend.queueModel(), &QAbstractItemModel::rowsRemoved);
        QVERIFY(QMetaObject::invokeMethod(card, "activate"));
        QCOMPARE(requested.size(), 1);
        QCOMPARE(requested[0][0].toString(), QString("Candidate"));
        QCOMPARE(requested[0][1].toString(), QString("Various Artists"));
        QCOMPARE(backend.queueModel()->rowCount(), queueSize);
        QCOMPARE(inserts.size(), 0);
        QCOMPARE(removals.size(), 0);
        QVERIFY(write(dir.filePath("danish-language"), "da\n"));
        Translator danish(dir.filePath("danish-language"));
        for (const char *text : {
                 "Albums sharing a library artist group with a favorite track",
                 "Shares a library artist group with an album containing a favorite track.",
                 "Uses the exact library artist grouping of an album containing a favorite track. The grouping uses album artist when present, otherwise track artist. Compilation groups may include unrelated performers.",
                 "No eligible albums share a library artist group with an album containing a favorite track."}) {
            const QString translated = danish.translate("HomeView", text);
            QVERIFY(!translated.isEmpty());
            QVERIFY(translated != QString::fromUtf8(text));
        }
    }

    void statusBannerExpiresButErrorsRemain() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(dir.path() + "/data", true, false);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());

        backend.pruneArtworkCache();
        QVERIFY(!backend.statusMessage().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(backend.statusMessage().isEmpty(), 7000);

        backend.pruneArtworkCache();
        backend.importYoutubePlaylist("https://evil.example/playlist?list=x", "Test", dir.path());
        const QString error = backend.errorMessage();
        QVERIFY(!error.isEmpty());
        QTest::qWait(5500);
        QCOMPARE(backend.errorMessage(), error);
        backend.dismissMessages();
    }

    void windowLoadsScansPlaysAndAnswersTheKeyboard() {
        QTemporaryDir dir;
        QTemporaryDir musicDir;
        // Use a 15-second fixture so real-time fakesink playback cannot hit EOS
        // while the test exercises ~100 lines of UI and async Home assertions.
        QVERIFY(writeSineWav(musicDir.filePath("sunrise.wav"), 440.0, 15.0));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path() + "/data", true /* fakeAudio */, false /* noMpris */,
                        new FakeFilePicker(musicDir.path()));
        QVariantMap fullPreferences = backend.homePreferences();
        QVariantList fullSections = fullPreferences["sections"].toList();
        for (QVariant &entry : fullSections) {
            QVariantMap section = entry.toMap();
            section["visible"] = true;
            entry = section;
        }
        fullPreferences["sections"] = fullSections;
        QVERIFY(backend.setHomePreferences(fullPreferences));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *sidebar = item(window->contentItem(), "librarySidebar");
        auto *sidebarToggle = item(window->contentItem(), "sidebarToggle");
        QVERIFY(sidebar && sidebarToggle);
        const qreal expandedWidth = sidebar->width();
        QVERIFY(expandedWidth > 100);
        QVERIFY(QMetaObject::invokeMethod(sidebarToggle, "click"));
        QTRY_VERIFY(window->property("sidebarCollapsed").toBool());
        QVERIFY(!sidebarToggle->property("active").toBool());
        QVERIFY(!sidebarToggle->hasActiveFocus());
        QTRY_COMPARE(sidebar->width(), 64.0);
        auto *collapsedLogo = item(window->contentItem(), "collapsedSidebarLogo");
        QVERIFY(collapsedLogo && collapsedLogo->isVisible());
        QTRY_VERIFY(std::abs(sidebarToggle->mapToItem(sidebar, QPointF(sidebarToggle->width() / 2, 0)).x()
                             - sidebar->width() / 2) < 1.0);
        QVERIFY(std::abs(collapsedLogo->mapToItem(sidebar, QPointF(collapsedLogo->width() / 2, 0)).x()
                         - sidebar->width() / 2) < 1.0);
        auto *nav = item(window->contentItem(), "sidebarNav_0");
        QVERIFY(nav && nav->isVisible());
        auto *accessibleNav = QAccessible::queryAccessibleInterface(nav);
        QVERIFY(accessibleNav);
        QCOMPARE(accessibleNav->text(QAccessible::Name), QString("All songs"));
        QVERIFY(QMetaObject::invokeMethod(sidebarToggle, "click"));
        QTRY_VERIFY(!window->property("sidebarCollapsed").toBool());
        QTRY_COMPARE(sidebar->width(), expandedWidth);

        // Fresh profile opens the First-Run Setup Walkthrough; Escape completes and dismisses it.
        auto *onboardingSheet = item(window->contentItem(), "onboardingSheet");
        QVERIFY(onboardingSheet);
        QTRY_VERIFY(onboardingSheet->isVisible());
        QCOMPARE(backend.onboardingCompleted(), false);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!onboardingSheet->isVisible());
        QCOMPARE(backend.onboardingCompleted(), true);

        // Trigger folder pick via injected FakeFilePicker and wait for background scan.
        backend.chooseFolder();
        QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 1, 5000);
        QTRY_VERIFY(item(window->contentItem(), "homeView"));
        auto *home = item(window->contentItem(), "homeView");
        QTRY_COMPARE(home->property("added").toList().size(), 1);
        QVERIFY(home->property("dailyMix").toList().isEmpty());
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        auto *recentEmpty = item(window->contentItem(), "homeEmpty_recent");
        auto *milestones = item(window->contentItem(), "homeMilestones");
        QVERIFY(milestones && milestones->isVisible());
        auto *starts = item(window->contentItem(), "homeMilestoneStarts");
        auto *time = item(window->contentItem(), "homeMilestoneTime");
        QVERIFY(starts && time);
        QCOMPARE(starts->property("text").toString(), QString("Play starts: 0 / 1"));
        QCOMPARE(time->property("text").toString(), QString("Measured minutes: 0 / 1"));
        auto *startsBar = item(window->contentItem(), "homeMilestoneStartsProgress");
        auto *timeBar = item(window->contentItem(), "homeMilestoneTimeProgress");
        QVERIFY(startsBar && timeBar);
        auto *startsAccessible = QAccessible::queryAccessibleInterface(startsBar);
        auto *timeAccessible = QAccessible::queryAccessibleInterface(timeBar);
        QVERIFY(startsAccessible && timeAccessible);
        QCOMPARE(startsAccessible->text(QAccessible::Name), starts->property("text").toString());
        QCOMPARE(timeAccessible->text(QAccessible::Name), time->property("text").toString());
        QCOMPARE(timeBar->property("to").toDouble(), 1.0);
        sqlite3 *milestoneSql = nullptr;
        QCOMPARE(sqlite3_open(backend.database().path().toUtf8().constData(), &milestoneSql), SQLITE_OK);
        QCOMPARE(sqlite3_exec(milestoneSql,
            "WITH RECURSIVE n(x) AS (VALUES(1) UNION ALL SELECT x+1 FROM n WHERE x<999) "
            "INSERT INTO play_history(track_id, played_at, listened_ms) SELECT (SELECT id FROM tracks LIMIT 1), 1, CASE WHEN x=1 THEN 359999999 ELSE 0 END FROM n",
            nullptr, nullptr, nullptr), SQLITE_OK);
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(starts->property("text").toString(), QString("Play starts: 999 / 1,000"));
        QCOMPARE(time->property("text").toString(), QString("Measured minutes: 5,999 / 6,000"));
        QCOMPARE(timeBar->property("to").toDouble(), 6000.0);
        QCOMPARE(sqlite3_exec(milestoneSql, "UPDATE play_history SET listened_ms=360000000 WHERE listened_ms=359999999; INSERT INTO play_history(track_id,played_at,listened_ms) SELECT id,1,0 FROM tracks LIMIT 1", nullptr, nullptr, nullptr), SQLITE_OK);
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(starts->property("text").toString(), QString("Play starts: 1,000 — final milestone reached"));
        QCOMPARE(time->property("text").toString(), QString("Measured minutes: 6,000 — final milestone reached"));
        QCOMPARE(sqlite3_exec(milestoneSql, "UPDATE play_history SET listened_ms=360060000 WHERE listened_ms=360000000; INSERT INTO play_history(track_id,played_at,listened_ms) SELECT id,1,0 FROM tracks LIMIT 1", nullptr, nullptr, nullptr), SQLITE_OK);
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(starts->property("text").toString(), QString("Play starts: 1,001 — final milestone reached"));
        QCOMPARE(time->property("text").toString(), QString("Measured minutes: 6,001 — final milestone reached"));
        QCOMPARE(sqlite3_exec(milestoneSql, "DELETE FROM play_history", nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(milestoneSql);
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QVERIFY(recentEmpty && recentEmpty->isVisible());
        QCOMPARE(recentEmpty->property("text").toString(), QString("No recorded listening history yet."));
        auto *favoritesEmpty = item(window->contentItem(), "homeEmpty_favorites");
        QVERIFY(favoritesEmpty && favoritesEmpty->isVisible());
        QCOMPARE(favoritesEmpty->property("text").toString(), QString("No favorite tracks yet."));
        auto *trackCard = item(window->contentItem(), "homeTrackCard");
        QVERIFY(trackCard && trackCard->isVisible());
        backend.requestHomeRecommendations();
        QCOMPARE(backend.homeRecommendationsState(), QString("loading"));
        QVERIFY(milestones->isVisible());
        QVERIFY(recentEmpty->isVisible());
        QVERIFY(trackCard->isVisible());
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QVERIFY(recentEmpty->isVisible());
        trackCard = item(window->contentItem(), "homeTrackCard");
        QVERIFY(trackCard && trackCard->isVisible());

        // A failed snapshot must not expose stale cards, and a successful retry
        // clears its own banner but never an error reported by another feature.
        const QString dbPath = dir.filePath("data/omelody.sqlite3");
        const QString heldDbPath = dbPath + ".held";
        QVERIFY(QFile::rename(dbPath, heldDbPath));
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("error"));
        QVERIFY(!trackCard->isVisible());
        QVERIFY(backend.errorMessage().contains("Could not load Home recommendations"));
        QVERIFY(QFile::rename(heldDbPath, dbPath));
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QVERIFY(backend.errorMessage().isEmpty());
        trackCard = item(window->contentItem(), "homeTrackCard");
        QVERIFY(trackCard && trackCard->isVisible());

        QVERIFY(QFile::rename(dbPath, heldDbPath));
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("error"));
        QVERIFY(!trackCard->isVisible());
        backend.importYoutubePlaylist("https://evil.example/playlist?list=x", "Test", musicDir.path());
        const QString unrelatedError = backend.errorMessage();
        QVERIFY(!unrelatedError.isEmpty());
        QVERIFY(!unrelatedError.contains("Could not load Home recommendations"));
        QVERIFY(QFile::rename(heldDbPath, dbPath));
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(backend.errorMessage(), unrelatedError);
        backend.dismissMessages();

        // Hidden is distinct from an empty snapshot, even at narrow widths.
        const QVariantMap savedPreferences = backend.homePreferences();
        QVariantMap hiddenPreferences = savedPreferences;
        QVariantList hiddenSections = hiddenPreferences.value("sections").toList();
        for (QVariant &entry : hiddenSections) {
            QVariantMap section = entry.toMap();
            section["visible"] = false;
            entry = section;
        }
        hiddenPreferences["sections"] = hiddenSections;
        QVERIFY(backend.setHomePreferences(hiddenPreferences));
        window->setWidth(360);
        auto *allHidden = item(window->contentItem(), "homeAllHidden");
        QVERIFY(allHidden && allHidden->isVisible());
        auto *showCustomization = item(window->contentItem(), "homeShowCustomization");
        QVERIFY(showCustomization && showCustomization->isVisible());
        QVERIFY(QMetaObject::invokeMethod(showCustomization, "click"));
        QVERIFY(home->property("customizing").toBool());
        QVERIFY(home->setProperty("customizing", false));
        QVERIFY(backend.setHomePreferences(savedPreferences));
        window->setWidth(1000);
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QTRY_COMPARE(home->property("added").toList().size(), 1);
        auto *period = item(window->contentItem(), "homeAddedPeriod");
        QVERIFY(period);
        QVERIFY(period->isVisible());
        QCOMPARE(period->property("currentIndex").toInt(), 0);
        for (int width : {780, 1220}) {
            window->setWidth(width);
            QCoreApplication::processEvents();
            QVERIFY(period->width() >= period->property("implicitWidth").toDouble());
        }
        window->setWidth(1000);
        QVERIFY(home->setProperty("addedPeriod", "today"));
        QCOMPARE(period->property("currentIndex").toInt(), 1);
        QTRY_COMPARE(home->property("added").toList().size(), 1);
        QVERIFY(home->setProperty("addedPeriod", "all"));
        const QVariantList initialMix = home->property("dailyMix").toList();
        QVERIFY(initialMix.isEmpty());
        QCOMPARE(home->property("added").toList().size(), 1);
        QVERIFY(home->property("discovery").toList().isEmpty());
        QSignalSpy recommendationsChanged(&backend, &Backend::homeRecommendationsChanged);
        backend.requestHomeRecommendations();
        QTRY_VERIFY_WITH_TIMEOUT(recommendationsChanged.count() > 0, 5000);
        QCOMPARE(home->property("dailyMix").toList(), initialMix);
        QVERIFY(!backend.hasCurrentTrack());
        auto *playerFavorite = item(window->contentItem(), "playerFavoriteButton");
        QVERIFY(playerFavorite);
        QVERIFY(!playerFavorite->isEnabled());
        QCOMPARE(window->property("currentView").toInt(), 5);
        const QVariantList discovery = backend.homeTracks("discover");
        QCOMPARE(discovery.size(), 1);
        QCOMPARE(discovery.first().toMap().value("title").toString(), QString("sunrise"));
        QVERIFY(backend.homeTracks("recent").isEmpty());
        QVERIFY(backend.homeTracks("unknown").isEmpty());

        // A pinned mix precedes Recently added even if stored later.
        QVariantMap mixPinned = backend.homePreferences();
        QVariantList mixPinnedSections = mixPinned.value("sections").toList();
        for (QVariant &entry : mixPinnedSections) {
            QVariantMap section = entry.toMap();
            if (section.value("id") == "dailyMix") section["pinned"] = true;
            entry = section;
        }
        mixPinned["sections"] = mixPinnedSections;
        recommendationsChanged.clear();
        QVERIFY(backend.setHomePreferences(mixPinned));
        QTRY_VERIFY(recommendationsChanged.count() > 0);
        QTRY_COMPARE(home->property("dailyMix").toList().size(), 1);
        QVERIFY(home->property("added").toList().isEmpty());
        recommendationsChanged.clear();
        QVERIFY(backend.setHomePreferences(savedPreferences));
        QTRY_VERIFY(recommendationsChanged.count() > 0);
        QTRY_COMPARE(home->property("added").toList().size(), 1);
        QVERIFY(home->property("dailyMix").toList().isEmpty());

        // Customization rebuilds delegates; Continue listening stays pinned at the top
        // while keyboard focus follows movable sections across repeated moves and toggles.
        auto *customize = item(window->contentItem(), "homeCustomizeButton");
        QVERIFY(customize);
        QVERIFY(QMetaObject::invokeMethod(customize, "click"));
        auto *contPin = item(window->contentItem(), "homeSectionPin_continue");
        auto *contUp = item(window->contentItem(), "homeSectionUp_continue");
        auto *contDown = item(window->contentItem(), "homeSectionDown_continue");
        QVERIFY(contPin && contUp && contDown);
        QVERIFY(contPin->property("checked").toBool());
        QVERIFY(!contPin->isEnabled());
        QVERIFY(!contUp->isEnabled());
        QVERIFY(!contDown->isEnabled());
        auto *down = item(window->contentItem(), "homeSectionDown_recent");
        QVERIFY(down);
        down->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(item(window->contentItem(), "homeSectionDown_recent")->hasActiveFocus());
        auto *pin = item(window->contentItem(), "homeSectionPin_recent");
        QVERIFY(pin);
        pin->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(item(window->contentItem(), "homeSectionPin_recent")->hasActiveFocus());
        auto *visible = item(window->contentItem(), "homeSectionVisible_continue");
        QVERIFY(visible);
        visible->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(item(window->contentItem(), "homeSectionVisible_continue")->hasActiveFocus());
        QVERIFY(!backend.hasCurrentTrack());
        // Legacy interleaved storage must edit in the same pinned-first order
        // as Home (with continue always first), without allowing either group to cross its boundary.
        QVariantMap interleaved = savedPreferences;
        QVariantList interleavedSections = interleaved.value("sections").toList();
        for (QVariant &entry : interleavedSections) {
            QVariantMap section = entry.toMap();
            section["pinned"] = section.value("id") == "recent" || section.value("id") == "dailyMix";
            entry = section;
        }
        interleaved["sections"] = interleavedSections;
        QVERIFY(backend.setHomePreferences(interleaved));
        const int previousWidth = window->width();
        const int previousHeight = window->height();
        window->resize(780, 560);
        auto editorItem = [&](const char *name) { return item(window->contentItem(), name); };
        auto *homeScroller = editorItem("homeScroller");
        QVERIFY(homeScroller);
        auto focusedControlInViewport = [&](const char *name) {
            auto *control = editorItem(name);
            if (!control || !control->hasActiveFocus()) return false;
            const qreal top = control->mapToItem(homeScroller, QPointF()).y();
            return top >= -0.5 && top + control->height() <= homeScroller->height() + 0.5;
        };
        QCoreApplication::processEvents();
        auto rowY = [&](const char *name) { return editorItem(name)->parentItem()->mapToScene(QPointF()).y(); };
        QVERIFY(rowY("homeSectionPin_continue") < rowY("homeSectionPin_recent"));
        QVERIFY(rowY("homeSectionPin_recent") < rowY("homeSectionPin_dailyMix"));
        QVERIFY(!editorItem("homeSectionUp_continue")->isEnabled());
        QVERIFY(!editorItem("homeSectionDown_continue")->isEnabled());
        QVERIFY(!editorItem("homeSectionUp_recent")->isEnabled());
        QVERIFY(!editorItem("homeSectionDown_dailyMix")->isEnabled());
        const QVariantMap beforeBoundaryMove = backend.homePreferences();
        QVERIFY(QMetaObject::invokeMethod(home, "moveSection", Q_ARG(QVariant, 2), Q_ARG(QVariant, 1)));
        QCOMPARE(backend.homePreferences(), beforeBoundaryMove);
        QSignalSpy queueResets(backend.queueModel(), &QAbstractItemModel::modelReset);
        QSignalSpy queueInserts(backend.queueModel(), &QAbstractItemModel::rowsInserted);
        QSignalSpy queueRemovals(backend.queueModel(), &QAbstractItemModel::rowsRemoved);
        auto *movePinned = editorItem("homeSectionDown_recent");
        movePinned->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(editorItem("homeSectionUp_recent")->hasActiveFocus());
        QTRY_VERIFY(focusedControlInViewport("homeSectionUp_recent"));
        QVERIFY(rowY("homeSectionPin_dailyMix") < rowY("homeSectionPin_recent"));
        auto *unpin = editorItem("homeSectionPin_dailyMix");
        unpin->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(editorItem("homeSectionPin_dailyMix")->hasActiveFocus());
        QTRY_VERIFY(focusedControlInViewport("homeSectionPin_dailyMix"));
        const auto afterUnpin = backend.homePreferences().value("sections").toList();
        QCOMPARE(afterUnpin.at(0).toMap().value("id").toString(), QString("continue"));
        QCOMPARE(afterUnpin.at(1).toMap().value("id").toString(), QString("recent"));
        QCOMPARE(afterUnpin.last().toMap().value("id").toString(), QString("dailyMix"));
        auto *moveUnpinned = editorItem("homeSectionUp_dailyMix");
        moveUnpinned->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(editorItem("homeSectionUp_dailyMix")->hasActiveFocus());
        QTRY_VERIFY(focusedControlInViewport("homeSectionUp_dailyMix"));
        const auto afterUnpinnedMove = backend.homePreferences().value("sections").toList();
        QCOMPARE(afterUnpinnedMove.at(afterUnpinnedMove.size() - 2).toMap().value("id").toString(), QString("dailyMix"));
        editorItem("homeSectionPin_dailyMix")->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(editorItem("homeSectionPin_dailyMix")->hasActiveFocus());
        QTRY_VERIFY(focusedControlInViewport("homeSectionPin_dailyMix"));
        const auto afterRepin = backend.homePreferences().value("sections").toList();
        QCOMPARE(afterRepin.at(0).toMap().value("id").toString(), QString("continue"));
        QCOMPARE(afterRepin.at(2).toMap().value("id").toString(), QString("dailyMix"));
        {
            Database reopened;
            QString error;
            QVERIFY2(reopened.open(dbPath, &error), qPrintable(error));
            QCOMPARE(reopened.homePreferences(), backend.homePreferences());
        }
        QCOMPARE(queueResets.count(), 0);
        QCOMPARE(queueInserts.count(), 0);
        QCOMPARE(queueRemovals.count(), 0);
        window->resize(previousWidth, previousHeight);
        backend.resetHomePreferences();
        QCOMPARE(backend.homePreferences(), Database::defaultHomePreferences());
        QVERIFY(QMetaObject::invokeMethod(customize, "click"));

        // Favorite-change notifications refresh the asynchronous Home data.
        QVariantMap favoriteOnly = backend.homePreferences();
        QVariantList favoriteSections = favoriteOnly.value("sections").toList();
        for (QVariant &entry : favoriteSections) {
            QVariantMap section = entry.toMap();
            const QString id = section.value("id").toString();
            section["visible"] = id == "favorites" || id == "forgotten";
            entry = section;
        }
        favoriteOnly["sections"] = favoriteSections;
        QVERIFY(backend.setHomePreferences(favoriteOnly));
        const qint64 trackId = discovery.first().toMap().value("id").toLongLong();
        sqlite3 *sql = nullptr;
        QCOMPARE(sqlite3_open(dir.filePath("data/omelody.sqlite3").toUtf8().constData(), &sql), SQLITE_OK);
        QCOMPARE(sqlite3_exec(sql, "UPDATE tracks SET last_played_at = 1", nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(sql);
        backend.toggleFavorite(trackId);
        QTRY_COMPARE(home->property("favorites").toList().size(), 1);
        QVERIFY(home->property("forgotten").toList().isEmpty());
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        favoritesEmpty = item(window->contentItem(), "homeEmpty_forgotten");
        QVERIFY(favoritesEmpty && favoritesEmpty->isVisible());
        QCOMPARE(favoritesEmpty->property("text").toString(), QString("Items in this selection are already shown in earlier Home sections."));
        for (QVariant &entry : favoriteSections) {
            QVariantMap section = entry.toMap();
            if (section.value("id").toString() == "forgotten")
                section["visible"] = false;
            entry = section;
        }
        favoriteOnly["sections"] = favoriteSections;
        QVERIFY(backend.setHomePreferences(favoriteOnly));
        QTRY_COMPARE(home->property("favorites").toList().size(), 1);
        backend.toggleFavorite(trackId);
        QTRY_VERIFY(home->property("favorites").toList().isEmpty());
        backend.resetHomePreferences();
        QTRY_COMPARE(home->property("recent").toList().size() + home->property("added").toList().size()
                         + home->property("discovery").toList().size(), 1);

        // Press Space to play the indexed track and verify now playing title updates.
        auto *nowPlaying = item(window->contentItem(), "nowPlayingTitle");
        QVERIFY(nowPlaying);
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_COMPARE(backend.playbackStatus(), QString("playing"));
        QCOMPARE(nowPlaying->property("text").toString(), QString("sunrise"));
        QTRY_VERIFY(home->property("recent").toList().isEmpty());
        QTRY_VERIFY(home->property("added").toList().isEmpty());
        QTRY_VERIFY(home->property("discovery").toList().isEmpty());
        const qint64 queueItem = backend.currentQueueItemId();
        const int queueSize = backend.queueModel()->rowCount();
        auto *homeFavorite = item(window->contentItem(), "homePlayerFavoriteBtn");
        QVERIFY(homeFavorite && homeFavorite->isEnabled());
        QVERIFY(!backend.currentTrackFavorite());
        homeFavorite->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(backend.currentTrackFavorite());
        QVERIFY(homeFavorite->property("active").toBool());
        QCOMPARE(backend.favoritesModel()->rowCount(), 1);
        QCOMPARE(backend.currentQueueItemId(), queueItem);
        QCOMPARE(backend.queueModel()->rowCount(), queueSize);
        QCOMPARE(backend.playbackStatus(), QString("playing"));
        auto *homeCover = item(window->contentItem(), "homePlayerCoverArt");
        QVERIFY(homeCover);
        const QPoint playerPoint = homeCover->mapToScene(QPointF(20, 20)).toPoint();
        QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, playerPoint);
        auto *trackMenu = window->findChild<QObject *>("trackContextMenu");
        QVERIFY(trackMenu);
        QTRY_VERIFY(trackMenu->property("opened").toBool());
        QVERIFY(trackMenu->property("primaryFavorite").toBool());
        QCOMPARE(trackMenu->property("primaryTrackId").toLongLong(), trackId);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!trackMenu->property("opened").toBool());
        backend.setTracksFavorite(QVariantList{trackId}, false);
        QTRY_VERIFY(!playerFavorite->property("active").toBool());
        period = item(window->contentItem(), "homeAddedPeriod");
        QVERIFY(period);
        QVERIFY(home->setProperty("addedPeriod", "week"));
        QCOMPARE(period->property("currentIndex").toInt(), 2);
        QVERIFY(home->property("added").toList().isEmpty()); // current track remains deduplicated
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        auto *addedEmpty = item(window->contentItem(), "homeEmpty_added");
        QVERIFY(addedEmpty && addedEmpty->isVisible());
        QCOMPARE(addedEmpty->property("text").toString(), QString("Items in this selection are already shown in earlier Home sections."));
        QCOMPARE(backend.currentQueueItemId(), queueItem);
        QCOMPARE(backend.queueModel()->rowCount(), queueSize);
        QCOMPARE(backend.playbackStatus(), QString("playing"));
        QSignalSpy refreshed(&backend, &Backend::homeRecommendationsChanged);
        backend.requestHomeRecommendations();
        QCOMPARE(backend.homeRecommendationsState(), QString("loading"));
        QVERIFY(home->property("hasSnapshot").toBool());
        QVERIFY(home->property("showSnapshot").toBool());
        QTRY_VERIFY(refreshed.count() > 0);
        QCOMPARE(backend.currentQueueItemId(), queueItem);
        QCOMPARE(backend.queueModel()->rowCount(), queueSize);
        QVERIFY(home->property("dailyMix").toList().isEmpty());
        refreshed.clear();
        QVERIFY(backend.setHomePreferences(mixPinned));
        QTRY_VERIFY(refreshed.count() > 0);
        // Continue listening stays pinned at the top and retains priority while visible.
        QTRY_VERIFY(home->property("showContinue").toBool());
        QCOMPARE(backend.currentQueueItemId(), queueItem);
        refreshed.clear();
        QVERIFY(backend.setHomePreferences(savedPreferences));
        QTRY_VERIFY(refreshed.count() > 0);
        QTRY_VERIFY(home->property("showContinue").toBool());
        QVERIFY(home->property("dailyMix").toList().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(0))));
        // Switching away from Home pulls the bottom player bar back up.
        auto *playerBar = item(window->contentItem(), "playerBar");
        QVERIFY(playerBar);
        QTRY_VERIFY(!window->property("homePlayerDocked").toBool());
        QTRY_COMPARE(playerBar->height(), 92.0);
        // Enter a newly created Home with a current track and an unavailable
        // database: Resume/Pause must work during its first load and failure,
        // while the bottom player bar docks into the Home player pane.
        QVERIFY(QFile::rename(dbPath, heldDbPath));
        QVERIFY(QMetaObject::invokeMethod(window, "selectView", Q_ARG(QVariant, QVariant(5))));
        QTRY_VERIFY(item(window->contentItem(), "homeView"));
        home = item(window->contentItem(), "homeView");
        QCOMPARE(backend.homeRecommendationsState(), QString("loading"));
        QVERIFY(window->property("homePlayerDocked").toBool());
        QTRY_COMPARE(playerBar->height(), 0.0);
        auto *resume = item(window->contentItem(), "homeResumeButton");
        QVERIFY(resume && resume->isVisible());
        auto *continueEmpty = item(window->contentItem(), "homeEmpty_continue");
        QVERIFY(continueEmpty && !continueEmpty->isVisible());
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("error"));
        auto *status = item(window->contentItem(), "homeSnapshotStatus");
        auto *retry = item(window->contentItem(), "homeRefreshButton");
        QVERIFY(status && status->isVisible());
        QCOMPARE(retry->property("text").toString(), QString("Retry"));
        QVERIFY(resume->isVisible());
        QVERIFY(!continueEmpty->isVisible());
        // Artwork / Visualizer selector on Home player pane switches visual stage cleanly.
        auto *artBtn = item(window->contentItem(), "homePlayerArtBtn");
        auto *vizBtn = item(window->contentItem(), "homePlayerVizBtn");
        auto *artItem = item(window->contentItem(), "homePlayerCoverArt");
        auto *vizFrame = item(window->contentItem(), "homePlayerVisualizerFrame");
        QVERIFY(artBtn && vizBtn && artItem && vizFrame);
        QVERIFY(artItem->isVisible() && !vizFrame->isVisible());
        QVERIFY(QMetaObject::invokeMethod(vizBtn, "click"));
        QTRY_VERIFY(!artItem->isVisible() && vizFrame->isVisible());
        QVERIFY(QMetaObject::invokeMethod(artBtn, "click"));
        QTRY_VERIFY(artItem->isVisible() && !vizFrame->isVisible());
        QVERIFY(QMetaObject::invokeMethod(resume, "click"));
        QTRY_COMPARE(backend.playbackStatus(), QString("paused"));
        auto *homeMiniRibbon = item(window->contentItem(), "homeMiniBarVisualizer");
        auto *homePausedRibbon = item(window->contentItem(), "homePausedPlayerRibbon");
        QVERIFY(homeMiniRibbon && homePausedRibbon);
        QTRY_VERIFY(homePausedRibbon->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!homeMiniRibbon->property("active").toBool(), 2000);
        QVERIFY(homePausedRibbon->opacity() > 0);
        QVERIFY(QMetaObject::invokeMethod(resume, "click"));
        QTRY_COMPARE(backend.playbackStatus(), QString("playing"));
        QTRY_VERIFY(homeMiniRibbon->property("active").toBool());
        QCOMPARE(backend.currentQueueItemId(), queueItem);
        QCOMPARE(backend.queueModel()->rowCount(), queueSize);
        QVERIFY(QFile::rename(heldDbPath, dbPath));
        QVERIFY(QMetaObject::invokeMethod(retry, "click"));
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QVERIFY(resume->isVisible());
        QCOMPARE(backend.currentQueueItemId(), queueItem);
        QCOMPARE(backend.playbackStatus(), QString("playing"));

        // Background Home refresh keeps homeSelectionNotice visible without flashing homeSnapshotStatus.
        auto *selectionNotice = item(window->contentItem(), "homeSelectionNotice");
        QVERIFY(selectionNotice && selectionNotice->isVisible());
        backend.requestHomeRecommendations();
        QVERIFY(selectionNotice->isVisible());
        QVERIFY(!status->isVisible());
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));

        // Scrolling past the Home hero hands off smoothly to the regular bottom player bar,
        // and scrolling back to the top docks it into the Home hero again.
        auto *homePane = item(window->contentItem(), "homePlayerPane");
        auto *homeScroll = item(window->contentItem(), "homeScroller");
        QVERIFY(homePane && homeScroll);
        QVERIFY(!home->property("heroScrolledOut").toBool());
        QVERIFY(window->property("homePlayerDocked").toBool());
        homeScroll->setProperty("contentY", 260.0);
        QTRY_VERIFY(home->property("heroScrolledOut").toBool());
        QTRY_VERIFY(!window->property("homePlayerDocked").toBool());
        QTRY_COMPARE(playerBar->height(), 92.0);
        homeScroll->setProperty("contentY", 0.0);
        QTRY_VERIFY(!home->property("heroScrolledOut").toBool());
        QTRY_VERIFY(window->property("homePlayerDocked").toBool());
        QTRY_COMPARE(playerBar->height(), 0.0);

        // Verify Home player card stays strictly within bounds at minimum window width (780x560).
        const int savedW = window->width();
        const int savedH = window->height();
        window->resize(780, 560);
        QTRY_VERIFY(homePane->width() > 400.0 && homePane->width() < 660.0);
        auto *homeQueueBtn = item(window->contentItem(), "homeQueueBtn");
        QVERIFY(homeQueueBtn);
        QVERIFY(homeQueueBtn->mapToItem(homePane, QPointF(homeQueueBtn->width(), 0)).x() <= homePane->width() + 0.5);
        QVERIFY(vizBtn->mapToItem(homePane, QPointF(vizBtn->width(), 0)).x() <= homePane->width() + 0.5);
        window->resize(savedW, savedH);

        // Switch library views with 1-5, toggle Visualizer Stage overlay with V,
        // and open/close the Settings modal sheet with Ctrl+, / Escape without losing library view.
        auto *heading = item(window->contentItem(), "viewHeading");
        QVERIFY(heading);
        QTest::keyClick(window, Qt::Key_2);
        QCOMPARE(heading->property("text").toString(), QString("Albums"));
        QTest::keyClick(window, Qt::Key_1);
        QCOMPARE(heading->property("text").toString(), QString("All songs"));

        auto *vizOverlay = item(window->contentItem(), "visualizerOverlay");
        QVERIFY(vizOverlay);
        QVERIFY(!vizOverlay->isVisible());
        QTest::keyClick(window, Qt::Key_V);
        QTRY_VERIFY(vizOverlay->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!vizOverlay->isVisible());

        auto *settingsSheet = item(window->contentItem(), "settingsSheet");
        QVERIFY(settingsSheet);
        QVERIFY(!settingsSheet->isVisible());
        QTest::keyClick(window, Qt::Key_Comma, Qt::ControlModifier);
        QTRY_VERIFY(settingsSheet->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!settingsSheet->isVisible());
        QCOMPARE(heading->property("text").toString(), QString("All songs"));

        // Toggle queue side pane with U.
        auto *queuePane = item(window->contentItem(), "queuePane");
        QVERIFY(queuePane);
        QVERIFY(!queuePane->isVisible());
        QTest::keyClick(window, Qt::Key_U);
        QTRY_VERIFY(queuePane->isVisible());

        // Toggle synced karaoke lyrics inside unified Now Playing sheet with L (closes queue & visualizer).
        auto *nowPlayingPane = item(window->contentItem(), "nowPlayingPane");
        QVERIFY(nowPlayingPane);
        QTest::keyClick(window, Qt::Key_V);
        QTRY_VERIFY(vizOverlay->isVisible());
        QTest::keyClick(window, Qt::Key_L);
        QTRY_VERIFY(nowPlayingPane->isVisible());
        QCOMPARE(window->property("nowPlayingTab").toInt(), 1);
        QVERIFY(item(nowPlayingPane, "lyricsPane") && item(nowPlayingPane, "lyricsPane")->isVisible());

        // Pressing V inside Now Playing toggles the embedded Visualizer in-place without closing the pane.
        QVERIFY(!window->property("nowPlayingVisualizer").toBool());
        QTest::keyClick(window, Qt::Key_V);
        QTRY_VERIFY(window->property("nowPlayingVisualizer").toBool());
        QVERIFY(nowPlayingPane->isVisible());
        QVERIFY(!vizOverlay->isVisible());
        QTest::keyClick(window, Qt::Key_V);
        QTRY_VERIFY(!window->property("nowPlayingVisualizer").toBool());
        QVERIFY(nowPlayingPane->isVisible());
        QVERIFY(!vizOverlay->isVisible());
        QVERIFY(!queuePane->isVisible());

        // Switch unified Now Playing sheet to Up Next tab with N, then close on second N.
        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(nowPlayingPane->isVisible());
        QCOMPARE(window->property("nowPlayingTab").toInt(), 0);
        QVERIFY(!item(nowPlayingPane, "lyricsPane")->isVisible());
        auto *paneFavorite = item(window->contentItem(), "nowPlayingFavoriteButton");
        QVERIFY(paneFavorite && paneFavorite->isEnabled());
        paneFavorite->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(backend.currentTrackFavorite());
        QVERIFY(playerFavorite->property("active").toBool());
        QVERIFY(paneFavorite->property("active").toBool());
        backend.toggleFavorite(trackId);
        QTRY_VERIFY(!paneFavorite->property("active").toBool());
        QCOMPARE(backend.currentQueueItemId(), queueItem);
        QCOMPARE(backend.queueModel()->rowCount(), queueSize);
        // Verify Escape closes the unified Now Playing sheet, and N reopens + closes it cleanly.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!nowPlayingPane->isVisible());
        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(nowPlayingPane->isVisible());
        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(!nowPlayingPane->isVisible());

        // Pop-out mini-player window opens on M and returns to main window on Escape.
        auto *miniWindow = window->findChild<QQuickWindow *>("miniWindow");
        QVERIFY(miniWindow);
        QVERIFY(!miniWindow->isVisible());
        QTest::keyClick(window, Qt::Key_M);
        QTRY_VERIFY(miniWindow->isVisible());
        QTRY_VERIFY(!window->isVisible());
        miniWindow->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(miniWindow));
        QTest::keyClick(miniWindow, Qt::Key_Escape);
        QTRY_VERIFY(window->isVisible());
        QTRY_VERIFY(!miniWindow->isVisible());

        // Track info & opt-in Tag Editor dialog opens on I and closes on Escape.
        auto *infoDlg = window->findChild<QObject *>("trackInfoDialog");
        QVERIFY(infoDlg);
        QTest::keyClick(window, 'i');
        QTRY_VERIFY(infoDlg->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!infoDlg->property("visible").toBool());

        // Quick Equalizer popup opens on E and closes on Escape.
        auto *eqPopup = window->findChild<QObject *>("eqPopup");
        QVERIFY(eqPopup);
        QTest::keyClick(window, 'e');
        QTRY_VERIFY(eqPopup->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!eqPopup->property("visible").toBool());

        // Listening stats sheet opens on S, aggregates local play history, and closes on Escape.
        auto *statsSheet = item(window->contentItem(), "statsSheet");
        QVERIFY(statsSheet);
        QVERIFY(!statsSheet->isVisible());
        QTest::keyClick(window, Qt::Key_S);
        QTRY_VERIFY(statsSheet->isVisible());
        QVERIFY(backend.statsData().value("totalPlays").toInt() >= 1);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!statsSheet->isVisible());

        // Shortcuts help popup opens on ? and closes on Escape.
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        backend.stopPlayback();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void i18nCatalogParityAndSecurityGuards() {
        // 1. EN / DA catalog key parity (embedded resources).
        QFile enFile(QStringLiteral(":/i18n/en.json"));
        QFile daFile(QStringLiteral(":/i18n/da.json"));
        QVERIFY(enFile.open(QIODevice::ReadOnly));
        QVERIFY(daFile.open(QIODevice::ReadOnly));
        const QJsonObject enObj = QJsonDocument::fromJson(enFile.readAll()).object();
        const QJsonObject daObj = QJsonDocument::fromJson(daFile.readAll()).object();
        QVERIFY(!enObj.isEmpty());
        QStringList missingInDa;
        for (auto it = enObj.begin(); it != enObj.end(); ++it) {
            if (!daObj.contains(it.key()))
                missingInDa << it.key();
        }
        QVERIFY2(missingInDa.isEmpty(), qPrintable(QStringLiteral("Missing DA keys: ") + missingInDa.join(", ")));
        QStringList extraInDa;
        for (auto it = daObj.begin(); it != daObj.end(); ++it) {
            if (!enObj.contains(it.key()))
                extraInDa << it.key();
        }
        QVERIFY2(extraInDa.isEmpty(), qPrintable(QStringLiteral("Extra DA keys: ") + extraInDa.join(", ")));

        // 2. NetGuard redirect API allowlist rejects loopback/IP/other hosts.
        QVERIFY(NetGuard::isAllowedApiUrl(QUrl("https://itunes.apple.com/search"), {"itunes.apple.com"}));
        QVERIFY(!NetGuard::isAllowedApiUrl(QUrl("http://itunes.apple.com/search"), {"itunes.apple.com"}));
        QVERIFY(!NetGuard::isAllowedApiUrl(QUrl("https://127.0.0.1/search"), {"itunes.apple.com", "127.0.0.1"}));
        QVERIFY(!NetGuard::isAllowedApiUrl(QUrl("https://evil.example/search"), {"itunes.apple.com"}));
        QVERIFY(!NetGuard::isAllowedApiUrl(QUrl("https://itunes.apple.com:8443/search"), {"itunes.apple.com"}));

        // 3. Sidecar lyrics and library scanner reject symlinks pointing outside.
        QTemporaryDir rootDir;
        QTemporaryDir outsideDir;
        QVERIFY(rootDir.isValid() && outsideDir.isValid());
        const QString secretPath = outsideDir.filePath("secret.txt");
        {
            QFile secret(secretPath);
            QVERIFY(secret.open(QIODevice::WriteOnly));
            secret.write("[00:01.00]TOP SECRET\n");
        }
        const QString audioPath = rootDir.filePath("song.wav");
        QVERIFY(writeSineWav(audioPath, 440.0, 0.25));
        QVERIFY(QFile::link(secretPath, rootDir.filePath("song.lrc")));
        const LoadedLyrics lyr = LyricsParser::loadForAudioFile(audioPath, rootDir.filePath("lyrics_cache"));
        QVERIFY(lyr.lines.isEmpty());

        const QString externalWav = outsideDir.filePath("outside.wav");
        QVERIFY(writeSineWav(externalWav, 440.0, 0.25));
        QVERIFY(QFile::link(externalWav, rootDir.filePath("linked.wav")));
        ArtworkCache cache(rootDir.filePath("art_cache"));
        const ScanOutcome scan = LibraryScanner::scanFolder(rootDir.path(), cache);
        QVERIFY(scan.ok);
        QCOMPARE(scan.tracks.size(), 1);
        QCOMPARE(QFileInfo(scan.tracks[0].path).fileName(), QStringLiteral("song.wav"));

        // 4. createPlaylist returns 0 on duplicate name instead of leaking previous selection.
        QTemporaryDir dataDir;
        Backend backend(dataDir.path(), true, false, new FakeFilePicker({}));
        const qint64 pl1 = backend.createPlaylist("Mix");
        QVERIFY(pl1 > 0);
        const qint64 dup = backend.createPlaylist("Mix");
        QCOMPARE(dup, 0);
    }

    void algorithmicHomeMixesAndLiveSkipSteering() {
        QTemporaryDir dataDir;
        QTemporaryDir musicDir;
        QVERIFY(dataDir.isValid() && musicDir.isValid());

        Backend backend(dataDir.path(), true, false, new FakeFilePicker({}));

        // 1. Empty library: Home mixes report honest locked state and never mutate queue.
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(backend.homeMixes().size(), 3);
        for (const QVariant &v : backend.homeMixes()) {
            const QVariantMap m = v.toMap();
            QVERIFY(!m.value("eligible").toBool());
            QVERIFY(!m.value("unlockHint").toString().isEmpty());
        }
        QCOMPARE(backend.queueModel()->rowCount(), 0);

        // 2. Seed 30 real WAV tracks: 15 Country + 15 Rock across distinct artists.
        QVector<Track> tracks;
        tracks.reserve(30);
        for (int i = 1; i <= 30; ++i) {
            const QString filePath = musicDir.filePath(QStringLiteral("track_%1.wav").arg(i));
            QVERIFY(writeSineWav(filePath, 440.0 + i * 5.0, 2.0));
            Track t;
            t.path = filePath;
            t.title = QStringLiteral("Track %1").arg(i);
            t.artist = i <= 15 ? QStringLiteral("Country Artist %1").arg(i) : QStringLiteral("Rock Artist %1").arg(i - 15);
            t.album = i <= 15 ? QStringLiteral("Country Album") : QStringLiteral("Rock Album");
            t.genre = i <= 15 ? QStringLiteral("Country") : QStringLiteral("Rock");
            t.durationSeconds = 180;
            t.year = 2022;
            tracks.append(t);
        }
        QString err;
        const auto src = backend.database().reconcileSource(musicDir.path(), tracks, &err);
        QVERIFY2(src.id > 0, qPrintable(err));

        // Seed listening history: 15 completed plays on Rock tracks + favorites, plus plays on Country tracks.
        QVector<Track> stored = backend.database().allTracks("title", true);
        QCOMPARE(stored.size(), 30);
        QHash<qint64, QString> genreById;
        qint64 excludedId = 0;
        QVector<qint64> rockIds;
        QVector<qint64> countryIds;
        for (const Track &t : stored) {
            genreById.insert(t.id, t.genre);
            if (t.genre == "Rock")
                rockIds.append(t.id);
            else
                countryIds.append(t.id);
        }
        excludedId = rockIds.takeLast();
        QVERIFY(backend.database().excludeTrack(excludedId, &err));

        // Record completed plays on first 10 Rock tracks (favorites + completions) and 5 Country tracks.
        for (int i = 0; i < 10; ++i) {
            qint64 hid = 0;
            QVERIFY(backend.database().recordPlay(rockIds[i], &err, &hid));
            QVERIFY(backend.database().finishListening(hid, 180000, "completed", &err));
            QVERIFY(backend.database().recordPlay(rockIds[i], &err, &hid));
            QVERIFY(backend.database().finishListening(hid, 180000, "completed", &err));
            if (i < 6)
                QVERIFY(backend.database().toggleFavorite(rockIds[i], nullptr, &err));
        }
        for (int i = 0; i < 5; ++i) {
            qint64 hid = 0;
            QVERIFY(backend.database().recordPlay(countryIds[i], &err, &hid));
            QVERIFY(backend.database().finishListening(hid, 180000, "completed", &err));
        }

        // 3. Refresh Home mixes: all 3 should now unlock, never include excludedId, and never mutate queue.
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(backend.homeMixes().size(), 3);
        for (const QVariant &v : backend.homeMixes()) {
            const QVariantMap m = v.toMap();
            QVERIFY2(m.value("eligible").toBool(), qPrintable(m.value("id").toString() + ": " + m.value("unlockHint").toString()));
            QVERIFY(m.value("trackCount").toInt() >= 10);
            QVERIFY(!m.value("reason").toString().isEmpty());
            for (const QVariant &tv : m.value("tracks").toList())
                QVERIFY(tv.toMap().value("id").toLongLong() != excludedId);
        }
        QCOMPARE(backend.queueModel()->rowCount(), 0);

        // 4. Save mix as playlist.
        const qint64 savedPlId = backend.saveMixAsPlaylist("supermix");
        QVERIFY(savedPlId > 0);
        QVERIFY(backend.database().playlistTracks(savedPlId).size() >= 10);

        // 5. Play Supermix and test live skip-aware tail steering:
        //    Construct a controlled Supermix play and replace its queue with Country-heavy head/tail
        //    while keeping activeMixId == "supermix", OR directly start supermix and skip 2 Country tracks.
        backend.playMix("supermix");
        QCOMPARE(backend.activeMixId(), QString("supermix"));
        QVERIFY(backend.playing());
        QVERIFY(backend.queueModel()->rowCount() >= 10);

        // Refreshing Home mixes while playing must NOT alter the active queue.
        const int activeQueueCountBeforeRefresh = backend.queueModel()->rowCount();
        const qint64 activeTrackBeforeRefresh = backend.currentTrackId();
        backend.refreshMix("supermix");
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(backend.queueModel()->rowCount(), activeQueueCountBeforeRefresh);
        QCOMPARE(backend.currentTrackId(), activeTrackBeforeRefresh);

        // Find two Country tracks in the active queue (or jump to Country tracks via playQueueItem and skip them).
        // Let's check how many Country tracks are in the queue; ensure at least 3 by checking queue items.
        QVector<qint64> countryQueueItemIds;
        for (int i = 0; i < backend.queueModel()->rowCount(); ++i) {
            const QModelIndex idx = backend.queueModel()->index(i, 0);
            const qint64 tid = backend.queueModel()->data(idx, QueueListModel::TrackIdRole).toLongLong();
            const qint64 qid = backend.queueModel()->data(idx, QueueListModel::QueueItemIdRole).toLongLong();
            if (genreById.value(tid) == "Country")
                countryQueueItemIds.append(qid);
        }
        QVERIFY2(countryQueueItemIds.size() >= 3, "Expected at least 3 Country tracks in Supermix queue");
        // Jump to first Country track, skip it via nextTrack; jump to second Country track, skip it via nextTrack.
        backend.playQueueItem(countryQueueItemIds[0]);
        backend.nextTrack();
        backend.playQueueItem(countryQueueItemIds[1]);
        backend.nextTrack();

        // Adaptation should have triggered!
        QVERIFY2(!backend.activeMixAdaptation().isEmpty(), "Expected live skip adaptation notice after 2 Country skips");
        // Remaining unplayed tail (> currentQueueIndex) must contain ZERO Country tracks and ZERO excludedId.
        for (int i = backend.currentQueueIndex() + 1; i < backend.queueModel()->rowCount(); ++i) {
            const QModelIndex idx = backend.queueModel()->index(i, 0);
            const qint64 tid = backend.queueModel()->data(idx, QueueListModel::TrackIdRole).toLongLong();
            QVERIFY(tid != excludedId);
            QVERIFY2(genreById.value(tid) != "Country", "Unplayed tail still contained skipped genre Country");
        }

        // 5b. Endless Supermix auto-replenishes before reaching the end of the 25-track wave
        //     and keeps steering away from skipped genres while respecting exclusions.
        const int countBeforeEnd = backend.queueModel()->rowCount();
        QVERIFY(countBeforeEnd >= 10);
        const qint64 nearEndQid = backend.queueModel()->data(
            backend.queueModel()->index(countBeforeEnd - 2, 0), QueueListModel::QueueItemIdRole).toLongLong();
        backend.playQueueItem(nearEndQid);
        backend.nextTrack(); // Advances to former last track and triggers endless refill.
        QVERIFY2(backend.queueModel()->rowCount() > countBeforeEnd,
                 "Expected Supermix to auto-replenish when approaching end of queue");
        const int replenishedCount = backend.queueModel()->rowCount();
        backend.nextTrack(); // Advances cleanly past the original 25-track boundary.
        QVERIFY(backend.hasCurrentTrack());
        QVERIFY(backend.currentQueueIndex() >= countBeforeEnd - 1);
        for (int i = countBeforeEnd; i < replenishedCount; ++i) {
            const qint64 tid = backend.queueModel()->data(
                backend.queueModel()->index(i, 0), QueueListModel::TrackIdRole).toLongLong();
            QVERIFY(tid != excludedId);
        }

        // 5c. Replay Mix remains a finite curated daily mix (does not endlessly auto-replenish).
        backend.playMix("replay");
        const int replayCount = backend.queueModel()->rowCount();
        QVERIFY(replayCount >= 10);
        const qint64 replayLastQid = backend.queueModel()->data(
            backend.queueModel()->index(replayCount - 1, 0), QueueListModel::QueueItemIdRole).toLongLong();
        backend.playQueueItem(replayLastQid);
        backend.nextTrack();
        QCOMPARE(backend.queueModel()->rowCount(), replayCount);

        // 6. Clearing queue clears activeMixId and activeMixAdaptation.
        backend.clearQueue();
        QVERIFY(backend.activeMixId().isEmpty());
        QVERIFY(backend.activeMixAdaptation().isEmpty());
    }

    void homeMixesUiCardsAndPreviewSheet() {
        QTemporaryDir dir;
        QTemporaryDir musicDir;
        QVERIFY(dir.isValid() && musicDir.isValid());

        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(dir.path() + "/data", true, false, new FakeFilePicker({}));

        // Seed 26 tracks across 15 artists so mixes can unlock after history is added.
        QVector<Track> tracks;
        tracks.reserve(26);
        for (int i = 1; i <= 26; ++i) {
            const QString filePath = musicDir.filePath(QStringLiteral("mix_ui_%1.wav").arg(i));
            QVERIFY(writeSineWav(filePath, 440.0 + i * 4.0, 2.0));
            Track t;
            t.path = filePath;
            t.title = QStringLiteral("UI Song %1").arg(i);
            t.artist = QStringLiteral("UI Artist %1").arg((i - 1) % 15 + 1);
            t.album = QStringLiteral("UI Album");
            t.genre = i <= 14 ? QStringLiteral("Indie") : QStringLiteral("Jazz");
            t.durationSeconds = 180;
            t.year = 2023;
            tracks.append(t);
        }
        QString err;
        QVERIFY(backend.database().reconcileSource(musicDir.path(), tracks, &err).id > 0);
        backend.scanFolder(musicDir.path());
        QTRY_VERIFY(!backend.scanning());

        QList<QQmlError> warnings;
        QQmlApplicationEngine engine;
        QObject::connect(&engine, &QQmlApplicationEngine::warnings, &engine,
                         [&](const QList<QQmlError> &list) { warnings.append(list); });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->setWidth(1100);
        window->setHeight(760);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));

        // Switch to Home view (currentView = 5).
        window->setProperty("currentView", 5);
        QQuickItem *home = nullptr;
        QTRY_VERIFY((home = item(window->contentItem(), "homeView")) != nullptr);
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));

        // 1. Before any plays, mixes show honest Locked state and no Play button.
        QTRY_VERIFY(item(home, "homeMixCard_supermix") != nullptr);
        auto *lockedLabel = item(home, "homeMixLocked_supermix");
        QVERIFY(lockedLabel && lockedLabel->isVisible());
        auto *playBtn = item(home, "homeMixPlay_supermix");
        QVERIFY(playBtn && !playBtn->isVisible());

        // 2. Add listening history & favorites so all 3 mixes unlock.
        const QVector<Track> stored = backend.database().allTracks("title", true);
        for (int i = 0; i < 12; ++i) {
            qint64 hid = 0;
            QVERIFY(backend.database().recordPlay(stored[i].id, &err, &hid));
            QVERIFY(backend.database().finishListening(hid, 180000, "completed", &err));
            if (i < 5)
                QVERIFY(backend.database().toggleFavorite(stored[i].id, nullptr, &err));
        }
        backend.requestHomeRecommendations();
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));

        QTRY_VERIFY(item(home, "homeMixPlay_supermix") != nullptr
                    && item(home, "homeMixPlay_supermix")->isVisible());
        QVERIFY(item(home, "homeMixPlay_replay") && item(home, "homeMixPlay_replay")->isVisible());
        QVERIFY(item(home, "homeMixPlay_discover") && item(home, "homeMixPlay_discover")->isVisible());

        // 3. Open Mix Preview sheet; verify anyModalOpen is true and queue is untouched.
        auto *previewBtn = item(home, "homeMixPreview_supermix");
        QVERIFY(previewBtn && previewBtn->isVisible());
        QVERIFY(QMetaObject::invokeMethod(previewBtn, "click"));
        QTRY_VERIFY(home->property("mixPreviewOpen").toBool());
        QVERIFY(window->property("anyModalOpen").toBool());
        QCOMPARE(backend.queueModel()->rowCount(), 0);

        // 4. Refresh & Save as playlist from inside preview sheet without mutating queue.
        auto *refreshBtn = item(window->contentItem(), "homeMixPreviewRefresh");
        auto *saveBtn = item(window->contentItem(), "homeMixPreviewSave");
        auto *previewPlayBtn = item(window->contentItem(), "homeMixPreviewPlay");
        QVERIFY(refreshBtn && saveBtn && previewPlayBtn);

        QVERIFY(QMetaObject::invokeMethod(refreshBtn, "click"));
        QTRY_COMPARE(backend.homeRecommendationsState(), QString("ready"));
        QCOMPARE(backend.queueModel()->rowCount(), 0);

        const int playlistsBefore = backend.playlistsModel()->rowCount();
        QVERIFY(QMetaObject::invokeMethod(saveBtn, "click"));
        QCOMPARE(backend.playlistsModel()->rowCount(), playlistsBefore + 1);
        QCOMPARE(backend.queueModel()->rowCount(), 0);

        // 5. Play mix from Preview sheet: starts playback, sets activeMixId, and closes sheet.
        QVERIFY(QMetaObject::invokeMethod(previewPlayBtn, "click"));
        QTRY_VERIFY(!home->property("mixPreviewOpen").toBool());
        QCOMPARE(backend.activeMixId(), QString("supermix"));
        QVERIFY(backend.playing());
        QVERIFY(backend.queueModel()->rowCount() >= 10);

        QVERIFY2(warnings.isEmpty(), qPrintable(QStringLiteral("Unexpected QML warnings: %1").arg(warnings.size())));
    }

    void visualizerRecordsStereoChannelsAndReactsToFrequencyBands() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString dummyWav = dir.filePath("silence.wav");
        QVERIFY(writeSineWav(dummyWav, 440.0, 5.0));

        constexpr int sr = 44100;
        constexpr int frames = 2048;

        // Helper: create a fake-sink AudioEngine in Playing state so sampleAnalysis() runs the live analyzer path.
        // 1. Stereo Left-only 120 Hz bass tone: leftRms strong, rightRms near zero, low bands > high bands.
        {
            AudioEngine engine(true /* fakeAudio */);
            engine.setAnalysisEnabled(true);
            QVERIFY(engine.playFile(dummyWav, 5.0));
            QTRY_COMPARE(engine.status(), AudioEngine::Status::Playing);
            QVector<float> leftBass(frames * 2, 0.0f);
            for (int i = 0; i < frames; ++i) {
                leftBass[i * 2] = 0.8f * std::sin(2.0 * M_PI * 120.0 * i / sr);
                leftBass[i * 2 + 1] = 0.0f;
            }
            engine.ingestPcm(leftBass.constData(), static_cast<size_t>(leftBass.size()) * sizeof(float),
                             1 /* FmtF32LE */, 2, sr);
            AudioAnalysisFrame fLeft = engine.sampleAnalysis();
            QVERIFY(fLeft.active);
            QVERIFY2(fLeft.leftRms > 0.15f, qPrintable(QString::number(fLeft.leftRms)));
            QVERIFY2(fLeft.rightRms < 0.01f, qPrintable(QString::number(fLeft.rightRms)));
            float lowSum = 0.0f, highSum = 0.0f;
            for (int b = 0; b < 12; ++b) lowSum += fLeft.spectrum[static_cast<size_t>(b)];
            for (int b = 40; b < 56; ++b) highSum += fLeft.spectrum[static_cast<size_t>(b)];
            QVERIFY2(lowSum > highSum * 2.0f, "Expected bass tone to dominate low spectrum bands");
            engine.stop();
        }

        // 2. Stereo Right-only 6000 Hz treble tone: rightRms strong, leftRms near zero, high bands > low bands.
        {
            AudioEngine engineRight(true /* fakeAudio */);
            engineRight.setAnalysisEnabled(true);
            QVERIFY(engineRight.playFile(dummyWav, 5.0));
            QTRY_COMPARE(engineRight.status(), AudioEngine::Status::Playing);
            QVector<float> rightTreble(frames * 2, 0.0f);
            for (int i = 0; i < frames; ++i) {
                rightTreble[i * 2] = 0.0f;
                rightTreble[i * 2 + 1] = 0.8f * std::sin(2.0 * M_PI * 6000.0 * i / sr);
            }
            engineRight.ingestPcm(rightTreble.constData(), static_cast<size_t>(rightTreble.size()) * sizeof(float),
                                  1 /* FmtF32LE */, 2, sr);
            AudioAnalysisFrame fRight = engineRight.sampleAnalysis();
            QVERIFY(fRight.active);
            QVERIFY2(fRight.rightRms > 0.15f, qPrintable(QString::number(fRight.rightRms)));
            QVERIFY2(fRight.leftRms < 0.01f, qPrintable(QString::number(fRight.leftRms)));
            float lowSumR = 0.0f, highSumR = 0.0f;
            for (int b = 0; b < 12; ++b) lowSumR += fRight.spectrum[static_cast<size_t>(b)];
            for (int b = 40; b < 60; ++b) highSumR += fRight.spectrum[static_cast<size_t>(b)];
            QVERIFY2(highSumR > lowSumR * 2.0f, "Expected 6kHz tone to dominate high spectrum bands");
            engineRight.stop();
        }

        // 3. 5.1 multi-channel signal with energy only in Center channel (ch 2): must still drive spectrum!
        {
            AudioEngine engineSurround(true /* fakeAudio */);
            engineSurround.setAnalysisEnabled(true);
            QVERIFY(engineSurround.playFile(dummyWav, 5.0));
            QTRY_COMPARE(engineSurround.status(), AudioEngine::Status::Playing);
            QVector<float> surroundCenter(frames * 6, 0.0f);
            for (int i = 0; i < frames; ++i)
                surroundCenter[i * 6 + 2] = 0.9f * std::sin(2.0 * M_PI * 880.0 * i / sr);
            engineSurround.ingestPcm(surroundCenter.constData(), static_cast<size_t>(surroundCenter.size()) * sizeof(float),
                                     1 /* FmtF32LE */, 6, sr);
            AudioAnalysisFrame fSurround = engineSurround.sampleAnalysis();
            QVERIFY(fSurround.active);
            float surroundPeak = 0.0f;
            for (float v : fSurround.spectrum) surroundPeak = qMax(surroundPeak, v);
            QVERIFY2(surroundPeak > 0.05f, "Expected 5.1 center channel energy to appear in spectrum");
            engineSurround.stop();
        }
    }

    void e2eBlindQaRegressionGuards() {
        // 1. CLI help must document `favorite`.
        QVERIFY(Cli::helpText().contains(QStringLiteral("omelody favorite")));

        // 2. Database::search matches genre as well as title/artist/album.
        {
            QTemporaryDir dir;
            Database db;
            QVERIFY(db.open(dir.filePath("genre_search.sqlite3")));
            Track t;
            t.path = "/tmp/postrock.flac";
            t.title = "Quiet Storm";
            t.artist = "Signal Horizon";
            t.album = "Drift";
            t.genre = "Post-Rock";
            t.durationSeconds = 180.0;
            QVERIFY(db.reconcileSource("/tmp", {t}).id > 0);
            const auto results = db.search("Post-Rock");
            QCOMPARE(results.tracks.size(), 1);
            QCOMPARE(results.tracks.first().title, QString("Quiet Storm"));
            QCOMPARE(results.albums.size(), 1);
        }

        // 3. Manual Next after passing qualifiesAsCompleted (>= 50% duration) records "completed", not "skipped".
        {
            QTemporaryDir dataDir;
            QTemporaryDir musicDir;
            QVERIFY(writeSineWav(musicDir.filePath("a.wav"), 330.0, 2.0));
            QVERIFY(writeSineWav(musicDir.filePath("b.wav"), 440.0, 2.0));
            Backend backend(dataDir.path(), true, false, new FakeFilePicker({}));
            backend.scanFolder(musicDir.path());
            QTRY_COMPARE_WITH_TIMEOUT(backend.totalTrackCount(), 2, 5000);
            backend.setGapless(false);
            backend.playLibraryTrack(backend.tracksModel()->trackIdAt(0));
            // Wait ~1.25s (>50% of 2.0s) so qualifiesAsCompleted is true before pressing Next.
            QTest::qWait(1350);
            backend.nextTrack();
            QTRY_COMPARE_WITH_TIMEOUT(backend.currentQueueIndex(), 1, 3000);
            backend.stopPlayback();

            sqlite3 *sql = nullptr;
            QCOMPARE(sqlite3_open(dataDir.filePath("omelody.sqlite3").toUtf8().constData(), &sql), SQLITE_OK);
            const auto closeSql = qScopeGuard([&] { sqlite3_close(sql); });
            sqlite3_stmt *stmt = nullptr;
            QCOMPARE(sqlite3_prepare_v2(sql, "SELECT outcome FROM play_history ORDER BY id LIMIT 1", -1, &stmt, nullptr), SQLITE_OK);
            const auto finalize = qScopeGuard([&] { sqlite3_finalize(stmt); });
            QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
            QCOMPARE(QByteArray(reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0))), QByteArray("completed"));
        }
    }

};

QTEST_MAIN(OmelodyTests)
#include "omelody_tests.moc"
