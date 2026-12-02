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

