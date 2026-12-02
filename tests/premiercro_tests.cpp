#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "audiodecoder.h"
#include "audiofx.h"
#include "colorlut.h"
#include "previewcache.h"
#include "proxymanager.h"
#include "scopes.h"
#include "compositor.h"
#include "exporter.h"
#include "mediainfo.h"
#include "mediapool.h"
#include "presetlibrary.h"
#include "project.h"
#include "theme.h"
#include "timeline.h"
#include "timelinestate.h"
#include "translator.h"
#include "videodecoder.h"

namespace {

// A stand-in for a probed file, so edit tests need no media on disk.
MediaInfo fakeMedia(const QString &path, qint64 seconds, bool video = true, bool audio = true)
{
    MediaInfo info;
    info.path = path;
    info.name = path;
    info.valid = true;
    info.durationUs = seconds * 1'000'000;
    info.hasVideo = video;
    info.width = 1920;
    info.height = 1080;
    info.fpsNum = 30;
    info.fpsDen = 1;
    info.hasAudio = audio;
    info.sampleRate = 48000;
    info.channels = 2;
    return info;
}

SequenceSet single(const TimelineState &state)
{
    SequenceSet set;
    set.root = 0;
    set.sequences.insert(0, state);
    return set;
}

const Clip *onTrack(const TimelineState &state, int track, qint64 frame)
{
    return state.clipAt(track, frame);
}

bool ffmpeg(const QStringList &arguments)
{
    QProcess process;
    process.start("ffmpeg", QStringList{"-hide_banner", "-loglevel", "error", "-y"} + arguments);
    return process.waitForFinished(60'000) && process.exitCode() == 0;
}

}

class PremiercroTests : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_media;
    QString m_colors; // one second each of red, green, blue at 10 fps, with a 440 Hz tone
    QString m_tone;

private slots:
    void initTestCase()
    {
        ff::quietLogs();
        QVERIFY(m_media.isValid());
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            return;
        m_colors = m_media.filePath("colors.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=red:s=64x48:r=10:d=1", "-f", "lavfi", "-i", "color=lime:s=64x48:r=10:d=1",
                        "-f", "lavfi", "-i", "color=blue:s=64x48:r=10:d=1", "-f", "lavfi", "-i", "sine=f=440:d=3",
                        "-filter_complex", "[0][1][2]concat=n=3:v=1:a=0[v]", "-map", "[v]", "-map", "3:a",
                        "-c:v", "libx264", "-g", "5", "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", m_colors}));
        m_tone = m_media.filePath("tone.wav");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "sine=f=1000:d=2", m_tone}));
    }

    // ---- Edits ----------------------------------------------------------------

    void placeLinksVideoAndAudio()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        QCOMPARE(ids.size(), 2);
        QCOMPARE(state.find(ids[0])->duration, 90);
        QVERIFY(state.find(ids[0])->link != 0);
        QCOMPARE(state.find(ids[0])->link, state.find(ids[1])->link);
        QVERIFY(state.formatSet);
    }

    void overwriteTrimsWhatItCovers()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        state.place(fakeMedia("b", 1), -1, -1, 30, 0, 3, false);
        QCOMPARE(onTrack(state, 0, 29)->path, QString("a"));
        QCOMPARE(onTrack(state, 0, 30)->path, QString("b"));
        QCOMPARE(onTrack(state, 0, 60)->path, QString("a"));
        QCOMPARE(onTrack(state, 0, 60)->in, 60);
        QCOMPARE(state.duration(), 90);
    }

    void insertPushesLaterClips()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        state.place(fakeMedia("b", 1), -1, -1, 30, 0, 3, true);
        QCOMPARE(state.duration(), 120);
        QCOMPARE(onTrack(state, 0, 70)->path, QString("a"));
        QCOMPARE(onTrack(state, 0, 70)->start, 60);
        QCOMPARE(onTrack(state, 0, 70)->in, 30);
        // The split halves of the original stay linked to their audio halves.
        const Clip *right = onTrack(state, 0, 70);
        QVERIFY(right->link != 0);
        QCOMPARE(onTrack(state, 3, 70)->link, right->link);
    }

    void moveCarriesLinkedClipsAndOverwrites()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 1), -1, -1, 0, 0, 3, false);
        state.place(fakeMedia("b", 2), -1, -1, 60, 0, 3, false);
        QVERIFY(state.move(state.withLinked({a[0]}), 75, 0));
        QCOMPARE(state.find(a[0])->start, 75);
        QCOMPARE(state.find(a[1])->start, 75);
        // a now covers 75..105, cutting b (60..120) in two around it.
        QCOMPARE(onTrack(state, 0, 70)->path, QString("b"));
        QCOMPARE(onTrack(state, 0, 100)->path, QString("a"));
        QCOMPARE(onTrack(state, 0, 110)->path, QString("b"));
        QCOMPARE(onTrack(state, 0, 110)->in, 45);
    }

    void moveAcrossTracksStaysWithinKind()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 1), -1, -1, 0, 0, 3, false);
        QVERIFY(state.move({a[0], a[1]}, 0, -1)); // up one row: V1 -> V2
        QCOMPARE(state.trackName(state.find(a[0])->track), QString("V2"));
        QCOMPARE(state.trackName(state.find(a[1])->track), QString("A1"));
        state.move({a[0], a[1]}, 0, -10);
        QCOMPARE(state.trackName(state.find(a[0])->track), QString("V3"));
    }

    void lockedTracksRefuseEdits()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 1), -1, -1, 0, 0, 3, false);
        state.setTrackFlag(0, "locked", true);
        QVERIFY(!state.move(state.withLinked({a[0]}), 10, 0));
        QVERIFY(state.split({a[0]}, 10).isEmpty());
        QVERIFY(!state.remove({a[0]}, false));
    }

    void trimRespectsSourceAndNeighbors()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 2), -1, -1, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 2), -1, -1, 60, 0, 3, false);
        QVERIFY(!state.trim(a[0], false, 30, false)); // b is in the way
        QVERIFY(state.trim(b[0], true, 20, false));
        QCOMPARE(state.find(b[0])->start, 80);
        QCOMPARE(state.find(b[1])->start, 80); // linked audio follows
        QCOMPARE(state.find(b[0])->in, 20);
        QVERIFY(state.trim(b[0], true, -100, false)); // only back to the source start
        QCOMPARE(state.find(b[0])->start, 60);
        QCOMPARE(state.find(b[0])->in, 0);
        QVERIFY(!state.trim(b[0], false, 500, false)); // already at the source end
        QVERIFY(state.trim(b[0], false, -20, false));
        QVERIFY(state.trim(b[0], false, 500, false)); // only back to the source end
        QCOMPARE(state.find(b[0])->duration, 60);
    }

    void rippleTrimShiftsLaterClips()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 2), -1, -1, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 2), -1, -1, 60, 0, 3, false);
        QVERIFY(state.trim(a[0], false, -15, true));
        QCOMPARE(state.find(a[0])->duration, 45);
        QCOMPARE(state.find(b[0])->start, 45);
        QCOMPARE(state.find(b[1])->start, 45);
        QVERIFY(state.trim(b[0], true, 10, true)); // head ripple keeps the start
        QCOMPARE(state.find(b[0])->start, 45);
        QCOMPARE(state.find(b[0])->in, 10);
        QCOMPARE(state.duration(), 95);
    }

    void rollMovesTheCut()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 4), 0, 2'000'000, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 4), 1'000'000, 3'000'000, 60, 0, 3, false);
        QVERIFY(state.roll(b[0], true, -10));
        QCOMPARE(onTrack(state, 0, 0)->duration, 50);
        QCOMPARE(state.find(b[0])->start, 50);
        QCOMPARE(state.find(b[0])->in, 20);
        QCOMPARE(state.duration(), 120);
    }

    void slipStaysInsideTheSource()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 3), 1'000'000, 2'000'000, 0, 0, 3, false);
        QVERIFY(state.slip({a[0]}, 100));
        QCOMPARE(state.find(a[0])->in, 60);
        QCOMPARE(state.find(a[1])->in, 60);
        QCOMPARE(state.find(a[0])->start, 0);
    }

    void splitKeepsHalvesLinked()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        const QList<int> made = state.split(a, 40);
        QCOMPARE(made.size(), 2);
        QCOMPARE(state.find(made[0])->link, state.find(made[1])->link);
        QVERIFY(state.find(made[0])->link != state.find(a[0])->link);
        QCOMPARE(state.find(made[0])->in, 40);
        QCOMPARE(state.find(a[0])->duration, 40);
    }

    void rippleDeleteClosesTheGap()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 1), -1, -1, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 1), -1, -1, 30, 0, 3, false);
        QVERIFY(state.remove(a, true));
        QCOMPARE(state.find(b[0])->start, 0);
        QCOMPARE(state.find(b[1])->start, 0);
    }

    void liftAndExtract()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        TimelineState lifted = state;
        QVERIFY(lifted.lift(30, 60, false));
        QCOMPARE(lifted.duration(), 90);
        QVERIFY(!lifted.clipAt(0, 45));
        QVERIFY(state.lift(30, 60, true));
        QCOMPARE(state.duration(), 60);
        QCOMPARE(onTrack(state, 0, 45)->in, 60);
    }

    void transitionsBlendAcrossTheCut()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 4), 0, 2'000'000, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 4), 1'000'000, 3'000'000, 60, 0, 3, false);
        QVERIFY(state.setTransition(b[0], true, 20));
        QCOMPARE(state.find(a[0])->transOut, 20);
        const ClipSpan spanA = clipSpan(state, *state.find(a[0]));
        const ClipSpan spanB = clipSpan(state, *state.find(b[0]));
        QCOMPARE(spanA.to, 70);
        QCOMPARE(spanB.from, 50);
        QVERIFY(clipStrength(state, *state.find(b[0]), 50, false) < 0.1);
        QVERIFY(clipStrength(state, *state.find(b[0]), 69, false) > 0.9);
        QCOMPARE(clipStrength(state, *state.find(a[0]), 65, false), 1.0); // outgoing picture stays solid
        // A lone edge fades to black inside the clip.
        QVERIFY(state.setTransition(b[0], false, 30));
        QVERIFY(clipStrength(state, *state.find(b[0]), 119, false) < 0.05);
    }

    void snapFindsNearbyEdges()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 1), -1, -1, 0, 0, 3, false);
        bool snapped = false;
        QCOMPARE(state.snap(33, 5, {}, -1, &snapped), 30);
        QVERIFY(snapped);
        QCOMPARE(state.snap(40, 5, {}, -1), 40);
        QCOMPARE(state.snap(52, 5, {}, 50), 50);
    }

    void jsonRoundTrips()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 1), -1, -1, 90, 1, 4, false);
        state.setParam(b[0], 1, "opacity", 50, 0);
        state.setAnimated(b[0], 0, "rotation", true, 0);
        state.setParam(b[0], 0, "rotation", 12.5, 20);
        state.addEffect(b[0], "lumetri");
        state.toggleMarker(42);
        state.setInOut(10, 80);
        const TimelineState loaded = TimelineState::fromJson(QJsonDocument::fromJson(QJsonDocument(state.toJson()).toJson()).object());
        for (int i = 0; i < state.clips.size(); ++i) {
            const Clip &a = state.clips[i], &b = loaded.clips[i];
            QCOMPARE(a.effects.size(), b.effects.size());
            for (int e = 0; e < a.effects.size(); ++e) {
                QCOMPARE(a.effects[e].type, b.effects[e].type);
                QCOMPARE(a.effects[e].params.keys(), b.effects[e].params.keys());
                QCOMPARE(a.effects[e].strings, b.effects[e].strings);
                QVERIFY2(a.effects[e].params == b.effects[e].params, qPrintable(a.effects[e].type));
            }
            QVERIFY2(a == b, qPrintable(QString::number(i)));
        }
        QCOMPARE(loaded, state);
    }

    void sanitizeDropsBrokenClips()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        QJsonObject json = state.toJson();
        QJsonArray clips = json.value("clips").toArray();
        QJsonObject bad = clips.at(0).toObject();
        bad["track"] = 99;
        clips.append(bad);
        QJsonObject wrongKind = clips.at(0).toObject();
        wrongKind["track"] = 4; // a video clip on an audio track
        wrongKind["id"] = 77;
        clips.append(wrongKind);
        json["clips"] = clips;
        json["fps"] = QJsonArray{0, 0};
        const TimelineState loaded = TimelineState::fromJson(json);
        QCOMPARE(loaded.clips.size(), 2);
        QCOMPARE(loaded.fpsNum, 30);
    }

    void timelineUndoesAndRedoes()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        QSignalSpy rows(&timeline, &QAbstractItemModel::rowsInserted);
        const QVariantList ids = timeline.placeMedia(m_colors, 0);
        QCOMPARE(ids.size(), 2);
        QCOMPARE(timeline.rowCount(), 2);
        QCOMPARE(timeline.selection().size(), 2);
        QVERIFY(timeline.moveClips(timeline.dragGroup(ids[0].toInt()), 15, 0));
        QCOMPARE(timeline.clip(ids[1].toInt()).value("start").toLongLong(), 15);
        timeline.undo();
        QCOMPARE(timeline.clip(ids[0].toInt()).value("start").toLongLong(), 0);
        timeline.undo();
        QCOMPARE(timeline.rowCount(), 0);
        timeline.redo();
        QCOMPARE(timeline.rowCount(), 2);
        QCOMPARE(timeline.history().size(), 3);
    }

    void timelineMergesSliderEdits()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const int id = timeline.placeMedia(m_colors, 0).first().toInt();
        for (double v = 90; v > 40; v -= 10)
            timeline.setParam(id, 1, "opacity", v, 0);
        QCOMPARE(timeline.undoStack()->count(), 2);
        timeline.undo();
        QCOMPARE(timeline.state().find(id)->param("opacity", "opacity", 0, -1), 100.0);
    }

    void parsesTimecodes()
    {
        Timeline timeline;
        QCOMPARE(timeline.parseTimecode("00:00:01:15", -1), 45);
        QCOMPARE(timeline.parseTimecode("115", -1), 45);
        QCOMPARE(timeline.parseTimecode("1:00:00:00", -1), 108000);
        QCOMPARE(timeline.parseTimecode("nope", -1), -1);
    }

    // ---- Media ------------------------------------------------------------------

    void probesMedia()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        QVERIFY2(info.valid, qPrintable(info.error));
        QVERIFY(info.hasVideo && info.hasAudio);
        QCOMPARE(info.width, 64);
        QCOMPARE(info.fps(), 10.0);
        QVERIFY(qAbs(info.durationUs - 3'000'000) < 100'000);
        QVERIFY(!MediaInfo::probe(m_media.filePath("missing.mp4")).valid);
        QFile junk(m_media.filePath("junk.mp4"));
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write(QByteArray(4096, 'x'));
        junk.close();
        QVERIFY(!MediaInfo::probe(junk.fileName()).valid);
    }

