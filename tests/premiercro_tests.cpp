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
#include "captionexport.h"
#include "avidexport.h"
#include "p2export.h"
#include "mediainfo.h"
#include "mediajobs.h"
#include "gpurenderer.h"
#include "interchange.h"
#include "mediapool.h"
#include "presetlibrary.h"
#include "project.h"
#include "theme.h"
#include "timeline.h"
#include "timelinestate.h"
#include "translator.h"
#include "keymap.h"
#include "settings.h"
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

    void decodesTheRightFrameForwardAndBack()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        for (const bool hardware : {false, true}) {
            VideoDecoder decoder(m_colors, hardware);
            QVERIFY(decoder.isOpen());
            auto colorAt = [&](qint64 us) { return QColor(decoder.frameAt(us).pixel(32, 24)); };
            QVERIFY(colorAt(500'000).red() > 200);
            QVERIFY(colorAt(1'500'000).green() > 200);
            QVERIFY(colorAt(2'500'000).blue() > 200);
            QVERIFY(colorAt(200'000).red() > 200);     // backwards seek
            QVERIFY(colorAt(9'000'000).blue() > 200);  // past the end holds the last frame
            for (qint64 us = 0; us < 3'000'000; us += 100'000) // every frame in order
                QVERIFY(!decoder.frameAt(us).isNull());
            QCOMPARE(decoder.frameAt(0, QSize(32, 32)).size(), QSize(32, 24));
        }
    }

    void decodesAudio()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        AudioDecoder decoder(m_tone);
        QVERIFY(decoder.isOpen());
        std::vector<float> buffer(4800 * 2);
        auto peak = [&] {
            float p = 0;
            for (float v : buffer)
                p = qMax(p, std::abs(v));
            return p;
        };
        decoder.read(0, 4800, buffer.data());
        QVERIFY(peak() > 0.05);
        decoder.read(48000, 4800, buffer.data()); // a jump
        QVERIFY(peak() > 0.05);
        decoder.read(48000 * 10, 4800, buffer.data()); // past the end
        QCOMPARE(peak(), 0.0f);
        decoder.read(-4800, 4800, buffer.data()); // before the start
        QCOMPARE(peak(), 0.0f);
    }

    void composesLayersWithOpacityAndDissolves()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(info, -1, -1, 0, 0, 3, false);
        QCOMPARE(state.fps(), 10.0);
        Compositor compositor(RenderOptions{false});

        QImage frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(QColor(frame.pixel(32, 24)).red() > 200);

        state.setParam(ids[0], 1, "opacity", 50, 0);
        frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(qAbs(QColor(frame.pixel(32, 24)).red() - 128) < 20);

        state.setParam(ids[0], 1, "opacity", 100, 0);
        // Red second, then the blue second, dissolving across the cut. The
        // outgoing clip plays on into its handle (green) under the blue.
        state = TimelineState::makeDefault();
        state.place(info, 0, 1'000'000, 0, 0, 3, false);
        const int second = state.place(info, 2'000'000, 3'000'000, 10, 0, 3, false).first();
        QVERIFY(state.setTransition(second, true, 6));
        frame = Compositor::flatten(compositor.layers(state, 10, 1.0), QSize(64, 48));
        const QColor mid(frame.pixel(32, 24));
        QVERIFY2(mid.green() > 60 && mid.blue() > 60 && mid.red() < 40, qPrintable(mid.name()));
        frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(QColor(frame.pixel(32, 24)).red() > 200);

        std::vector<float> audio(4800 * 2);
        compositor.mixAudio(state, 0, 4800, audio.data());
        QVERIFY(*std::max_element(audio.begin(), audio.end()) > 0.05f);
        state.setTrackFlag(3, "muted", true);
        compositor.mixAudio(state, 0, 4800, audio.data());
        QCOMPARE(*std::max_element(audio.begin(), audio.end()), 0.0f);
    }

    void showsOfflineMedia()
    {
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("/nowhere/gone.mp4", 2), -1, -1, 0, 0, 3, false);
        Compositor compositor(RenderOptions{false});
        const FrameLayers frame = compositor.layers(state, 3, 0.25);
        QCOMPARE(frame.layers.size(), 1);
        QVERIFY(QColor(frame.layers[0].image.pixel(2, 2)).red() > 100);
    }

    void exportsAFile()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false);
        const QString out = m_media.filePath("out.mp4");
        QString error;
        const bool ok = Exporter::run(single(state), 0, state.duration(), out, "h264", [](double) { return true; }, &error);
        QVERIFY2(ok, qPrintable(error));
        const MediaInfo exported = MediaInfo::probe(out);
        QVERIFY(exported.valid && exported.hasAudio && exported.hasVideo);
        QVERIFY(qAbs(exported.durationUs - 3'000'000) < 200'000);
        QVERIFY(!QFile::exists(m_media.filePath(".out.mp4.partial")));

        QVERIFY(!Exporter::run(single(state), 0, state.duration(), out, "h264", [](double p) { return p < 0.5; }, &error));
        QVERIFY(QFile::exists(out)); // a canceled export leaves the old file alone
    }

    void projectFilesRoundTrip()
    {
        QTemporaryDir dir;
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("/media/a.mp4", 3), -1, -1, 0, 0, 3, false);
        const QString path = dir.filePath("p.pcro");
        QString error;
        QVERIFY(Project::writeFile(path, {"/media/a.mp4"}, {{"/media/a.mp4", {1000, 2000}}}, state, &error));
        Project::Document document;
        QVERIFY(Project::readFile(path, &document, &error));
        QCOMPARE(document.state(), state);
        QCOMPARE(document.marks.value("/media/a.mp4").second, 2000);

        QFile broken(dir.filePath("broken.pcro"));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("{\"app\": \"something else\"}");
        broken.close();
        QVERIFY(!Project::readFile(broken.fileName(), &document, &error));
    }

    void projectOffersRecoveryAfterACrash()
    {
        QTemporaryDir dir;
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("/media/a.mp4", 3), -1, -1, 0, 0, 3, false);
        QString error;
        // pid 1 is never a dead Premiercro, so use one that can't exist.
        QVERIFY(Project::writeFile(dir.filePath("autosave-999999999.pcro"), {}, {}, state, &error));
        MediaPool pool;
        Timeline timeline(&pool);
        Project project(&pool, &timeline, dir.path());
        QVERIFY(project.recoveryAvailable());
        QVERIFY(project.restoreRecovery());
        QCOMPARE(timeline.rowCount(), 2);
        QVERIFY(project.dirty());
        QVERIFY(!project.recoveryAvailable());
    }

    void keyframesInterpolateOnSourceTime()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 4), -1, -1, 0, 0, 3, false);
        QVERIFY(state.setAnimated(a[0], 1, "opacity", true, 0));
        QVERIFY(state.setParam(a[0], 1, "opacity", 0, 30));
        QCOMPARE(state.find(a[0])->param("opacity", "opacity", 15, -1), 50.0);
        // Splitting keeps the animation on the content.
        const QList<int> right = state.split({a[0]}, 20);
        const Clip *piece = state.find(right[0]);
        QCOMPARE(piece->param("opacity", "opacity", piece->sourceAt(25), -1), 100.0 / 6);
        QVERIFY(state.toggleKey(a[0], 1, "opacity", 30));
        QCOMPARE(state.find(a[0])->effect("opacity")->params["opacity"].keys.size(), 1);
    }

    void speedChangesDurationAndSourceMapping()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 4), 0, 2'000'000, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 4), -1, -1, 60, 0, 3, false);
        QVERIFY(state.setSpeed(a, 2.0, false, true));
        QCOMPARE(state.find(a[0])->duration, 30);
        QCOMPARE(state.find(b[0])->start, 30); // rippled
        QCOMPARE(state.find(a[0])->sourceAt(10), 20.0);
        QVERIFY(state.setSpeed(a, 2.0, true, true));
        QCOMPARE(state.find(a[0])->sourceAt(0), 58.0);
        // Slower without ripple can't run into the neighbor.
        QVERIFY(!state.setSpeed(a, 0.5, false, false) || state.find(a[0])->duration == 30);
    }

    void titlesAndNestedSequencesRender()
    {
        TimelineState inner = TimelineState::makeDefault();
        const int title = inner.placeTitle(0, 0, 30, "Hello");
        QVERIFY(title > 0);
        QVERIFY(inner.setString(title, 0, "color", "#ff0000"));
        inner.find(title)->effect("text")->params["size"].value = 300;
        SequenceSet set;
        set.root = 1;
        set.sequences.insert(2, inner);
        TimelineState outer = TimelineState::makeDefault();
        outer.place(fakeMedia("sequence://2", 1), -1, -1, 0, 0, 3, false);
        set.sequences.insert(1, outer);
        Compositor compositor(RenderOptions{false});
        const FrameLayers frame = compositor.layers(set, 5, 0.5);
        QCOMPARE(frame.layers.size(), 1);
        QCOMPARE(frame.layers[0].kind, Layer::Nested);
        QCOMPARE(frame.layers[0].nested->layers.size(), 1);
        const QImage image = Compositor::flatten(frame, QSize(320, 180));
        bool red = false;
        for (int x = 60; x < 260 && !red; ++x)
            red = QColor(image.pixel(x, 90)).red() > 150;
        QVERIFY(red);
    }

    void copyPasteAndInsert()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const QVariantList ids = timeline.placeMedia(m_colors, 0);
        QVERIFY(timeline.addEffect(ids, "bw"));
        QVERIFY(timeline.copySelection());
        QVERIFY(timeline.paste(30, false));
        QCOMPARE(timeline.rowCount(), 4);
        QCOMPARE(timeline.duration(), 60);
        QVERIFY(timeline.paste(0, true));
        QCOMPARE(timeline.duration(), 90);
    }

    void multipleSequencesUndoAcrossTabs()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        timeline.placeMedia(m_colors, 0);
        const int second = timeline.newSequence("B", 1280, 720, 25, 1);
        QCOMPARE(timeline.activeSequence(), second);
        QCOMPARE(timeline.frameWidth(), 1280);
        QVERIFY(timeline.placeMedia(QString("sequence://%1").arg(second), 0).isEmpty()); // not inside itself
        QCOMPARE(timeline.placeMedia("sequence://1", 0).size(), 2);
        timeline.openSequence(1);
        QCOMPARE(timeline.rowCount(), 2);
        timeline.undo(); // the nest happened in B: undo shows B again
        QCOMPARE(timeline.activeSequence(), second);
        QCOMPARE(timeline.rowCount(), 0);
        QCOMPARE(timeline.scene().sequences.size(), 2);
    }

    void exportRendersEffectsOnGpuOrCpu()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(info, -1, -1, 0, 0, 3, false);
        state.addEffect(ids[0], "bw");
        const QString out = m_media.filePath("fx.mp4");
        for (const bool gpu : {true, false}) {
            QString error, renderer;
            QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, gpu, {}, &renderer),
                     qPrintable(error));
            VideoDecoder decoder(out, false);
            const QColor c(decoder.frameAt(300'000).pixel(32, 24));
            // Black & White turns pure red into a dark grey on either renderer.
            QVERIFY2(qAbs(c.red() - c.green()) < 25 && c.red() > 20 && c.red() < 120, qPrintable(c.name() + " " + renderer));
        }
    }

    void captionsBurnInAndSrt()
    {
        TimelineState state = TimelineState::makeDefault();
        // SubRip in, with Windows line ends and a comma for milliseconds.
        const QString srt = "1\r\n00:00:00,500 --> 00:00:01,500\r\nHello there\r\n\r\n"
                            "2\r\n00:00:02,000 --> 00:00:03,000\r\nTwo lines\r\nof text\r\n";
        QCOMPARE(state.addSrt(srt), 2);
        QCOMPARE(state.captions.size(), 2);
        QCOMPARE(state.captions[0].start, state.usToFrames(500'000));
        QCOMPARE(state.captions[1].text, QString("Two lines\nof text"));
        QVERIFY(state.captionAt(state.usToFrames(1'000'000)));
        QVERIFY(!state.captionAt(state.usToFrames(1'800'000)));
        // And out again, then back in, unchanged.
        TimelineState again = TimelineState::makeDefault();
        QCOMPARE(again.addSrt(state.toSrt()), 2);
        QCOMPARE(again.captions[1].text, state.captions[1].text);
        QCOMPARE(TimelineState::fromJson(state.toJson()).captions, state.captions);

        // Burned in: the bottom of a black frame gets the caption's box
        // and white text.
        const int at = int(state.usToFrames(1'000'000));
        Compositor compositor;
        const QImage frame = Compositor::flatten(compositor.layers(state, at, 1.0), QSize(320, 180));
        int bright = 0;
        for (int y = 120; y < 180; ++y)
            for (int x = 0; x < 320; ++x)
                bright += QColor(frame.pixel(x, y)).value() > 200;
        QVERIFY2(bright > 20, qPrintable(QString::number(bright)));
        state.showCaptions = false;
        const QImage hidden = Compositor::flatten(compositor.layers(state, at, 1.0), QSize(320, 180));
        QCOMPARE(QColor(hidden.pixel(160, 165)).value(), 0);
    }

    void countingLeader()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.placeSynthetic("leader", 0, 0, state.tracks.size() - 1, 8 * 30);
        QCOMPARE(ids.size(), 2); // picture and the 2-pop
        // Counting: grey with the sweep; after the 2, black.
        const QImage counting = Compositor::leaderImage(QSize(320, 180), 0.5, 30);
        QVERIFY(QColor(counting.pixel(5, 5)).value() > 50);
        QVERIFY(QColor(Compositor::leaderImage(QSize(320, 180), 7, 30).pixel(160, 90)).value() < 5);
        // The pop sounds at six seconds, for one frame, and nowhere else.
        Compositor compositor;
        std::vector<float> audio(4800 * 2);
        compositor.mixAudio(state, 6 * 48000, 1600, audio.data());
        float peak = 0;
        for (int i = 0; i < 1600 * 2; ++i)
            peak = std::max(peak, std::abs(audio[i]));
        QVERIFY(peak > 0.2f);
        compositor.mixAudio(state, 3 * 48000, 4800, audio.data());
        peak = 0;
        for (float v : audio)
            peak = std::max(peak, std::abs(v));
        QCOMPARE(peak, 0.0f);
    }

    void rollingTitles()
    {
        TimelineState state = TimelineState::makeDefault();
        const int id = state.placeTitle(0, 0, 100, "Credits");
        QVERIFY(id);
        Clip *clip = state.find(id);
        clip->effects.append(effects::make("roll"));
        const QSizeF frame(state.width, state.height);
        // Roll, starting and ending off screen: below the frame at the
        // start, above it at the end, halfway through at the middle.
        const QPointF first = Compositor::rollOffset(*clip, 0, 0, frame);
        const QPointF last = Compositor::rollOffset(*clip, 100, 0, frame);
        QVERIFY2(first.y() > state.height / 2.0, qPrintable(QString("%1 %2 %3").arg(first.y()).arg(clip->effects.size()).arg(clip->effects.first().type)));
        QVERIFY(last.y() < -state.height / 2.0 + 200);
        QCOMPARE(first.x(), 0.0);
        const QPointF middle = Compositor::rollOffset(*clip, 50, 0, frame);
        QVERIFY(std::abs(middle.y() - (first.y() + last.y()) / 2) < 1);
        // Crawl left moves sideways.
        clip->effect("roll")->params["mode"] = Param{1, {}};
        QVERIFY(Compositor::rollOffset(*clip, 0, 0, frame).x() > Compositor::rollOffset(*clip, 100, 0, frame).x());
    }

    void dropFrameTimecode()
    {
        TimelineState state = TimelineState::makeDefault();
        state.setFormat(1920, 1080, 30000, 1001);
        QVERIFY(state.usesDropFrame());
        // The first minute skips ;00 and ;01; every tenth minute doesn't.
        QCOMPARE(state.timecode(1799), QString("00:00:59;29"));
        QCOMPARE(state.timecode(1800), QString("00:01:00;02"));
        QCOMPARE(state.timecode(17982), QString("00:10:00;00"));
        QCOMPARE(state.framesFromTimecode(0, 1, 0, 2), qint64(1800));
        QCOMPARE(state.framesFromTimecode(0, 10, 0, 0), qint64(17982));
        // An hour of 29.97 drop-frame is 107892 frames, exactly an hour.
        QCOMPARE(state.framesFromTimecode(1, 0, 0, 0), qint64(107892));
        state.dropFrame = false;
        QCOMPARE(state.timecode(1800), QString("00:01:00:00"));
        state.setFormat(1920, 1080, 25, 1);
        QVERIFY(!state.usesDropFrame());
    }

    void multicamSyncAndAngles()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Camera 2: the same shot with its sound half a second later.
        const QString late = m_media.filePath("late.mp4");
        QVERIFY(ffmpeg({"-i", m_colors, "-af", "adelay=500|500", "-c:v", "copy", "-c:a", "aac", late}));
        MediaPool pool;
        pool.load({m_colors, late}, {});
        Timeline timeline(&pool);
        const int id = timeline.createMulticam({m_colors, late}, "Interview", true);
        QVERIFY(id > 0);
        const TimelineState &cams = timeline.scene().sequences.value(id);
        QVERIFY(cams.multicam);
        // Lined up by sound: camera 1 starts half a second after camera 2.
        qint64 start1 = -1, start2 = -1;
        for (const Clip &c : cams.clips)
            if (c.video)
                (c.path == m_colors ? start1 : start2) = c.start;
        QVERIFY2(std::abs((start1 - start2) - cams.usToFrames(500'000)) <= 1,
                 qPrintable(QString("%1 %2").arg(start1).arg(start2)));
        // Nested, it shows one angle; switching cuts to the other.
        const QVariantList placed = timeline.placeMedia(QString("sequence://%1").arg(id), 0);
        QVERIFY(!placed.isEmpty());
        const int clip = timeline.multicamClipAt(8);
        QVERIFY(clip);
        QCOMPARE(timeline.multicamAngles(clip, 8).size(), 2);
        QVERIFY(timeline.switchAngle(clip, 8, 1));
        int angles = 0;
        for (const Clip &c : timeline.state().clips)
            if (c.kind == "sequence" && c.video)
                angles += c.angle;
        QCOMPARE(angles, 1); // split at 8: the first part on camera 1, the rest on camera 2
        // Rendering a nested multicam draws a single camera.
        Compositor compositor(RenderOptions{false});
        const FrameLayers layers = compositor.layers(timeline.scene(), 9, 1.0);
        QCOMPARE(layers.layers.size(), 1);
        QCOMPARE(layers.layers[0].nested->layers.size(), 1);
    }

    void attachAndBuildProxies()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        QTemporaryDir cache;
        Compositor::setCacheDirectory(cache.path());
        ProxyManager proxies;
        // Attach: a file made elsewhere stands in at once.
        QVERIFY(proxies.attach(m_colors, m_colors));
        QCOMPARE(proxies.status(m_colors), QString("ready"));
        QVERIFY(proxies.remove(m_colors));
        // Build as ProRes Proxy.
        proxies.setCodec("prores");
        proxies.setHeight(180);
        proxies.create({m_colors});
        QTRY_COMPARE_WITH_TIMEOUT(proxies.status(m_colors), QString("ready"), 30'000);
        QCOMPARE(MediaInfo::probe(Compositor::proxyPathFor(m_colors)).videoCodec, QString("prores"));
    }

    void frameBlending()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors); // red, then green, a second each at 10 fps
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false).first();
        QVERIFY(state.setSpeed({id}, 0.5, false, false));
        // Frame 19 at half speed is source frame 9.5: halfway from the last
        // red frame to the first green one.
        Compositor sampling(RenderOptions{false});
        const QColor sampled = Compositor::flatten(sampling.layers(state, 19, 1.0), QSize(64, 48)).pixelColor(32, 24);
        state.find(id)->interpolation = 1;
        Compositor blending(RenderOptions{false});
        const QColor blended = Compositor::flatten(blending.layers(state, 19, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(sampled.green() < 80 || sampled.red() < 80, qPrintable(sampled.name()));
        QVERIFY2(blended.red() > 70 && blended.green() > 70, qPrintable(blended.name()));
    }

    void interpretFootage()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        const MediaInfo native = MediaInfo::probe(m_colors); // 10 fps, three seconds
        pool.interpret({m_colors}, 5, 1);                     // assumed 5 fps: half speed
        const MediaInfo slow = *pool.info(m_colors);
        QCOMPARE(slow.fps(), 5.0);
        QVERIFY(std::abs(slow.durationUs - native.durationUs * 2) < 50'000);
        // Placed now, the clip is twice as long and frame 15 (1.5 s in the
        // sequence) shows what was at 0.75 s: still the red first second.
        Timeline timeline(&pool);
        timeline.placeMedia(m_colors, 0);
        Compositor compositor(RenderOptions{false});
        const int at = int(timeline.state().usToFrames(1'500'000));
        const QColor c = Compositor::flatten(compositor.layers(timeline.state(), at, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(c.red() > 150 && c.green() < 100, qPrintable(c.name()));
        // And back.
        pool.interpret({m_colors}, 0, 1);
        QCOMPARE(pool.info(m_colors)->fps(), native.fps());
        QCOMPARE(MediaInfo::interpretation(m_colors), 1.0);
    }

    void subclipsAndOffline()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        const QString key = pool.makeSubclip(m_colors, "Green part", 1'000'000, 2'000'000);
        QVERIFY(key.startsWith("subclip://"));
        QCOMPARE(pool.subclips().size(), 1);
        // Placing the subclip's stretch puts green on the timeline.
        Timeline timeline(&pool);
        const QVariantMap sub = pool.subclips().first().toMap();
        const QVariantList ids = timeline.placeMedia(sub["path"].toString(), 0, -1, false, sub["inUs"].toLongLong(), sub["outUs"].toLongLong());
        QVERIFY(!ids.isEmpty());
        Compositor compositor(RenderOptions{false});
        QColor c = Compositor::flatten(compositor.layers(timeline.state(), 2, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(c.green() > 150 && c.red() < 100, qPrintable(c.name()));
        // Offline: drawn as offline (not green), and listed for linking.
        pool.makeOffline({m_colors});
        QVERIFY(pool.offlinePaths().contains(m_colors));
        Compositor fresh(RenderOptions{false});
        c = Compositor::flatten(fresh.layers(timeline.state(), 2, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(!(c.green() > 150 && c.red() < 100), qPrintable(c.name()));
        // Both survive saving the project's organization.
        const QJsonObject saved = pool.organization();
        MediaPool again;
        again.load({m_colors}, {});
        again.setOrganization(saved);
        QCOMPARE(again.subclips().size(), 1);
        QVERIFY(again.isForcedOffline(m_colors));
        again.makeOffline({});
        Compositor::setForcedOffline({});
    }

    void importFoldersAsBins()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        QTemporaryDir work;
        QDir(work.path()).mkpath("Shoot/Day 1");
        QVERIFY(QFile::copy(m_colors, work.filePath("Shoot/a.mp4")));
        QVERIFY(QFile::copy(m_tone, work.filePath("Shoot/Day 1/b.wav")));
        QFile(work.filePath("Shoot/notes.txt")).open(QIODevice::WriteOnly);
        MediaPool pool;
        pool.importFiles({work.filePath("Shoot")});
        QTRY_COMPARE_WITH_TIMEOUT(pool.count(), 2, 10'000);
        QCOMPARE(pool.bins().size(), 2);
        const int shoot = pool.binOf(work.filePath("Shoot/a.mp4"));
        QCOMPARE(pool.binName(shoot), QString("Shoot"));
        const int day = pool.binOf(work.filePath("Shoot/Day 1/b.wav"));
        QCOMPARE(pool.binName(day), QString("Day 1"));
        QCOMPARE(pool.binParent(day), shoot);
    }

    void essentialSound()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_tone}, {});
        Timeline timeline(&pool);
        const QVariantList ids = timeline.placeMedia(m_tone, 0);
        QVERIFY(!ids.isEmpty());
        int audio = 0;
        for (const QVariant &id : ids)
            if (!timeline.state().find(id.toInt())->video)
                audio = id.toInt();
        QVERIFY(audio);
        // Loudness: matching lands within a dB of the target.
        const double before = timeline.measureLoudness(audio);
        QVERIFY2(before > -40 && before < 0, qPrintable(QString::number(before)));
        QCOMPARE(timeline.matchLoudness({audio}, -23), 1);
        const double level = timeline.state().find(audio)->effect("volume")->params["level"].value;
        QVERIFY2(std::abs(before + level - (-23)) < 0.01, qPrintable(QString::number(level)));

        // Ducking: a dialogue clip from frame 10 to 30 dips this one there.
        TimelineState state = timeline.state();
        Clip talk = *state.find(audio);
        QVERIFY(timeline.setClipValue({audio}, "soundType", "music"));
        QCOMPARE(timeline.state().find(audio)->soundType, QString("music"));
        // A second copy on another audio track, tagged dialogue.
        const QVariantList second = timeline.placeMedia(m_tone, 10, timeline.state().find(audio)->track + 1);
        int dialogue = 0;
        for (const QVariant &id : second)
            if (timeline.state().find(id.toInt()) && !timeline.state().find(id.toInt())->video)
                dialogue = id.toInt();
        if (dialogue) {
            QVERIFY(timeline.setClipValue({dialogue}, "soundType", "dialogue"));
            QCOMPARE(timeline.duck({audio}, 18, 5), 1);
            const Param &duckLevel = timeline.state().find(audio)->effect("volume")->params["level"];
            QVERIFY(duckLevel.keys.size() >= 2);
            const Clip *m = timeline.state().find(audio);
            QVERIFY(duckLevel.at(m->sourceAt(20)) < duckLevel.at(m->sourceAt(2)) - 10);
        }

        // Breakout to Mono: left here, right on the next audio track.
        const int clips = timeline.state().clips.size();
        QVERIFY(timeline.breakoutToMono(audio));
        QCOMPARE(timeline.state().clips.size(), clips + 1);
        QCOMPARE(timeline.state().find(audio)->channels, 1);
        QCOMPARE(timeline.state().clips.last().channels, 2);
        Q_UNUSED(talk)
    }

    void submixesAndSends()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_tone);
        TimelineState state = TimelineState::makeDefault();
        int audioTrack = -1;
        for (const int id : state.place(info, -1, -1, 0, 0, 3, false))
            if (!state.find(id)->video)
                audioTrack = state.find(id)->track;
        QVERIFY(audioTrack >= 0);
        auto peak = [&](const TimelineState &s) {
            Compositor compositor;
            std::vector<float> buffer(4800 * 2);
            compositor.mixAudio(s, 9600, 4800, buffer.data());
            float p = 0;
            for (float v : buffer)
                p = std::max(p, std::abs(v));
            return p;
        };
        const float direct = peak(state);
        QVERIFY2(direct > 0.05f, qPrintable(QString::number(direct)));
        // Routed through a submix at unity: the same level.
        state.submixes.append(Track{false});
        QVERIFY(state.setTrackFlag(audioTrack, "output", 0));
        QVERIFY(std::abs(peak(state) - direct) < 0.01f);
        // Muting the submix silences what feeds it.
        state.submixes[0].muted = true;
        QCOMPARE(peak(state), 0.0f);
        // A post-fader send at unity alongside the Mix output doubles it.
        state.submixes[0].muted = false;
        QVERIFY(state.setTrackFlag(audioTrack, "output", -1));
        state.bus(audioTrack)->sends.append(Send{0, 0, false});
        QVERIFY(std::abs(peak(state) - direct * 2) < 0.02f);
        // It all survives saving.
        const TimelineState back = TimelineState::fromJson(state.toJson());
        QCOMPARE(back.submixes.size(), 1);
        QCOMPARE(back.tracks[audioTrack].sends.size(), 1);
    }

    void reverbAndDenoise()
    {
        // Reverb: a click rings on after it.
        AudioFx reverb;
        QVector<Effect> chain{effects::make("reverb")};
        std::vector<float> buffer(48000 * 2, 0.0f);
        buffer[0] = buffer[1] = 1.0f;
        reverb.process(chain, 0, buffer.data(), 48000, 48000);
        float tail = 0;
        for (int i = 24000; i < 48000; ++i)
            tail = std::max(tail, std::abs(buffer[i * 2]));
        QVERIFY2(tail > 1e-4f, qPrintable(QString::number(tail)));

        // DeNoise: steady hiss gets quieter once the floor is learned,
        // while a loud tone passes.
        AudioFx denoise;
        QVector<Effect> clean{effects::make("denoise")};
        clean[0].params["amount"] = Param{80, {}};
        std::vector<float> hiss(48000 * 2 * 3);
        quint32 seed = 7;
        for (float &v : hiss) {
            seed = seed * 1664525u + 1013904223u;
            v = (float(seed >> 8) / float(1u << 24) - 0.5f) * 0.02f;
        }
        denoise.process(clean, 0, hiss.data(), 48000 * 3, 48000);
        double before = 0, after = 0;
        for (int i = 48000 * 2 * 2; i < 48000 * 2 * 3; ++i)
            after += hiss[i] * hiss[i];
        before = (0.02 * 0.02 / 12) * 48000 * 2; // the hiss's own energy over a second
        QVERIFY2(after < before * 0.5, qPrintable(QString("%1 %2").arg(after).arg(before)));
    }

    void copyPasteKeyframes()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        const QVariantList ids = timeline.placeMedia(m_colors, 0);
        const int video = ids.first().toInt();
        QVERIFY(timeline.addEffect({video}, "bw"));
        const int index = timeline.state().find(video)->effects.size() - 1;
        QVERIFY(timeline.setAnimated(video, index, "amount", true, 2));
        QVERIFY(timeline.setParam(video, index, "amount", 20, 2));
        QVERIFY(timeline.setParam(video, index, "amount", 80, 6));
        QCOMPARE(timeline.state().find(video)->effects[index].params["amount"].keys.size(), 2);
        // Two keys four frames apart, pasted at frame 14: they land at 14 and 18.
        const QVariantList copied{QVariantMap{{"type", "bw"}, {"index", index}, {"key", "amount"}, {"offset", 0}, {"value", 20}, {"interpolation", 1}},
                                  QVariantMap{{"type", "bw"}, {"index", index}, {"key", "amount"}, {"offset", 4}, {"value", 80}, {"interpolation", 0}}};
        QVERIFY(timeline.pasteKeys(video, copied, 14));
        const Param &amount = timeline.state().find(video)->effects[index].params["amount"];
        QCOMPARE(amount.keys.size(), 4);
        QCOMPARE(amount.at(timeline.state().find(video)->sourceAt(16)), 20.0); // hold from 14
        QVERIFY(timeline.deleteKeys(video, {QVariantMap{{"index", index}, {"key", "amount"}, {"frame", 14}},
                                            QVariantMap{{"index", index}, {"key", "amount"}, {"frame", 18}}}));
        QCOMPARE(timeline.state().find(video)->effects[index].params["amount"].keys.size(), 2);
        timeline.undo();
        QCOMPARE(timeline.state().find(video)->effects[index].params["amount"].keys.size(), 4);
    }

    void maintainPitchKeepsTheTone()
    {
        if (m_tone.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // The 1 kHz tone at double speed: varispeed doubles its pitch,
        // Maintain Audio Pitch keeps it.
        const MediaInfo info = MediaInfo::probe(m_tone);
        TimelineState state = TimelineState::makeDefault();
        const QList<int> ids = state.place(info, -1, -1, 0, 0, 3, false);
        int audio = 0;
        for (const int id : ids)
            if (!state.find(id)->video)
                audio = id;
        QVERIFY(audio);
        QVERIFY(state.setSpeed({audio}, 2.0, false, false));
        auto frequency = [&](const TimelineState &s) {
            Compositor compositor;
            std::vector<float> buffer(48000 / 2 * 2);
            compositor.mixAudio(s, 4800, 48000 / 2, buffer.data());
            int crossings = 0;
            for (size_t i = 2; i < buffer.size(); i += 2)
                crossings += (buffer[i - 2] < 0) != (buffer[i] < 0);
            return crossings; // per half second = Hz
        };
        const int varispeed = frequency(state);
        QVERIFY2(std::abs(varispeed - 2000) < 60, qPrintable(QString::number(varispeed)));
        state.setClipValue(audio, "maintainPitch", true);
        const int kept = frequency(state);
        QVERIFY2(std::abs(kept - 1000) < 60, qPrintable(QString::number(kept)));
    }

    void renderPreviewsFollowEdits()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        Compositor::setCacheDirectory(m_media.filePath("cache"));
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const int first = state.place(info, 0, 1'000'000, 0, 0, 3, false).first();
        const int second = state.place(info, 1'000'000, 2'000'000, 10, 0, 3, false).first();
        SequenceSet scene = single(state);
        // Plain media costs nothing; an effect makes it live; a blur, heavy.
        QCOMPARE(PreviewCache::cost(scene, 5), 0);
        scene.sequences[0].find(second)->effects.append(effects::make("bw"));
        QCOMPARE(PreviewCache::cost(scene, 15), 1);
        Effect blur = effects::make("blur");
        blur.params["blurriness"] = Param{20, {}};
        scene.sequences[0].find(second)->effects.append(blur);
        QCOMPARE(PreviewCache::cost(scene, 15), 2);

        // An edit outside a stretch leaves its signature alone; inside, not.
        const QByteArray before = PreviewCache::signature(scene, 10, 20);
        SequenceSet outside = scene;
        outside.sequences[0].find(first)->effects.append(effects::make("invert"));
        QCOMPARE(PreviewCache::signature(outside, 10, 20), before);
        SequenceSet inside = scene;
        inside.sequences[0].find(second)->effects.append(effects::make("invert"));
        QVERIFY(PreviewCache::signature(inside, 10, 20) != before);

        // Render it, then the player's compositor plays the preview.
        PreviewCache *cache = PreviewCache::instance();
        cache->setScene(scene);
        QVERIFY(cache->renderBar().size() >= 1);
        QCOMPARE(cache->renderBar().last().toMap()["state"].toString(), QString("heavy"));
        QStringList messages;
        connect(cache, &PreviewCache::message, this, [&](const QString &text) { messages.append(text); });
        cache->render(0, 20);
        QTRY_VERIFY_WITH_TIMEOUT(!cache->busy(), 60'000);
        QVERIFY2(!messages.join(" ").contains("stopped"), qPrintable(messages.join(" | ")));
        QCOMPARE(cache->renderBar().last().toMap()["state"].toString(), QString("rendered"));
        QString path;
        qint64 us = 0;
        QVERIFY(cache->lookup(scene.root, 15, &path, &us));
        RenderOptions options;
        options.usePreviews = true;
        Compositor compositor(options);
        const FrameLayers layers = compositor.layers(scene, 15, 1.0);
        QCOMPARE(layers.layers.size(), 1);
        QCOMPARE(int(layers.layers[0].kind), int(Layer::Frame));
        // An edit inside puts the preview out of date.
        cache->setScene(inside);
        QVERIFY(!cache->lookup(inside.root, 15, &path, &us));
        cache->deleteAll();
    }

    // ---- Export Settings: codec, effects, captions, metadata (checked with ffprobe) ----

    void exportCodecSettingsReachTheFile()
    {
        if (m_colors.isEmpty() || QStandardPaths::findExecutable("ffprobe").isEmpty())
            QSKIP("ffmpeg isn't installed");
        auto probe = [](const QString &path, const QStringList &extra = {}) {
            QProcess process;
            process.start("ffprobe", QStringList{"-v", "error", "-print_format", "json", "-show_streams", "-show_format",
                                                 "-show_chapters"} + extra + QStringList{path});
            process.waitForFinished(30'000);
            return QJsonDocument::fromJson(process.readAllStandardOutput()).object();
        };
        auto stream = [](const QJsonObject &json, const QString &type) {
            for (const QJsonValue &s : json.value("streams").toArray())
                if (s.toObject().value("codec_type").toString() == type)
                    return s.toObject();
            return QJsonObject();
        };
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false);
        state.toggleMarker(10);
        state.setMarker(10, Marker{10, 0, "Middle", "", 0});
        QString error;
        auto run = [&](const QString &name, const QString &preset, const QVariantMap &map, qint64 to = 30) {
            const QString out = m_media.filePath(name);
            const bool ok = Exporter::run(single(state), 0, to, out, preset, [](double) { return true; }, &error, false, {}, nullptr,
                                          Exporter::Settings::fromMap(map));
            if (!ok)
                qWarning("%s: %s", qPrintable(name), qPrintable(error));
            return ok ? out : QString();
        };

        // H.264: profile, level, key frames, CBR, metadata, chapters, start timecode.
        QString out = run("cbr.mp4", "h264", {{"profile", "main"}, {"level", "4.0"}, {"keyframeDistance", 4}, {"bitrateMode", "cbr"},
                                              {"videoKbps", 900}, {"title", "Hello"}, {"author", "Me"}, {"startTimecode", "01:00:00:00"}});
        QVERIFY(!out.isEmpty());
        QJsonObject json = probe(out);
        QCOMPARE(stream(json, "video").value("profile").toString(), QString("Main"));
        QCOMPARE(stream(json, "video").value("level").toInt(), 40);
        QCOMPARE(stream(json, "video").value("color_primaries").toString(), QString("bt709"));
        QCOMPARE(json.value("format").toObject().value("tags").toObject().value("title").toString(), QString("Hello"));
        QCOMPARE(json.value("chapters").toArray().size(), 2); // the opening, then the marker
        QCOMPARE(json.value("chapters").toArray().last().toObject().value("tags").toObject().value("title").toString(), QString("Middle"));
        QVERIFY(stream(json, "data").value("tags").toObject().value("timecode").toString().startsWith("01:00:00")
                || stream(json, "video").value("tags").toObject().value("timecode").toString().startsWith("01:00:00"));
        QProcess keys;
        keys.start("ffprobe", {"-v", "error", "-select_streams", "v", "-show_entries", "frame=key_frame", "-of", "csv=p=0", out});
        keys.waitForFinished(30'000);
        const QStringList flags = QString::fromUtf8(keys.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
        QVERIFY2(flags.count("1") >= 7, qPrintable(QString::number(flags.count("1")))); // a key frame every 4 of 30

        // Two passes.
        QVERIFY(!run("twopass.mp4", "h264", {{"bitrateMode", "vbr2"}, {"videoKbps", 500}}).isEmpty());

        // HEVC in Rec. 2100 PQ with HDR10 metadata.
        out = run("hdr.mp4", "hevc", {{"colorSpace", "rec2100pq"}, {"hdr10", true}, {"maxCll", 800}, {"maxFall", 300}});
        QVERIFY(!out.isEmpty());
        json = probe(out, {"-show_frames", "-read_intervals", "%+#1"});
        QCOMPARE(stream(json, "video").value("pix_fmt").toString(), QString("yuv420p10le"));
        QCOMPARE(stream(json, "video").value("color_transfer").toString(), QString("smpte2084"));
        QCOMPARE(stream(json, "video").value("color_primaries").toString(), QString("bt2020"));
        const QString frames = QString::fromUtf8(QJsonDocument(json.value("frames").toArray()).toJson());
        QVERIFY2(frames.contains("Content light level metadata") && frames.contains("\"max_content\": 800"), qPrintable(frames.left(400)));

        // ProRes 4444 keeps alpha; MPEG2 interlaced; DVD conforms its frame.
        out = run("alpha.mov", "prores", {{"profile", "4444"}, {"alpha", true}});
        QVERIFY(stream(probe(out), "video").value("pix_fmt").toString().startsWith("yuva444p"));
        out = run("fields.mpg", "mpeg2", {{"fieldOrder", "upper"}});
        QCOMPARE(stream(probe(out), "video").value("field_order").toString(), QString("tt"));
        out = run("dvd.mpg", "mpeg2_dvd", {});
        QCOMPARE(stream(probe(out), "video").value("width").toInt(), 720);
        QCOMPARE(stream(probe(out), "audio").value("codec_name").toString(), QString("ac3"));

        // Audio: codec, rate, channels; then separate streams.
        out = run("sound.mov", "prores", {{"audioCodec", "aac"}, {"sampleRate", 44100}, {"channels", 1}});
        QCOMPARE(stream(probe(out), "audio").value("codec_name").toString(), QString("aac"));
        QCOMPARE(stream(probe(out), "audio").value("sample_rate").toString(), QString("44100"));
        QCOMPARE(stream(probe(out), "audio").value("channels").toInt(), 1);
        QVERIFY(Exporter::run(single(state), 0, 30, m_media.filePath("split.mp4"), "h264", [](double) { return true; }, &error, false, {},
                              nullptr, Exporter::Settings::fromMap({{"muxer", "none"}})));
        QVERIFY(QFile::exists(m_media.filePath("split.264")) && QFile::exists(m_media.filePath("split.aac")));

        // Captions: embedded as timed text in MP4, CEA-608 in QuickTime, sidecar SCC that ffmpeg reads back.
        state.addCaption(5, 15, "Hello there");
        out = run("captions.mp4", "h264", {{"captions", "embed"}});
        QCOMPARE(stream(probe(out), "subtitle").value("codec_name").toString(), QString("mov_text"));
        out = run("captions.mov", "prores_lt", {{"captions", "embed"}});
        QCOMPARE(stream(probe(out), "subtitle").value("codec_name").toString(), QString("eia_608"));
        out = run("side.mp4", "h264", {{"captions", "sidecar"}, {"captionFormat", "scc"}});
        QProcess decode;
        decode.start("ffmpeg", {"-v", "error", "-i", m_media.filePath("side.scc"), "-f", "srt", "-"});
        decode.waitForFinished(30'000);
        QVERIFY(QString::fromUtf8(decode.readAllStandardOutput()).contains("Hello there"));

        // Time Tuner shortens by up to 10%; VR is marked spherical.
        out = run("tuned.mp4", "h264", {{"tuneSeconds", 2.8}});
        QVERIFY(std::abs(json.isEmpty() ? 0 : probe(out).value("format").toObject().value("duration").toString().toDouble() - 2.8) < 0.15);
        out = run("vr.mp4", "h264", {{"vr", true}, {"vrLayout", "overUnder"}});
        QVERIFY(QString::fromUtf8(QJsonDocument(probe(out)).toJson()).contains("Spherical"));

        // More formats.
        QVERIFY(!run("x.aif", "aiff", {}).isEmpty());
        QVERIFY(!run("x.wmv", "wmv", {}).isEmpty());
        QVERIFY(!run("x.mxf", "mxf_dnxhr", {{"width", 1280}, {"height", 720}}, 10).isEmpty());
        QVERIFY(!run("t.tif", "tiff", {}, 3).isEmpty());
        QCOMPARE(QDir(m_media.filePath("t")).entryList({"*.tif"}).size(), 3);
        QVERIFY(!run("e.exr", "exr", {}, 2).isEmpty());
        QCOMPARE(QDir(m_media.filePath("e")).entryList({"*.exr"}).size(), 2);
    }

    void exportFramingOverlaysAndLoudness()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false); // 64 × 48 red
        QString error;
        auto frame = [&](const QString &name, const QVariantMap &map) {
            const QString out = m_media.filePath(name);
            if (!Exporter::run(single(state), 0, 5, out, "png", [](double) { return true; }, &error, false, {}, nullptr,
                               Exporter::Settings::fromMap(map)))
                return QImage();
            return QImage(QDir(m_media.filePath(QFileInfo(name).completeBaseName())).filePath(QFileInfo(name).completeBaseName() + "_00001.png"));
        };
        // Fit letterboxes, Fill crops, Stretch fills.
        QImage image = frame("fit.png", {{"width", 128}, {"height", 48}});
        QVERIFY(QColor(image.pixel(2, 24)).value() < 30 && QColor(image.pixel(64, 24)).red() > 200);
        image = frame("fill.png", {{"width", 128}, {"height", 48}, {"scaling", "fill"}});
        QVERIFY(QColor(image.pixel(2, 24)).red() > 200);
        image = frame("stretch.png", {{"width", 128}, {"height", 48}, {"scaling", "stretch"}});
        QVERIFY(QColor(image.pixel(2, 24)).red() > 200);
        // Cropping the left half leaves black there... and scales the rest to fit.
        image = frame("crop.png", {{"cropLeft", 32}});
        QVERIFY(QColor(image.pixel(2, 24)).value() < 30);
        QVERIFY(QColor(image.pixel(32, 24)).red() > 200);
        // A timecode overlay puts a dark plate with white text in the corner.
        image = frame("tc.png", {{"width", 320}, {"height", 240}, {"timecodeOverlay", true}, {"timecodeSize", 10}});
        int white = 0;
        for (int y = 180; y < 240; ++y)
            for (int x = 0; x < 160; ++x)
                white += QColor(image.pixel(x, y)).lightness() > 200;
        QVERIFY2(white > 20, qPrintable(QString::number(white)));
        // A limiter keeps full red inside the legal range.
        image = frame("limited.png", {{"videoLimiter", true}});
        QVERIFY(QColor(image.pixel(32, 24)).red() <= 236);
        // Max depth renders through 16 bits a channel.
        image = frame("deep.png", {{"maxDepth", true}});
        QVERIFY(QColor(image.pixel(32, 24)).red() > 200);

        // Loudness Normalization lands the mix on the target.
        Exporter::Settings loud;
        loud.loudness = true;
        loud.loudnessTarget = -16;
        const QString out = m_media.filePath("loud.wav");
        QVERIFY2(Exporter::run(single(state), 0, 30, out, "wav", [](double) { return true; }, &error, false, {}, nullptr, loud), qPrintable(error));
        QProcess measure;
        measure.start("ffmpeg", {"-hide_banner", "-nostats", "-i", out, "-af", "ebur128", "-f", "null", "-"});
        measure.waitForFinished(30'000);
        const QString log = QString::fromUtf8(measure.readAllStandardError());
        const QRegularExpressionMatch m = QRegularExpression("I:\\s+(-?[0-9.]+) LUFS\\s+Threshold").match(log, log.lastIndexOf("Summary"));
        QVERIFY2(m.hasMatch() && std::abs(m.captured(1).toDouble() + 16) < 1.5, qPrintable(m.captured(1)));
    }

    void exportPresetsQueueAndCaptionFormats()
    {
        // Settings survive a round trip through a preset.
        QStandardPaths::setTestModeEnabled(true);
        QDir(Exporter::presetFolder()).removeRecursively();
        Exporter exporter;
        QVERIFY(exporter.savePreset("Web 720", "h264", {{"width", 1280}, {"height", 720}, {"bitrateMode", "vbr2"}, {"videoKbps", 4000}}));
        QCOMPARE(exporter.userPresets().size(), 1);
        const QVariantMap saved = exporter.userPresets().first().toMap();
        QCOMPARE(saved.value("presetId").toString(), QString("h264"));
        QCOMPARE(saved.value("settings").toMap().value("bitrateMode").toString(), QString("vbr2"));
        QVERIFY(exporter.exportPreset("Web 720", QDir::temp().filePath("premiercro-preset.json")));
        QVERIFY(exporter.deletePreset("Web 720"));
        QCOMPARE(exporter.importPreset(QDir::temp().filePath("premiercro-preset.json")), QString("Web 720"));
        QCOMPARE(exporter.userPresets().size(), 1);
        QDir(Exporter::presetFolder()).removeRecursively();
        QFile::remove(QDir::temp().filePath("premiercro-preset.json"));

        // The queue holds exports until it's started.
        exporter.setScene(single(TimelineState::makeDefault()));
        exporter.enqueue("/tmp/a.mp4", "h264", false, {}, "A");
        exporter.enqueue("/tmp/b.mp4", "h264", false, {}, "B");
        QCOMPARE(exporter.queue().size(), 2);
        exporter.removeFromQueue(0);
        QCOMPARE(exporter.queue().first().toMap().value("name").toString(), QString("B"));

        // Custom range.
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("a", 10), -1, -1, 0, 0, 3, false);
        qint64 from = 0, to = 0;
        Exporter::range(state, false, {{"rangeIn", 30}, {"rangeOut", 90}}, &from, &to);
        QCOMPARE(from, 30);
        QCOMPARE(to, 90);

        // CEA-608: odd parity, 32-column lines, the control codes SCC players expect.
        QCOMPARE(captionexport::parity(0x14), quint8(0x94));
        QCOMPARE(captionexport::parity(0x20), quint8(0x20));
        QCOMPARE(captionexport::wrap608("one two three four five six seven eight nine ten eleven").size(), 2);
        const QByteArray scc = captionexport::write("scc", {{1.0, 2.5, "Hi"}}, 29.97, true);
        QVERIFY(scc.startsWith("Scenarist_SCC V1.0"));
        QVERIFY(scc.contains("9420 9420 94ae 94ae") && scc.contains("942f 942f") && scc.contains("942c 942c"));
        QVERIFY(scc.contains("c8e9")); // "Hi" with parity
        // EBU STL: a 1024-byte header and a 128-byte block per caption.
        const QByteArray stl = captionexport::write("stl", {{1.0, 2.0, "One"}, {3.0, 4.0, "Two"}}, 25, false, "Title");
        QCOMPARE(stl.size(), 1024 + 2 * 128);
        QCOMPARE(stl.mid(3, 8), QByteArray("STL25.01"));
        QCOMPARE(stl.mid(1024 + 16, 3), QByteArray("One"));
        QCOMPARE(int(stl[1024 + 5 + 2]), 1); // starts at 00:00:01:00
        // Timed Text and WebVTT.
        const QByteArray ttml = captionexport::write("xml", {{1.5, 2.0, "A & B"}}, 25, false);
        QVERIFY(ttml.contains("begin=\"00:00:01.500\"") && ttml.contains("A &amp; B"));
        QVERIFY(captionexport::write("vtt", {{1.5, 2.0, "x"}}, 25, false).startsWith("WEBVTT"));
        // MacCaption: a CDP a frame, at the rate asked for.
        const QByteArray mcc = captionexport::write("mcc", {{0.5, 1.0, "Hi"}}, 25, false);
        QVERIFY(mcc.contains("Time Code Rate=25\n"));
        QVERIFY(QRegularExpression("\n00:00:00:00\t6101[0-9A-F]{2}9669").match(QString::fromLatin1(mcc)).hasMatch());
    }

    void exportEveryFormat()
    {
        if (m_colors.isEmpty() || QStandardPaths::findExecutable("ffprobe").isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Every format the Format menu offers writes what it says (ffprobe's codec name).
        const QHash<QString, QString> codecs{
            {"h264", "h264"}, {"hevc", "hevc"}, {"av1", "av1"}, {"vp9", "vp9"}, {"gif", "gif"}, {"prores", "prores"},
            {"prores_lt", "prores"}, {"prores_4444", "prores"}, {"dnxhr", "dnxhd"}, {"cineform", "cfhd"}, {"qt_animation", "qtrle"},
            {"qt_png", "png"}, {"mxf_xdcam", "mpeg2video"}, {"mxf_dnxhr", "dnxhd"}, {"mxf_prores", "prores"}, {"mxf_jpeg2000", "jpeg2000"},
            {"h264_bluray", "h264"}, {"mpeg2_bluray", "mpeg2video"}, {"mpeg2_dvd", "mpeg2video"}, {"mpeg2", "mpeg2video"},
            {"mpeg4", "mpeg4"}, {"wmv", "wmv2"}, {"png", "png"}, {"jpeg", "mjpeg"}, {"tiff", "tiff"}, {"targa", "targa"},
            {"bmp", "bmp"}, {"dpx", "dpx"}, {"exr", "exr"}, {"p2", "h264"}, {"wav", "pcm_"}, {"aiff", "pcm_"}, {"mp3", "mp3"}, {"aac", "aac"}};
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false);
        int tried = 0;
        for (const Exporter::Preset &preset : Exporter::availablePresets()) {
            if (preset.hardware)
                continue;
            QVERIFY2(codecs.contains(preset.id), qPrintable(preset.id));
            const QString out = m_media.filePath("every-" + preset.id + "." + preset.extension);
            QString error;
            // DNxHR needs a real frame size, SVT-AV1 at least 64 lines.
            const bool dnx = preset.id == "dnxhr" || preset.id == "mxf_dnxhr";
            const QVariantMap map{{"width", dnx ? 1280 : 128}, {"height", dnx ? 720 : 96}};
            QVERIFY2(Exporter::run(single(state), 0, 6, out, preset.id, [](double) { return true; }, &error, false, {}, nullptr,
                                   Exporter::Settings::fromMap(map)),
                     qPrintable(preset.id + ": " + error));
            QString file = out;
            if (preset.id == "p2")
                file = QDir(m_media.filePath("every-p2/CONTENTS/VIDEO")).filePath(QDir(m_media.filePath("every-p2/CONTENTS/VIDEO")).entryList(QDir::Files).value(0));
            if (preset.kind == "image") {
                const QString folder = m_media.filePath("every-" + preset.id);
                QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 6);
                file = QDir(folder).filePath(QDir(folder).entryList(QDir::Files).first());
            }
            QProcess probe;
            probe.start("ffprobe", {"-v", "error", "-select_streams", preset.kind == "audio" ? "a:0" : "v:0", "-show_entries", "stream=codec_name", "-of", "csv=p=0", file});
            probe.waitForFinished(30'000);
            const QStringList names = QString::fromUtf8(probe.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
            QVERIFY2(!names.isEmpty() && names.first().trimmed().startsWith(codecs.value(preset.id)),
                     qPrintable(preset.id + ": " + names.join(',')));
            ++tried;
        }
        QVERIFY(tried >= 30);

        // Export Frame writes one still in each still format.
        Exporter exporter;
        exporter.setScene(single(state));
        for (const QString &id : QStringList{"bmp", "dpx", "jpeg", "exr", "png", "targa", "tiff"}) {
            const QString out = m_media.filePath("still-" + id + "." + exporter.extensionFor(id));
            QVERIFY2(exporter.exportFrame(3, out, id), qPrintable(id));
            QProcess probe;
            probe.start("ffprobe", {"-v", "error", "-show_entries", "stream=codec_name,width", "-of", "csv=p=0", out});
            probe.waitForFinished(30'000);
            QCOMPARE(QString::fromUtf8(probe.readAllStandardOutput()).trimmed(), codecs.value(id) + "," + QString::number(info.width));
        }
        QVERIFY(!exporter.exportFrame(3, m_media.filePath("x.mp4"), "h264"));
    }

    void exportP2Card()
    {
        if (m_colors.isEmpty() || QStandardPaths::findExecutable("ffprobe").isEmpty())
            QSKIP("ffmpeg isn't installed");
        // A P2 card: AVC-Intra 100 1080i, a mono MXF per channel, the clip XML.
        TimelineState state = TimelineState::makeDefault();
        state.place(MediaInfo::probe(m_colors), -1, -1, 0, 0, 3, false);
        state.fpsNum = 25; // after the first clip, which sets the sequence's rate
        state.fpsDen = 1;
        QString error;
        QVERIFY2(Exporter::run(single(state), 0, 10, m_media.filePath("card.mxf"), "p2", [](double) { return true; }, &error, false, {},
                               nullptr, Exporter::Settings::fromMap({{"startTimecode", "01:00:00:00"}})),
                 qPrintable(error));
        const QString root = m_media.filePath("card/CONTENTS");
        const QStringList clips = QDir(root + "/CLIP").entryList({"*.XML"});
        QCOMPARE(clips.size(), 1);
        const QString name = QFileInfo(clips.first()).completeBaseName();
        QVERIFY(QRegularExpression("^0001[A-Z]{2}$").match(name).hasMatch());
        auto probe = [](const QString &path) {
            QProcess process;
            process.start("ffprobe", {"-v", "error", "-show_entries", "stream=codec_name,profile,width,height,field_order,channels,sample_rate",
                                      "-of", "json", path});
            process.waitForFinished(30'000);
            return QJsonDocument::fromJson(process.readAllStandardOutput()).object().value("streams").toArray().first().toObject();
        };
        const QJsonObject video = probe(root + "/VIDEO/" + name + ".MXF");
        QCOMPARE(video.value("profile").toString(), QString("High 4:2:2 Intra"));
        QCOMPARE(video.value("width").toInt(), 1920);
        QCOMPARE(video.value("field_order").toString(), QString("tt"));
        for (int c = 0; c < 2; ++c) {
            const QJsonObject audio = probe(root + QString("/AUDIO/%1%2.MXF").arg(name).arg(c, 2, 10, QChar('0')));
            QCOMPARE(audio.value("channels").toInt(), 1);
            QCOMPARE(audio.value("sample_rate").toString(), QString("48000"));
        }
        QVERIFY(QFile::exists(root + "/ICON/" + name + ".BMP"));
        QFile xml(root + "/CLIP/" + clips.first());
        QVERIFY(xml.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(xml.readAll());
        QVERIFY(text.contains("<Duration>10</Duration>") && text.contains("<EditUnit>1/25</EditUnit>"));
        QVERIFY(text.contains("AVC-I_1080/50i") && text.contains("<StartTimecode>01:00:00:00</StartTimecode>"));
        // The essence offsets point at the MXF essence element keys.
        const p2::Range range = p2::essenceRange(root + "/VIDEO/" + name + ".MXF");
        QVERIFY(range.offset > 0 && range.size > 0 && text.contains(QString("<StartByteOffset>%1<").arg(range.offset)));
        QFile mxf(root + "/VIDEO/" + name + ".MXF");
        QVERIFY(mxf.open(QIODevice::ReadOnly) && mxf.seek(range.offset));
        QVERIFY(mxf.read(12) == QByteArray::fromHex("060e2b34010201010d010301"));
    }

    void avidLogExchange()
    {
        // One row per source with its tracks and the part the sequence plays.
        TimelineState state = TimelineState::makeDefault();
        state.place(fakeMedia("/nonexistent/interview.mov", 10), 2'000'000, 5'000'000, 0, 0, 3, false);
        state.place(fakeMedia("/nonexistent/music.wav", 20, false, true), 1'000'000, 3'000'000, 90, -1, 4, false);
        state.place(fakeMedia("/nonexistent/interview.mov", 10), 7'000'000, 8'000'000, 150, 0, 3, false);
        const QStringList lines = avidexport::ale(state).split('\n');
        QCOMPARE(lines.mid(0, 5), QStringList({"Heading", "FIELD_DELIM\tTABS", "VIDEO_FORMAT\t1080", "AUDIO_FORMAT\t48khz", "FPS\t30"}));
        const int data = lines.indexOf("Data");
        QVERIFY(data > 0);
        const QStringList columns = lines[lines.indexOf("Column") + 1].split('\t');
        QCOMPARE(columns.mid(0, 7), QStringList({"Name", "Tracks", "Start", "End", "Duration", "Mark IN", "Mark OUT"}));
        const QStringList interview = lines[data + 1].split('\t'), music = lines[data + 2].split('\t');
        QCOMPARE(interview.size(), columns.size());
        QCOMPARE(interview[0], QString("interview"));
        QCOMPARE(interview[1], QString("VA1A2"));
        QCOMPARE(interview[3], QString("00:00:10:00"));
        QCOMPARE(interview[5], QString("00:00:02:00"));
        QCOMPARE(interview[6], QString("00:00:08:00"));
        QCOMPARE(music[1], QString("A1A2"));
        QCOMPARE(music[5], QString("00:00:01:00"));
        QCOMPARE(music[6], QString("00:00:03:00"));
    }

    void avidAaf()
    {
        // Two shots on V1 with a 20-frame dissolve between them, and their sound.
        TimelineState state = TimelineState::makeDefault();
        state.fpsNum = 25;
        state.place(fakeMedia("/nonexistent/a.mov", 10), 1'000'000, 5'000'000, 0, 0, 3, false);
        state.place(fakeMedia("/nonexistent/b.mov", 10), 2'000'000, 6'000'000, 100, 0, 3, false);
        for (Clip &clip : state.clips)
            if (clip.video && clip.start == 100)
                clip.transIn = 20;
        state.toggleMarker(30);
        state.setMarker(30, Marker{30, 0, "Intro", "check the mix", 0});
        const QByteArray file = avidexport::aaf("Cut", state);

        // A compound file: read its directory back and every stream by path.
        QCOMPARE(file.left(8), QByteArray::fromHex("d0cf11e0a1b11ae1"));
        QCOMPARE(file.mid(8, 16), QByteArray::fromHex("0102010d00020000060e2b3403020101")); // AAF 4K signature
        auto u32 = [&](qint64 at) { return qFromLittleEndian<quint32>(file.constData() + at); };
        const int sector = 1 << qFromLittleEndian<quint16>(file.constData() + 30);
        QCOMPARE(sector, 4096);
        QVector<quint32> fat;
        for (int i = 0; i < 109 && u32(76 + i * 4) != 0xFFFFFFFF; ++i)
            for (int e = 0; e < sector / 4; ++e)
                fat.append(u32((u32(76 + i * 4) + 1) * qint64(sector) + e * 4));
        auto chain = [&](quint32 start, const QVector<quint32> &table, int size, auto read) {
            QByteArray out;
            for (quint32 s = start; s < 0xFFFFFFF0 && out.size() < 64 * 1024 * 1024; s = table.value(s, 0xFFFFFFFE))
                out += read(s, size);
            return out;
        };
        auto bigSector = [&](quint32 s, int size) { return file.mid((s + 1) * qint64(size), size); };
        const QByteArray directory = chain(u32(48), fat, sector, bigSector);
        QVector<quint32> miniFat;
        const QByteArray miniFatBytes = chain(u32(60), fat, sector, bigSector);
        for (int i = 0; i + 4 <= miniFatBytes.size(); i += 4)
            miniFat.append(qFromLittleEndian<quint32>(miniFatBytes.constData() + i));
        auto field = [&](int entry, int offset) { return qFromLittleEndian<quint32>(directory.constData() + entry * 128 + offset); };
        const QByteArray mini = chain(field(0, 116), fat, sector, bigSector);
        QHash<QString, int> entries;
        std::function<void(quint32, const QString &)> walk = [&](quint32 node, const QString &folder) {
            if (node == 0xFFFFFFFF)
                return;
            const int length = qFromLittleEndian<quint16>(directory.constData() + node * 128 + 64) / 2 - 1;
            const QString name = QString::fromUtf16(reinterpret_cast<const char16_t *>(directory.constData() + node * 128), length);
            QVERIFY(!entries.contains(folder + name));
            entries.insert(folder + name, int(node));
            walk(field(node, 68), folder);
            walk(field(node, 72), folder);
            walk(field(node, 76), folder + name + "/");
        };
        walk(field(0, 76), "");
        auto stream = [&](const QString &path) {
            const int entry = entries.value(path, -1);
            if (entry < 0)
                return QByteArray();
            const qint64 size = qFromLittleEndian<qint64>(directory.constData() + entry * 128 + 120);
            const QByteArray data = size < 4096 ? chain(field(entry, 116), miniFat, 64, [&](quint32 s, int n) { return mini.mid(s * n, n); })
                                                : chain(field(entry, 116), fat, sector, bigSector);
            return data.left(size);
        };
        auto classOf = [&](const QString &path) { return directory.mid(entries.value(path) * 128 + 80, 16).toHex(); };

        // The object tree: one composition and, for each file, a master
        // clip over a picture and a sound source.
        QVERIFY(stream("properties").startsWith(QByteArray::fromHex("4c200200")));
        const QString mobs = "Header-2/Content-3b03/Mobs-1901";
        QCOMPARE(qFromLittleEndian<quint32>(stream(mobs + " index").constData()), quint32(7));
        QCOMPARE(classOf(mobs + "{0}"), QByteArray("0101010d01010035060e2b3402060101")); // CompositionMob
        // Timecode, V1-V3, a mono track per side of A1-A3, and the markers.
        const QString tracks = mobs + "{0}/Slots-4403";
        QCOMPARE(qFromLittleEndian<quint32>(stream(tracks + " index").constData()), quint32(11));
        QCOMPARE(classOf(tracks + "{a}"), QByteArray("0101010d01010039060e2b3402060101")); // EventMobSlot
        const QString intro = "Intro: check the mix";
        QVERIFY(stream(tracks + "{a}/Segment-4803/Components-1001{0}/properties")
                    .contains(QByteArray(reinterpret_cast<const char *>(intro.utf16()), intro.size() * 2)));
        QCOMPARE(classOf(tracks + "{0}/Segment-4803"), QByteArray("0101010d01010014060e2b3402060101")); // Timecode
        // V1 cuts from a to b through a dissolve: clip, transition, clip.
        const QString v1 = tracks + "{1}/Segment-4803/Components-1001";
        QCOMPARE(qFromLittleEndian<quint32>(stream(v1 + " index").constData()), quint32(3));
        QCOMPARE(classOf(v1 + "{0}"), QByteArray("0101010d01010011060e2b3402060101")); // SourceClip
        QCOMPARE(classOf(v1 + "{1}"), QByteArray("0101010d01010017060e2b3402060101")); // Transition
        QCOMPARE(classOf(v1 + "{1}/OperationGroup-1801"), QByteArray("0101010d0101000a060e2b3402060101"));
        // a runs 10 frames past the cut and b starts 10 early.
        auto property = [&](const QString &path, quint16 pid) {
            const QByteArray data = stream(path + "/properties");
            const int count = qFromLittleEndian<quint16>(data.constData() + 2);
            int offset = 4 + count * 6;
            for (int i = 0; i < count; ++i) {
                const int length = qFromLittleEndian<quint16>(data.constData() + 4 + i * 6 + 4);
                if (qFromLittleEndian<quint16>(data.constData() + 4 + i * 6) == pid)
                    return data.mid(offset, length);
                offset += length;
            }
            return QByteArray();
        };
        auto i64 = [](const QByteArray &data) { return qFromLittleEndian<qint64>(data.constData()); };
        QCOMPARE(i64(property(v1 + "{0}", 0x0202)), state.clips[0].duration + 10);
        QCOMPARE(i64(property(v1 + "{0}", 0x1201)), state.clips[0].in); // where a starts in its media
        QCOMPARE(i64(property(v1 + "{1}", 0x0202)), 20);
        QCOMPARE(i64(property(v1 + "{1}", 0x1802)), 10);
        QCOMPARE(i64(property(v1 + "{2}", 0x0202)), state.clips[2].duration + 10);
        QCOMPARE(i64(property(v1 + "{2}", 0x1201)), state.clips[2].in - 10);
        // The clip names a master clip by its MobID, which the set holds.
        QVERIFY(stream(mobs + " index").contains(property(v1 + "{0}", 0x1101)));
        QCOMPARE(QString::fromUtf16(reinterpret_cast<const char16_t *>(property(tracks + "{1}", 0x4802).constData())), QString("Video 1"));
        // Linked, not embedded: the source's locator is a file URL.
        const QString url = "file:///nonexistent/a.mov";
        const QByteArray utf16(reinterpret_cast<const char *>(url.utf16()), url.size() * 2);
        bool located = false;
        for (auto it = entries.cbegin(); it != entries.cend(); ++it)
            if (it.key().endsWith("Locator-2f01{0}/properties") && stream(it.key()).contains(utf16))
                located = true;
        QVERIFY(located);
    }

    void exportOverridesAndFormats()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, -1, -1, 0, 0, 3, false);
        Exporter::Settings settings;
        settings.width = 320;
        settings.height = 320; // square from a wide sequence: letterboxed
        settings.fpsNum = 15;
        settings.quality = "draft";
        const QString out = m_media.filePath("small.mp4");
        QString error, renderer;
        QVERIFY2(Exporter::run(single(state), 0, 30, out, "h264", [](double) { return true; }, &error, true, {}, &renderer, settings),
                 qPrintable(error));
        const MediaInfo result = MediaInfo::probe(out);
        QCOMPARE(result.width, 320);
        QCOMPARE(result.height, 320);
        QCOMPARE(result.fps(), 15.0);
        VideoDecoder decoder(out, false);
        const QImage frame = decoder.frameAt(100'000);
        QVERIFY2(QColor(frame.pixel(160, 10)).value() < 40, "the letterbox is black");
        QVERIFY(QColor(frame.pixel(160, 160)).red() > 150);

        // Audio only and image sequences.
        QVERIFY2(Exporter::run(single(state), 0, 30, m_media.filePath("sound.wav"), "wav", [](double) { return true; }, &error),
                 qPrintable(error));
        QVERIFY(MediaInfo::probe(m_media.filePath("sound.wav")).hasAudio);
        QVERIFY(!MediaInfo::probe(m_media.filePath("sound.wav")).hasVideo);
        settings.width = 160;
        settings.height = 90;
        QVERIFY2(Exporter::run(single(state), 0, 30, m_media.filePath("frames.png"), "png", [](double) { return true; }, &error, true, {}, nullptr, settings),
                 qPrintable(error));
        const QStringList frames = QDir(m_media.filePath("frames")).entryList({"*.png"});
        QCOMPARE(frames.size(), int(std::lround(30 / state.fps() * 15))); // 30 sequence frames, at 15 fps
        QCOMPARE(QImage(m_media.filePath("frames/") + frames.first()).size(), QSize(160, 90));

        // Bitrate replaces the quality setting in the arguments.
        Exporter::Preset x264{"h264", "", "mp4", "libx264"};
        Exporter::Settings rate;
        rate.videoKbps = 8000;
        QVERIFY(Exporter::encodeArguments(x264, rate).contains("8000k"));
        QVERIFY(!Exporter::encodeArguments(x264, rate).contains("-crf"));
    }

    void keyingAndTransitionsOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        // V1: the red second. V2: the green second, keyed out, so red shows.
        state.place(info, 0, 1'000'000, 0, 0, 3, false, true, false);
        const int green = state.place(info, 1'000'000, 2'000'000, 0, 1, 3, false, true, false).first();
        QVERIFY(state.addEffect(green, "ultraKey"));
        state.find(green)->effect("ultraKey")->strings["color"] = "#00ff00";
        Compositor compositor(RenderOptions{false});
        QImage frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(QColor(frame.pixel(32, 24)).red() > 200 && QColor(frame.pixel(32, 24)).green() < 80,
                 qPrintable(QColor(frame.pixel(32, 24)).name()));

        // Iris Round from red into blue: the middle is blue first.
        TimelineState iris = TimelineState::makeDefault();
        iris.place(info, 0, 1'000'000, 0, 0, 3, false, true, false);
        const int blue = iris.place(info, 2'000'000, 3'000'000, 10, 0, 3, false, true, false).first();
        QVERIFY(iris.setTransition(blue, true, 6, "irisRound"));
        frame = Compositor::flatten(compositor.layers(iris, 10, 1.0), QSize(64, 48));
        QVERIFY(QColor(frame.pixel(32, 24)).blue() > 150);
        QVERIFY(QColor(frame.pixel(1, 1)).blue() < 100);

        // The same frames through export, on the GPU when there is one.
        const QString out = m_media.filePath("key.mp4");
        QString error, renderer;
        QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, true, {}, &renderer),
                 qPrintable(error));
        VideoDecoder decoder(out, false);
        const QColor c(decoder.frameAt(200'000).pixel(32, 24));
        QVERIFY2(c.red() > 180 && c.green() < 90, qPrintable(c.name() + " " + renderer));
    }

    void lumetriCurvesWheelsAndLooks()
    {
        // Curves are monotone and pass through their points.
        const ToneCurve curve = ToneCurve::parse("0,0;0.5,0.8;1,1");
        QCOMPARE(curve.at(0.5), 0.8);
        QVERIFY(curve.at(0.25) > 0.25 && curve.at(0.25) < 0.8);
        QVERIFY(ToneCurve::parse("0,0;1,1").isIdentity());
        float wheel[3];
        lumetri::wheelColor(0, 0, wheel);
        QCOMPARE(wheel[0], 0.0f);
        lumetri::wheelColor(0.7, 0.2, wheel);
        QVERIFY(std::abs(0.2126f * wheel[0] + 0.7152f * wheel[1] + 0.0722f * wheel[2]) < 1e-4); // hue only

        // A look that swaps red and blue, from a .cube file.
        const QString cube = m_media.filePath("swap.cube");
        {
            QFile file(cube);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            QTextStream out(&file);
            out << "TITLE \"swap\"\nLUT_3D_SIZE 2\n";
            for (int b = 0; b < 2; ++b)
                for (int g = 0; g < 2; ++g)
                    for (int r = 0; r < 2; ++r)
                        out << b << ' ' << g << ' ' << r << '\n';
        }
        QString error;
        const auto lut = lumetri::loadCube(cube, &error);
        QVERIFY2(lut && lut->size == 2, qPrintable(error));
        float r = 1, g = 0, b = 0;
        lut->apply(r, g, b);
        QVERIFY(r < 0.01f && b > 0.99f);

        Effect plain = effects::make("lumetri");
        QVERIFY(!lumetri::bake(plain, 0)); // nothing set, nothing baked
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false).first();
        QVERIFY(state.addEffect(id, "lumetri"));
        state.find(id)->effect("lumetri")->strings["look"] = cube;
        Compositor compositor(RenderOptions{false});
        QImage frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(QColor(frame.pixel(32, 24)).blue() > 180 && QColor(frame.pixel(32, 24)).red() < 80, qPrintable(QColor(frame.pixel(32, 24)).name()));
        // The same through export, on the GPU when there is one.
        const QString out = m_media.filePath("look.mp4");
        QString renderer;
        QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, true, {}, &renderer),
                 qPrintable(error));
        VideoDecoder decoder(out, false);
        const QColor c(decoder.frameAt(200'000).pixel(32, 24));
        QVERIFY2(c.blue() > 170 && c.red() < 90, qPrintable(c.name() + " " + renderer));

        // A red curve pulled to zero takes the red out.
        state.find(id)->effect("lumetri")->strings["look"] = "";
        state.find(id)->effect("lumetri")->strings["curveRed"] = "0,0;1,0";
        frame = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(QColor(frame.pixel(32, 24)).red() < 30);
    }

    void pointwiseColorEffects()
    {
        // Each one baked alone and read back on a few colors.
        const auto run = [](const QString &type, const QMap<QString, double> &params, const QVariantMap &strings,
                            float r, float g, float b) {
            Effect e = effects::make(type);
            for (auto it = params.begin(); it != params.end(); ++it)
                e.params[it.key()] = Param{it.value(), {}};
            for (auto it = strings.begin(); it != strings.end(); ++it)
                e.strings[it.key()] = it.value();
            const auto lut = lumetri::bakeStack({&e}, 0);
            if (lut)
                lut->apply(r, g, b);
            return QVector<float>{r, g, b, lut ? 1.0f : 0.0f};
        };
        for (const char *type : {"procAmp", "ascCdl", "channelMixer", "lumaCorrector", "lumaCurve", "rgbCurves", "rgbCorrector", "changeColorHls"})
            QVERIFY2(!lumetri::bakeStack({new Effect(effects::make(type))}, 0), type); // defaults change nothing
        QVERIFY(lumetri::isColorEffect("threeWay") && effects::find("threeWay"));

        QVector<float> c = run("procAmp", {{"saturation", 0}}, {}, 1, 0, 0);
        QVERIFY(std::abs(c[0] - c[1]) < 0.02f && std::abs(c[1] - c[2]) < 0.02f); // gray
        c = run("procAmp", {{"hue", 120}}, {}, 1, 0, 0);
        QVERIFY2(c[0] < c[1] || c[0] < c[2], "red turns toward green or blue");
        c = run("extract", {{"black", 100}, {"white", 200}}, {}, 0.6f, 0.6f, 0.6f);
        QVERIFY(c[0] > 0.95f);
        c = run("extract", {{"black", 100}, {"white", 200}}, {}, 0.1f, 0.1f, 0.1f);
        QVERIFY(c[0] < 0.05f);
        c = run("ascCdl", {{"redSlope", 0.5}}, {}, 1, 1, 1);
        QVERIFY(std::abs(c[0] - 0.5f) < 0.03f && c[1] > 0.97f);
        c = run("videoLimiter", {{"axis", 0}, {"max", 80}, {"method", 0}}, {}, 1, 1, 1);
        QVERIFY2(c[0] <= 0.81f && c[0] > 0.6f, qPrintable(QString::number(c[0])));
        c = run("broadcastColors", {}, {}, 1, 1, 0); // saturated yellow peaks past 110 IRE
        const float y = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        QVERIFY(y < 0.93f);
        c = run("colorPass", {{"similarity", 10}}, {{"color", "#ff0000"}}, 0, 0, 1);
        QVERIFY(std::abs(c[0] - c[2]) < 0.03f); // blue goes gray
        c = run("colorPass", {{"similarity", 10}}, {{"color", "#ff0000"}}, 1, 0, 0);
        QVERIFY(c[0] > 0.95f && c[2] < 0.05f); // red stays
        c = run("colorReplace", {{"similarity", 20}, {"solid", 1}}, {{"target", "#ff0000"}, {"replace", "#0000ff"}}, 1, 0, 0);
        QVERIFY(c[2] > 0.95f && c[0] < 0.05f);
        c = run("channelMixer", {{"rr", 0}, {"rb", 100}}, {}, 0, 0, 1);
        QVERIFY(c[0] > 0.95f);
        c = run("lumaCorrector", {{"gain", 50}}, {}, 0.8f, 0.8f, 0.8f);
        QVERIFY(std::abs(c[0] - 0.4f) < 0.03f);
        c = run("lumaCurve", {}, {{"curveLuma", "0,0;1,0.5"}}, 1, 1, 1);
        QVERIFY(std::abs(c[0] - 0.5f) < 0.03f);
        c = run("rgbCurves", {}, {{"curveRed", "0,0;1,0"}}, 1, 1, 1);
        QVERIFY(c[0] < 0.03f && c[1] > 0.97f);
        c = run("rgbCorrector", {{"redGain", 50}}, {}, 1, 1, 1);
        QVERIFY(std::abs(c[0] - 0.5f) < 0.03f && c[1] > 0.97f);
        c = run("fastColor", {{"saturation", 0}}, {}, 1, 0, 0);
        QVERIFY(std::abs(c[0] - c[1]) < 0.02f);
        c = run("threeWay", {{"highAngle", 0}, {"highMagnitude", 100}}, {}, 0.9f, 0.9f, 0.9f);
        QVERIFY(std::abs(c[0] - c[2]) > 0.05f); // highlights tinted
        c = run("leaveColor", {}, {{"color", "#ff0000"}}, 0, 1, 0);
        QVERIFY(std::abs(c[0] - c[1]) < 0.03f);
        c = run("changeColorHls", {{"hue", 120}, {"tolerance", 20}}, {{"color", "#ff0000"}}, 1, 0, 0);
        QVERIFY(c[0] < 0.5f);
        c = run("threshold", {{"level", 128}}, {}, 0.7f, 0.7f, 0.7f);
        QVERIFY(c[0] > 0.99f);
        c = run("solarize", {{"threshold", 50}}, {}, 0.9f, 0.2f, 0.2f);
        QVERIFY(std::abs(c[0] - 0.1f) < 0.03f && std::abs(c[1] - 0.2f) < 0.03f);
        c = run("cineon", {}, {}, 685.0f / 1023, 685.0f / 1023, 685.0f / 1023);
        QVERIFY(c[0] > 0.9f); // reference white is white (within the 33-point table)
        c = run("cineon", {}, {}, 95.0f / 1023, 95.0f / 1023, 95.0f / 1023);
        QVERIFY(c[0] < 0.03f); // and black is black
        c = run("sdrConform", {}, {}, 1, 1, 1);
        QVERIFY(c[0] <= 1.0f && c[0] > 0.8f);
    }

    void colorEffectsOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false).first();
        // Levels with the output range flipped turns red into cyan.
        Effect levels = effects::make("levels");
        levels.params["outBlack"] = Param{255, {}};
        levels.params["outWhite"] = Param{0, {}};
        state.find(id)->effects.append(levels);
        Compositor compositor(RenderOptions{false});
        const QColor cpu = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(cpu.red() < 60 && cpu.green() > 190 && cpu.blue() > 190, qPrintable(cpu.name()));
        const QString out = m_media.filePath("levels.mp4");
        QString error, renderer;
        QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, true, {}, &renderer),
                 qPrintable(error));
        const QColor gpu(VideoDecoder(out, false).frameAt(200'000).pixel(32, 24));
        QVERIFY2(gpu.red() < 70 && gpu.green() > 180 && gpu.blue() > 180, qPrintable(gpu.name() + " " + renderer));
        // Posterize to two levels leaves pure channels alone.
        state.find(id)->effects.removeLast();
        Effect poster = effects::make("posterize");
        poster.params["levels"] = Param{2, {}};
        state.find(id)->effects.append(poster);
        const QColor posterized = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixelColor(32, 24);
        QVERIFY2(posterized.red() > 230 && posterized.green() < 25, qPrintable(posterized.name()));
    }

    // ---- Engine effects: Unsharp Mask, Drop Shadow, Track Matte, Page Peel,
    // Morph Cut, Warp Stabilizer, Optical Flow, 10-bit and HDR ----------------

    // The middle frame of an export of `state`, read back from the file.
    QImage exported(const TimelineState &state, qint64 from, qint64 to, const QString &name, QString *renderer = nullptr)
    {
        const QString out = m_media.filePath(name);
        QString error;
        if (!Exporter::run(single(state), from, to, out, "h264", [](double) { return true; }, &error, true, {}, renderer)) {
            qWarning("%s", qPrintable(error));
            return {};
        }
        const TimelineState &s = state;
        return VideoDecoder(out, false).frameAt(s.framesToUs((to - from) / 2) + 1000);
    }

    static void setScale(Clip *clip, double percent)
    {
        if (!clip->effect("motion"))
            clip->effects.prepend(effects::make("motion"));
        clip->effect("motion")->params["scale"] = Param{percent, {}};
    }

    void unsharpMaskOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // Grey on the left, black on the right: sharpening brightens the
        // grey next to the edge and leaves the far side alone.
        const QString edge = m_media.filePath("edge.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=gray:s=64x48:r=10:d=1,drawbox=x=32:y=0:w=32:h=48:color=black:t=fill",
                        "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv444p", edge}));
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(edge), -1, -1, 0, 0, 3, false, true, false).first();
        Compositor compositor(RenderOptions{false});
        const int plain = QColor(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(30, 24)).red();
        QVERIFY(state.addEffect(id, "unsharpMask"));
        Effect *unsharp = state.find(id)->effect("unsharpMask");
        unsharp->params["amount"] = Param{200, {}};
        unsharp->params["radius"] = Param{2, {}};
        const QImage cpu = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(QColor(cpu.pixel(30, 24)).red() > plain + 25, qPrintable(QString::number(QColor(cpu.pixel(30, 24)).red())));
        QVERIFY(std::abs(QColor(cpu.pixel(5, 24)).red() - plain) <= 3);
        QString renderer;
        const QImage gpu = exported(state, 0, 10, "unsharp.mp4", &renderer);
        QVERIFY(!gpu.isNull());
        QVERIFY2(std::abs(QColor(gpu.pixel(30, 24)).red() - QColor(cpu.pixel(30, 24)).red()) <= 20,
                 qPrintable(QString("%1 vs %2 %3").arg(QColor(gpu.pixel(30, 24)).red()).arg(QColor(cpu.pixel(30, 24)).red()).arg(renderer)));
        // A threshold above the edge's contrast turns it off.
        unsharp->params["threshold"] = Param{255, {}};
        const QImage held = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY(std::abs(QColor(held.pixel(30, 24)).red() - plain) <= 3);
    }

    void dropShadowOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString white = m_media.filePath("white.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=white:s=64x48:r=10:d=1", "-c:v", "libx264", "-pix_fmt", "yuv420p", white}));
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(white), -1, -1, 0, 0, 3, false, true, false).first();
        // Half size in the middle (16..48 by 12..36), a red shadow 8 pixels
        // down and right (Distance 16, halved by the scale like the clip).
        setScale(state.find(id), 50);
        QVERIFY(state.addEffect(id, "dropShadow"));
        Effect *shadow = state.find(id)->effect("dropShadow");
        shadow->strings["color"] = "#ff0000";
        shadow->params["opacity"] = Param{100, {}};
        shadow->params["distance"] = Param{16, {}};
        Compositor compositor(RenderOptions{false});
        auto check = [](const QImage &image, const QString &what) {
            const QColor inside(image.pixel(30, 24)), shadowed(image.pixel(50, 39)), clear(image.pixel(8, 5));
            const QString detail = what + " " + inside.name() + " " + shadowed.name() + " " + clear.name();
            QVERIFY2(inside.red() > 220 && inside.green() > 220, qPrintable(detail));
            QVERIFY2(shadowed.red() > 180 && shadowed.green() < 80, qPrintable(detail));
            QVERIFY2(clear.red() < 40, qPrintable(detail));
        };
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), "cpu");
        QString renderer;
        check(exported(state, 0, 10, "shadow.mp4", &renderer), "gpu " + renderer);
        // Shadow Only drops the clip itself; Softness spreads the shadow past
        // where its hard edge was.
        shadow->params["shadowOnly"] = Param{1, {}};
        shadow->params["softness"] = Param{6, {}};
        const QImage only = Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48));
        QVERIFY2(QColor(only.pixel(30, 24)).green() < 80 && QColor(only.pixel(30, 24)).red() > 150, qPrintable(QColor(only.pixel(30, 24)).name()));
        const QImage soft = exported(state, 0, 10, "shadow-soft.mp4");
        QVERIFY2(QColor(soft.pixel(30, 24)).green() < 80 && QColor(soft.pixel(30, 24)).red() > 150, qPrintable(QColor(soft.pixel(30, 24)).name()));
        QVERIFY2(QColor(soft.pixel(55, 41)).red() > 15, qPrintable(QColor(soft.pixel(55, 41)).name()));
    }

    void interchangeExports()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const QList<int> first = state.place(info, 0, 1'000'000, 0, 0, 3, false, true, true);
        const QList<int> second = state.place(info, 1'000'000, 3'000'000, 10, 0, 3, false, true, true);
        QVERIFY(state.setTransition(second.first(), true, 4, "dissolve"));
        Marker chapter{5, 0, "Intro", "First, \"quoted\"", 1};
        chapter.type = "Chapter";
        state.markers.append(chapter);

        // EDL: a cut, then a dissolve centered on the cut at frame 10 (two
        // frames each side), and the sound as A events.
        const QString edl = interchange::edl("Test", state);
        QVERIFY2(edl.startsWith("TITLE: Test\nFCM: NON-DROP FRAME\n"), qPrintable(edl));
        QVERIFY2(edl.contains("001  AX       V     C        00:00:00:00 00:00:00:08 00:00:00:00 00:00:00:08"), qPrintable(edl));
        QVERIFY2(edl.contains("002  AX       V     D    004 00:00:00:08 00:00:03:00 00:00:00:08 00:00:03:00"), qPrintable(edl));
        QVERIFY2(edl.contains("003  AX       A     C"), qPrintable(edl));
        QVERIFY(edl.contains("* SOURCE FILE: " + m_colors));

        // Final Cut Pro XML: both clips on V1 and A1, linked, and the dissolve.
        const QString xml = interchange::fcpXml(SequenceSet{1, {{1, state}}}, 1, {{1, "Test"}});
        QXmlStreamReader reader(xml);
        int clipitems = 0, transitions = 0, links = 0, markers = 0;
        while (!reader.atEnd()) {
            if (reader.readNext() == QXmlStreamReader::StartElement) {
                clipitems += reader.name() == u"clipitem";
                transitions += reader.name() == u"transitionitem";
                links += reader.name() == u"link";
                markers += reader.name() == u"marker";
            }
        }
        QVERIFY2(!reader.hasError(), qPrintable(reader.errorString()));
        QCOMPARE(clipitems, 4);
        QCOMPARE(transitions, 1);
        QCOMPARE(links, 8); // each clip names both members of its link, itself included
        QCOMPARE(markers, 1);

        // Markers as CSV, with their type, and back through the project file.
        const QString csv = interchange::markersCsv(state);
        QVERIFY2(csv.contains("Intro,\"First, \"\"quoted\"\"\",00:00:00:05,00:00:00:05,00:00:00:00,Chapter"), qPrintable(csv));
        QVERIFY(interchange::markersHtml("Test", state).contains("<td>Chapter</td>"));
        QCOMPARE(TimelineState::fromJson(state.toJson()).markers.first().type, QString("Chapter"));
    }

    void frameHoldOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(MediaInfo::probe(m_colors), -1, -1, 0, 0, 3, false, true, false).first();
        // Frame 25 is blue; a hold on frame 5 keeps the clip red.
        QVERIFY(state.setClipValue(id, "holdAt", 5));
        Compositor compositor(RenderOptions{false});
        const QColor cpu(Compositor::flatten(compositor.layers(state, 25, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(cpu.red() > 180 && cpu.blue() < 80, qPrintable(cpu.name()));
        QString renderer;
        const QColor gpu(exported(state, 20, 30, "hold.mp4", &renderer).pixel(32, 24));
        QVERIFY2(gpu.red() > 180 && gpu.blue() < 80, qPrintable(renderer + " " + gpu.name()));
        // It saves and loads with the project.
        const TimelineState loaded = TimelineState::fromJson(state.toJson());
        QCOMPARE(loaded.find(id)->holdAt, 5.0);
        QVERIFY(state.setClipValue(id, "holdAt", -1));
        const QColor free(Compositor::flatten(compositor.layers(state, 25, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(free.blue() > 180 && free.red() < 80, qPrintable(free.name()));
    }

    void trackMatteKeyOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, 0, 1'000'000, 0, 0, 3, false, true, false);                              // red on V1
        const int green = state.place(info, 1'000'000, 2'000'000, 0, 1, 3, false, true, false).first(); // green on V2
        const int matte = state.placeSynthetic("matte", 0, 2, -1, 10).first();                       // V3
        setScale(state.find(matte), 50);
        QVERIFY(state.addEffect(green, "trackMatte"));
        Effect *key = state.find(green)->effect("trackMatte");
        key->params["matte"] = Param{3, {}};
        Compositor compositor(RenderOptions{false});
        // Green shows inside the matte, red around it; the matte's own blue
        // never shows.
        auto check = [](const QImage &image, bool reversed, const QString &what) {
            const QColor middle(image.pixel(32, 24)), corner(image.pixel(4, 4));
            const QString detail = what + " " + middle.name() + " " + corner.name();
            const QColor &greenSide = reversed ? corner : middle, &redSide = reversed ? middle : corner;
            QVERIFY2(greenSide.green() > 180 && greenSide.red() < 80 && greenSide.blue() < 80, qPrintable(detail));
            QVERIFY2(redSide.red() > 180 && redSide.green() < 80 && redSide.blue() < 80, qPrintable(detail));
        };
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), false, "cpu");
        QString renderer;
        check(exported(state, 0, 10, "matte.mp4", &renderer), false, "gpu " + renderer);
        key->params["reverse"] = Param{1, {}};
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), true, "cpu reversed");
        check(exported(state, 0, 10, "matte-reversed.mp4"), true, "gpu reversed");
        // Luma: the blue matte is dark, so little of the green gets through.
        key->params["reverse"] = Param{0, {}};
        key->params["composite"] = Param{1, {}};
        const QColor luma(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(luma.red() > 100 && luma.green() < 150, qPrintable(luma.name()));
    }

    void pagePeelAndMorphCut()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        QVERIFY(effects::transitionTypes(true).contains("pagePeel"));
        QVERIFY(effects::transitionTypes(true).contains("morphCut"));
        QCOMPARE(effects::transitionName("pagePeel"), QString("Page Peel"));
        QCOMPARE(effects::transitionCategory("morphCut"), QString("Video Transitions/Dissolve"));
        const MediaInfo info = MediaInfo::probe(m_colors);
        // Red until frame 5, then blue, with handles of their own color.
        TimelineState state = TimelineState::makeDefault();
        state.place(info, 0, 500'000, 0, 0, 3, false, true, false);
        const int blue = state.place(info, 2'500'000, 3'000'000, 5, 0, 3, false, true, false).first();
        QVERIFY(state.setTransition(blue, true, 6, "pagePeel"));
        Compositor compositor(RenderOptions{false});
        // Frame 5 of a 6-frame peel centered on the cut: the corner it
        // started from shows blue, the top-right is still red and the
        // bottom-right is the back of the folded page (sampled a few pixels
        // in from its edge, where 4:2:0 chroma doesn't bleed red into it).
        auto check = [](const QImage &image, const QString &what) {
            const QColor uncovered(image.pixel(1, 1)), still(image.pixel(62, 1)), flap(image.pixel(58, 44));
            const QString detail = what + " " + uncovered.name() + " " + still.name() + " " + flap.name();
            QVERIFY2(uncovered.blue() > 180 && uncovered.red() < 80, qPrintable(detail));
            QVERIFY2(still.red() > 180 && still.blue() < 80, qPrintable(detail));
            QVERIFY2(flap.red() > 140 && flap.red() < 245 && std::abs(flap.red() - flap.blue()) < 30, qPrintable(detail));
        };
        check(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)), "cpu");
        QString renderer;
        const QString out = m_media.filePath("peel.mp4");
        QString error;
        QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, true, {}, &renderer),
                 qPrintable(error));
        check(VideoDecoder(out, false).frameAt(state.framesToUs(5) + 1000), "gpu " + renderer);

        // Morph Cut holds the frames either side of the cut and eases
        // between them with a slight push in.
        QVERIFY(state.setTransition(blue, true, 6, "morphCut"));
        const Clip &incoming = *state.find(blue);
        const Clip &outgoing = *state.adjacentBefore(incoming);
        const EdgeState in = edgeState(state, incoming, 5, false), out2 = edgeState(state, outgoing, 5, false);
        QCOMPARE(in.hold, double(incoming.start));
        QCOMPARE(out2.hold, double(outgoing.end() - 1));
        QVERIFY(in.zoom > 1.0 && out2.zoom > 1.0);
        QVERIFY(in.opacity > 0.3 && in.opacity < 0.9);
        const QColor mid(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(mid.red() > 40 && mid.blue() > 40, qPrintable(mid.name()));
    }

    void opticalFlowRendersInBackground()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString previous = Compositor::cacheDirectoryPath();
        Compositor::setCacheDirectory(m_media.filePath("flowcache"));
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false, true, false).first();
        QVERIFY(state.setSpeed({id}, 0.5, false, true));
        QVERIFY(state.setClipValue(id, "interpolation", 2));
        QCOMPARE(state.find(id)->interpolation, 2);
        // Not made yet: Frame Blending stands in, and the job is listed.
        QVector<MediaJob> missing = Compositor::missingJobs(single(state), 0, state.duration());
        QCOMPARE(missing.size(), 1);
        QCOMPARE(missing[0].kind, MediaJob::OpticalFlow);
        Compositor compositor(RenderOptions{false});
        QVERIFY(compositor.layers(state, 21, 1.0).layers.size() >= 1);
        QString error;
        QVERIFY2(MediaJobs::runNow(missing[0], [](double) { return true; }, &error), qPrintable(error));
        QVERIFY(Compositor::missingJobs(single(state), 0, state.duration()).isEmpty());
        // The render runs at the sequence rate for the slowed-down length.
        const MediaInfo flow = MediaInfo::probe(missing[0].output);
        QVERIFY(flow.valid);
        QVERIFY2(std::abs(flow.durationUs - 2 * info.durationUs) < 400'000, qPrintable(QString::number(flow.durationUs)));
        const Compositor::MediaSource source = Compositor::mediaSource(state, *state.find(id));
        QCOMPARE(source.path, missing[0].output);
        QCOMPARE(source.flowFactor, 0.5);
        // Now one picture per frame, red at the start and blue near the end.
        const FrameLayers start = compositor.layers(state, 2, 1.0);
        QCOMPARE(start.layers.size(), 1);
        const QColor red(Compositor::flatten(start, QSize(64, 48)).pixel(32, 24));
        QVERIFY2(red.red() > 180 && red.green() < 80, qPrintable(red.name()));
        const QColor blue(Compositor::flatten(compositor.layers(state, 56, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(blue.blue() > 180 && blue.red() < 80, qPrintable(blue.name()));
        // Export makes what's missing first.
        QFile::remove(missing[0].output);
        QVERIFY(!exported(state, 0, 10, "flow.mp4").isNull());
        QVERIFY(QFileInfo::exists(missing[0].output));
        Compositor::setCacheDirectory(previous);
    }

    void warpStabilizerAnalyzesInBackground()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const QString previous = Compositor::cacheDirectoryPath();
        Compositor::setCacheDirectory(m_media.filePath("stabcache"));
        // A test pattern seen through a window that wobbles around.
        const QString shaky = m_media.filePath("shaky.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "testsrc=s=320x240:r=10:d=2",
                        "-vf", "crop=160:120:x='80+30*sin(n*1.7)':y='60+25*cos(n*2.3)'",
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", shaky}));
        const MediaInfo info = MediaInfo::probe(shaky);
        TimelineState state = TimelineState::makeDefault();
        const int id = state.place(info, -1, -1, 0, 0, 3, false, true, false).first();
        QVERIFY(state.addEffect(id, "warpStabilizer"));
        QVector<MediaJob> missing = Compositor::missingJobs(single(state), 0, state.duration());
        QCOMPARE(missing.size(), 1);
        QCOMPARE(missing[0].kind, MediaJob::Stabilize);
        QCOMPARE(missing[0].smoothing, 15);
        QVERIFY(missing[0].arguments(1, "x.mp4").join(' ').contains("optzoom=1"));
        // The monitors show the clip with Premiere's banner while it works;
        // export (no background jobs) shows just the clip.
        RenderOptions monitor{false};
        monitor.backgroundJobs = true;
        Compositor live(monitor);
        const FrameLayers analyzing = live.layers(state, 5, 1.0);
        QCOMPARE(analyzing.layers.size(), 2);
        QCOMPARE(analyzing.layers.last().kind, Layer::Image);
        Compositor offline(RenderOptions{false});
        QCOMPARE(offline.layers(state, 5, 1.0).layers.size(), 1);
        QString error;
        QVERIFY2(MediaJobs::runNow(missing[0], [](double) { return true; }, &error), qPrintable(error));
        QVERIFY(QFileInfo::exists(missing[0].analysis));
        const MediaInfo stabilized = MediaInfo::probe(missing[0].output);
        QVERIFY(stabilized.valid);
        QVERIFY(std::abs(stabilized.durationUs - info.durationUs) < 300'000);
        QCOMPARE(Compositor::mediaSource(state, *state.find(id)).path, missing[0].output);
        QCOMPARE(live.layers(state, 5, 1.0).layers.size(), 1);
        // Changing the smoothness keeps the analysis and makes a new render.
        state.find(id)->effect("warpStabilizer")->params["smoothness"] = Param{10, {}};
        const QVector<MediaJob> again = Compositor::missingJobs(single(state), 0, state.duration());
        QCOMPARE(again.size(), 1);
        QCOMPARE(again[0].analysis, missing[0].analysis);
        QVERIFY(again[0].output != missing[0].output);
        Compositor::setCacheDirectory(previous);
    }

    void tenBitAndHdrSources()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        // 10-bit limited range: 64 is black and 940 white.
        const QMatrix4x4 m = GpuRenderer::yuvMatrix(709, false, 10);
        QVERIFY(std::abs((m * QVector4D(64 / 1023.0f, 512 / 1023.0f, 512 / 1023.0f, 1)).x()) < 0.002f);
        QVERIFY(std::abs((m * QVector4D(940 / 1023.0f, 512 / 1023.0f, 512 / 1023.0f, 1)).y() - 1) < 0.002f);

        // One flat 10-bit grey frame, tagged PQ, HLG or not at all.
        const int code = 600;
        QByteArray raw;
        auto plane = [&raw](int count, quint16 value) {
            for (int i = 0; i < count; ++i)
                raw.append(char(value & 0xff)).append(char(value >> 8));
        };
        for (int frame = 0; frame < 10; ++frame) {
            plane(64 * 48, code);
            plane(32 * 24, 512);
            plane(32 * 24, 512);
        }
        const QString yuv = m_media.filePath("grey10.yuv");
        QFile file(yuv);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(raw);
        file.close();
        const float e = (code - 64) / 876.0f;
        for (const QString &trc : {QString("smpte2084"), QString("arib-std-b67"), QString("bt709")}) {
            const QString clip = m_media.filePath("grey10-" + trc + ".mkv");
            // The tags go on the raw input; ffv1 passes them on from there.
            QVERIFY(ffmpeg({"-f", "rawvideo", "-pix_fmt", "yuv420p10le", "-s", "64x48", "-r", "10", "-color_range", "tv",
                            "-color_primaries", trc == "bt709" ? "bt709" : "bt2020", "-color_trc", trc,
                            "-colorspace", trc == "bt709" ? "bt709" : "bt2020nc", "-i", yuv, "-c:v", "ffv1", clip}));
            const MediaInfo info = MediaInfo::probe(clip);
            QCOMPARE(info.bitDepth, 10);
            QCOMPARE(info.hdr, trc == "smpte2084" ? QString("PQ") : trc == "bt709" ? QString() : QString("HLG"));
            VideoDecoder decoder(clip, false);
            const VideoFramePtr frame = decoder.frame(0);
            QVERIFY(frame);
            QCOMPARE(int(frame->format), int(VideoFrame::YUV420P16));
            QCOMPARE(frame->bits, 10);
            const int transfer = trc == "smpte2084" ? VideoFrame::Pq : trc == "bt709" ? VideoFrame::Sdr : VideoFrame::Hlg;
            QCOMPARE(frame->transfer, transfer);
            float rgb[3] = {e, e, e};
            if (transfer != VideoFrame::Sdr)
                hdr::toSdr(rgb, transfer);
            const int expected = int(std::lround(rgb[0] * 255));
            TimelineState state = TimelineState::makeDefault();
            state.place(info, -1, -1, 0, 0, 3, false, true, false);
            Compositor compositor(RenderOptions{false});
            const QColor cpu(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(32, 24));
            QVERIFY2(std::abs(cpu.green() - expected) <= 4, qPrintable(trc + QString(" cpu %1 expected %2").arg(cpu.green()).arg(expected)));
            QString renderer;
            const QColor gpu(exported(state, 0, 10, "hdr-" + trc + ".mp4", &renderer).pixel(32, 24));
            QVERIFY2(std::abs(gpu.green() - expected) <= 6,
                     qPrintable(trc + QString(" gpu %1 expected %2 ").arg(gpu.green()).arg(expected) + renderer));
        }
        // PQ reference white lands near SDR white; the 1000 nit peak at it.
        float white[3] = {0.5807f, 0.5807f, 0.5807f};
        hdr::toSdr(white, VideoFrame::Pq);
        QVERIFY2(white[0] > 0.9f && white[0] < 0.99f, qPrintable(QString::number(white[0])));
        float peak[3] = {0.7518f, 0.7518f, 0.7518f};
        hdr::toSdr(peak, VideoFrame::Pq);
        QVERIFY(peak[0] > 0.99f);
    }

    void scopesMeasureFrames()
    {
        // Left half pure red, right half mid grey.
        QImage frame(64, 32, QImage::Format_RGBA8888);
        frame.fill(QColor(128, 128, 128));
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                frame.setPixelColor(x, y, Qt::red);
        const QVector<int> red = ScopeItem::histogram(frame, 0);
        QCOMPARE(red[255], 32 * 32);
        QCOMPARE(red[128], 32 * 32);
        const QVector<int> luma = ScopeItem::histogram(frame, 3);
        QCOMPARE(luma[54], 32 * 32); // Rec. 709 luma of pure red
        // Luma waveform: the red columns light up at 54, the grey ones at 128.
        const QImage wave = ScopeItem::waveform(frame, false, 1);
        QCOMPARE(wave.size(), QSize(64, 256));
        QVERIFY(qGreen(wave.pixel(10, 255 - 54)) > 100);
        QVERIFY(qGreen(wave.pixel(10, 255 - 128)) == 0);
        QVERIFY(qGreen(wave.pixel(50, 255 - 128)) > 100);
        // Vectorscope: grey sits in the middle; red up and to the left of
        // it, toward the R target.
        const QImage vector = ScopeItem::vectorscope(frame, 1);
        QVERIFY(qGreen(vector.pixel(128, 128)) > 100);
        const int rx = int(128 - 0.1146f * 254), ry = int(128 - 0.5f * 254);
        QVERIFY(qGreen(vector.pixel(std::clamp(rx, 0, 255), std::clamp(ry, 0, 255))) > 100);
        // Parade: three columns, red's at the top for the red half.
        const QImage parade = ScopeItem::parade(frame, 1);
        QCOMPARE(parade.width(), 64 * 3);
        QVERIFY(qRed(parade.pixel(10, 0)) > 100);
    }

    void blendModesOnBothRenderers()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        const MediaInfo info = MediaInfo::probe(m_colors);
        TimelineState state = TimelineState::makeDefault();
        state.place(info, 0, 1'000'000, 0, 0, 3, false, true, false);                           // red on V1
        const int top = state.place(info, 1'000'000, 2'000'000, 0, 1, 3, false, true, false).first(); // green on V2
        QVERIFY(state.setParam(top, 1, "blend", effects::Difference, 0));
        Compositor compositor(RenderOptions{false});
        const QColor cpu(Compositor::flatten(compositor.layers(state, 5, 1.0), QSize(64, 48)).pixel(32, 24));
        QVERIFY2(cpu.red() > 200 && cpu.green() > 200 && cpu.blue() < 60, qPrintable(cpu.name()));

        const QString out = m_media.filePath("blend.mp4");
        QString error, renderer;
        QVERIFY2(Exporter::run(single(state), 0, 10, out, "h264", [](double) { return true; }, &error, true, {}, &renderer),
                 qPrintable(error));
        VideoDecoder decoder(out, false);
        const QColor gpu(decoder.frameAt(200'000).pixel(32, 24));
        QVERIFY2(gpu.red() > 190 && gpu.green() > 190 && gpu.blue() < 70, qPrintable(gpu.name() + " " + renderer));
    }

    void templatesAndPresets()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        QTemporaryDir data;
        MediaPool pool;
        pool.load({m_colors}, {});
        Timeline timeline(&pool);
        PresetLibrary library(&timeline, data.path());
        QVERIFY(library.templates().size() >= 5);
        QString lowerThird;
        for (const QVariant &t : library.templates())
            if (t.toMap().value("name") == "Lower Third")
                lowerThird = t.toMap().value("path").toString();
        QVERIFY(!lowerThird.isEmpty());
        const int graphic = library.insertTemplate(lowerThird, 0);
        QVERIFY(graphic > 0);
        const Clip *clip = timeline.state().find(graphic);
        QCOMPARE(clip->kind, QString("title"));
        int layers = 0;
        for (const Effect &e : clip->effects)
            layers += effects::isLayer(e.type);
        QCOMPARE(layers, 4);
        // The slide-in keyframe at 0.5 s lands on frame 15 at 30 fps.
        QCOMPARE(clip->effects[0].params["x"].keys.last().time, 15.0);
        // It renders.
        Compositor compositor(RenderOptions{false});
        QCOMPARE(compositor.layers(timeline.state(), 30, 0.25).layers.size(), 1);

        const QVariantList ids = timeline.placeMedia(m_colors, 200);
        QVERIFY(timeline.addEffect({ids[0]}, "blur"));
        QVERIFY(library.savePreset("Soft", ids[0].toInt(), {2}));
        QCOMPARE(library.presets().size(), 1);
        const QVariantList other = timeline.placeMedia(m_colors, 400);
        QVERIFY(library.applyPreset(library.presets().first().toMap().value("path").toString(), {other[0]}));
        QVERIFY(timeline.state().find(other[0].toInt())->effect("blur"));
    }

    void importsPremierePresets()
    {
        // The shape of a Premiere .prfpst: presets reference components,
        // components reference params by ObjectRef.
        const QByteArray xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<PremiereData Version="3">
 <PresetFilterPresetItem ObjectID="1" ClassID="a" Version="1" PresetName="Dreamy Blur">
  <FilterPreset Version="1"><Component ObjectRef="2"/><Component ObjectRef="5"/><Component ObjectRef="7"/></FilterPreset>
 </PresetFilterPresetItem>
 <VideoFilterComponent ObjectID="2" ClassID="b" Version="9">
  <Component Version="7"><Params Version="1"><Param Index="0" ObjectRef="3"/></Params><DisplayName>Gaussian Blur</DisplayName></Component>
  <MatchName>AE.ADBE Gaussian Blur 2</MatchName>
 </VideoFilterComponent>
 <VideoComponentParam ObjectID="3" ClassID="c" Version="10">
  <Name>Blurriness</Name>
  <StartKeyframe>-91445760000000000,15.,0,0,0,0,0,0</StartKeyframe>
  <Keyframes>0,10.,0,0;254016000000,40.,0,0;</Keyframes>
 </VideoComponentParam>
 <VideoFilterComponent ObjectID="5" ClassID="b" Version="9">
  <Component Version="7"><Params Version="1"><Param Index="0" ObjectRef="6"/></Params><DisplayName>Tint</DisplayName></Component>
  <MatchName>AE.ADBE Tint</MatchName>
 </VideoFilterComponent>
 <VideoComponentParam ObjectID="6" ClassID="c" Version="10"><Name>Amount to Tint</Name><StartKeyframe>-1,60.,0</StartKeyframe></VideoComponentParam>
 <VideoFilterComponent ObjectID="7" ClassID="b" Version="9">
  <Component Version="7"><DisplayName>Warp Stabilizer</DisplayName></Component>
  <MatchName>AE.ADBE SubspaceStabilizer</MatchName>
 </VideoFilterComponent>
</PremiereData>)";
        const auto presets = PresetLibrary::parsePremierePresets(xml, 30);
        QCOMPARE(presets.size(), 1);
        QCOMPARE(presets[0].name, QString("Dreamy Blur"));
        QCOMPARE(presets[0].effects.size(), 2);
        const Effect blur = effectFromJson(presets[0].effects[0].toObject());
        QCOMPARE(blur.type, QString("blur"));
        QCOMPARE(blur.params["blurriness"].keys.size(), 2);
        QCOMPARE(blur.params["blurriness"].keys[1].time, 30.0); // one second at 30 fps
        QCOMPARE(blur.params["blurriness"].keys[1].value, 40.0);
        QCOMPARE(effectFromJson(presets[0].effects[1].toObject()).params["amount"].value, 60.0);
        QCOMPARE(presets[0].skipped, QStringList{"Warp Stabilizer"});
    }

    void markersCarryNameColorAndMigrate()
    {
        TimelineState state = TimelineState::makeDefault();
        QVERIFY(state.toggleMarker(30));
        Marker edited{45, 15, "Intro", "cold open", 3};
        QVERIFY(state.setMarker(30, edited));
        QCOMPARE(state.markers.size(), 1);
        const TimelineState back = TimelineState::fromJson(state.toJson());
        QCOMPARE(back.markers[0], edited);
        QJsonObject old = state.toJson();
        old["markers"] = QJsonArray{12, 60};
        const TimelineState v1 = TimelineState::fromJson(old);
        QCOMPARE(v1.markers.size(), 2);
        QCOMPARE(v1.markers[1].frame, 60);
        QCOMPARE(v1.markers[1].color, 0);
        QVERIFY(state.removeMarker(45));
        QVERIFY(state.markers.isEmpty());
    }

    void groupsAndCloseGap()
    {
        TimelineState state = TimelineState::makeDefault();
        const QList<int> a = state.place(fakeMedia("a", 3), -1, -1, 0, 0, 3, false);
        const QList<int> b = state.place(fakeMedia("b", 1), -1, -1, 150, 0, 3, false);
        QVERIFY(state.group({a[0], b[0]}, true));
        QCOMPARE(state.withGroups({a[0]}).size(), 2);
        QCOMPARE(TimelineState::fromJson(state.toJson()).withGroups({b[0]}).size(), 2);
        QCOMPARE(state.gaps().size(), 1);
        QCOMPARE(state.gaps()[0], qMakePair(qint64(90), qint64(150)));
        state.toggleMarker(160);
        QVERIFY(state.closeGaps());
        QCOMPARE(state.find(b[0])->start, 90);
        QCOMPARE(state.find(b[1])->start, 90); // its audio stays in sync
        QCOMPARE(state.markers[0].frame, 100);
        QVERIFY(state.gaps().isEmpty());
        QVERIFY(state.group({a[0]}, false));
        QCOMPARE(state.withGroups({a[0]}).size(), 1);
    }

    void keyframeInterpolation()
    {
        Param p;
        p.keys = {{0, 0, 0}, {10, 100, 0}};
        QCOMPARE(p.at(5), 50.0);
        p.keys[0].interpolation = 4; // ease out of the first key: slow start
        QVERIFY(p.at(2) < 20);
        p.keys[0].interpolation = 1; // hold
        QCOMPARE(p.at(9), 0.0);
        p.keys = {{0, 0, 5}, {10, 100, 5}, {20, 0, 5}};
        QVERIFY(p.at(10) == 100 && p.at(9) > 90); // auto Bezier passes through keys smoothly
        QVERIFY(p.moveKey(10, 12, 80));
        QCOMPARE(p.keys[1].time, 12.0);
        QCOMPARE(p.keys[1].value, 80.0);
    }

    void mediaLinksSurviveMovesAndCollect()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        QTemporaryDir work, state;
        QDir(work.path()).mkpath("job/footage");
        const QString media = work.filePath("job/footage/clip.mp4");
        QVERIFY(QFile::copy(m_colors, media));
        {
            MediaPool pool;
            Timeline timeline(&pool);
            Project project(&pool, &timeline, state.path());
            pool.load({media}, {});
            timeline.placeMedia(media, 0);
            const int footage = pool.newBin("Footage");
            QVERIFY(pool.moveToBin({media}, footage));
            pool.setLabel({media}, 2);
            QCOMPARE(pool.newBin("Footage"), footage + 1);
            QCOMPARE(pool.binName(footage + 1), QString("Footage 01"));
            QVERIFY(project.save(work.filePath("job/edit.pcro")));
        }
        // Move the whole job folder: links follow, relative to the project.
        QVERIFY(QDir(work.path()).rename("job", "moved"));
        {
            MediaPool pool;
            Timeline timeline(&pool);
            Project project(&pool, &timeline, state.path());
            QVERIFY(project.open(work.filePath("moved/edit.pcro")));
            QVERIFY(pool.offlinePaths().isEmpty());
            QCOMPARE(timeline.state().clips.first().path, work.filePath("moved/footage/clip.mp4"));
            // Bins and labels follow the relinked file.
            const QString moved = work.filePath("moved/footage/clip.mp4");
            QCOMPARE(pool.binName(pool.binOf(moved)), QString("Footage"));
            QCOMPARE(pool.labelOf(moved), 2);
            QCOMPARE(pool.bins().size(), 2);
        }
        // Media moved on its own: Link Media finds it by name in a folder.
        QDir(work.path()).mkpath("elsewhere");
        QVERIFY(QFile::rename(work.filePath("moved/footage/clip.mp4"), work.filePath("elsewhere/clip.mp4")));
        MediaPool pool;
        Timeline timeline(&pool);
        Project project(&pool, &timeline, state.path());
        QVERIFY(project.open(work.filePath("moved/edit.pcro")));
        QCOMPARE(pool.offlinePaths().size(), 1);
        QCOMPARE(project.relinkFromFolder(work.path()), 1);
        QVERIFY(pool.offlinePaths().isEmpty());
        QCOMPARE(timeline.state().clips.first().path, work.filePath("elsewhere/clip.mp4"));
        // Project Manager: everything into one folder.
        project.collectFiles(work.filePath("collected"));
        QVERIFY(QFile::exists(work.filePath("collected/Media/clip.mp4")));
        Project::Document copy;
        QString error;
        QVERIFY(Project::readFile(work.filePath("collected/edit.pcro"), &copy, &error));
        QCOMPARE(copy.sequences.first().state.clips.first().path, work.filePath("collected/Media/clip.mp4"));
    }

    // ---- Theme and language ------------------------------------------------------

    void themeFallsBack()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QString("black"));
    }

    void themeReadsAccent()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        QFile colors(dir.path() + "/theme/colors.toml");
        QVERIFY(colors.open(QIODevice::WriteOnly));
        colors.write("accent = \"#112233\"\n");
        colors.close();
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.accentForeground(), QString("white"));
    }

    void translatorFallsBackToEnglish()
    {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorPicksPluralForms()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "ru\n");
        write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"}})");
        write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})");
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
    }

    // ---- Interpret Footage: pixel aspect and field order ----------------------

    void interpretPixelAspectAndFieldOrder()
    {
        if (m_colors.isEmpty())
            QSKIP("ffmpeg isn't installed");
        MediaPool pool;
        pool.load({m_colors}, {});
        QCOMPARE(pool.info(m_colors)->width, 64);
        QCOMPARE(pool.info(m_colors)->nativePixelAspect, 1.0);
        // Anamorphic 2:1 doubles the picture's width wherever it's fitted.
        pool.interpretFormat({m_colors}, 2.0, "upper");
        QCOMPARE(pool.info(m_colors)->width, 128);
        QCOMPARE(pool.info(m_colors)->height, 48);
        QCOMPARE(MediaInfo::knownDisplaySize(m_colors), QSize(128, 48));
        QCOMPARE(pool.info(m_colors)->fieldOrder, QString("upper"));
        QCOMPARE(pool.get(m_colors).value("videoInfo").toString(), QString("64 x 48 (2.0000) (h264)"));
        const QVariantMap described = pool.interpretation(m_colors);
        QCOMPARE(described.value("pixelAspect").toDouble(), 2.0);
        QCOMPARE(described.value("nativeFieldOrder").toString(), QString("none"));
        // D1/DV NTSC narrows it.
        pool.interpretFormat({m_colors}, 0.9091, "");
        QCOMPARE(pool.info(m_colors)->width, 58);
        QCOMPARE(pool.info(m_colors)->fieldOrder, QString("none"));
        // Saved with the project and back on open.
        const QJsonObject saved = pool.organization();
        QCOMPARE(saved.value("pixelAspect").toObject().value(m_colors).toDouble(), 0.9091);
        pool.interpretFormat({m_colors}, 0, "");
        QCOMPARE(pool.info(m_colors)->width, 64);
        QCOMPARE(MediaInfo::knownDisplaySize(m_colors), QSize(64, 48));
        MediaPool reopened;
        reopened.load({m_colors}, {});
        reopened.setOrganization(saved);
        QCOMPARE(reopened.info(m_colors)->width, 58);
        // Both renderers fit the picture by its display size: anamorphic 2:1
        // in a 64 x 48 sequence letterboxes to 64 x 24, black above and below.
        {
            MediaPool squeezed;
            squeezed.load({m_colors}, {});
            Timeline timeline(&squeezed);
            timeline.placeMedia(m_colors, 0);
            squeezed.interpretFormat({m_colors}, 2.0, "");
            Compositor compositor(RenderOptions{false});
            const QImage frame = Compositor::flatten(compositor.layers(timeline.state(), 2, 1.0), QSize(64, 48));
            QVERIFY2(frame.pixelColor(32, 3).red() < 40, qPrintable(frame.pixelColor(32, 3).name()));
            QVERIFY2(frame.pixelColor(32, 24).red() > 150, qPrintable(frame.pixelColor(32, 24).name()));
            squeezed.interpretFormat({m_colors}, 0, "");
            const QImage full = Compositor::flatten(compositor.layers(timeline.state(), 3, 1.0), QSize(64, 48));
            QVERIFY2(full.pixelColor(32, 3).red() > 150, qPrintable(full.pixelColor(32, 3).name()));
        }
        // A new project forgets it.
        reopened.clear();
        QCOMPARE(MediaInfo::probe(m_colors).width, 64);
        // Paths move with the files.
        const QJsonObject moved = MediaPool::remapOrganization(saved, {{m_colors, "/elsewhere/colors.mp4"}});
        QVERIFY(moved.value("pixelAspect").toObject().contains("/elsewhere/colors.mp4"));
    }

    // ---- Project panel Freeform view ---------------------------------------------

    void freeformPositionsAlignAndSave()
    {
        MediaPool pool;
        pool.setFreeformPositions({{"a", QVariantMap{{"x", 1.2}, {"y", 0.1}}},
                                   {"b", QVariantMap{{"x", 1.4}, {"y", 0.0}}},
                                   {"c", QVariantMap{{"x", -3.0}, {"y", 2.6}}}});
        QVariantMap at = pool.freeformPositions();
        QCOMPARE(at.value("c").toMap().value("x").toDouble(), 0.0); // kept on the canvas
        // Align to Grid: b is higher so it takes the cell; a moves along.
        pool.alignFreeformToGrid({"a", "b", "c"}, 1.0, 1.0);
        at = pool.freeformPositions();
        QCOMPARE(at.value("b").toMap().value("x").toDouble(), 1.0);
        QCOMPARE(at.value("a").toMap().value("x").toDouble(), 2.0);
        QCOMPARE(at.value("a").toMap().value("y").toDouble(), 0.0);
        QCOMPARE(at.value("c").toMap().value("y").toDouble(), 3.0);
        // Reset to Grid: in the order given, two to a row.
        pool.resetFreeformToGrid({"c", "a", "b"}, 2, 1.5, 1.0);
        at = pool.freeformPositions();
        QCOMPARE(at.value("c").toMap().value("x").toDouble(), 0.0);
        QCOMPARE(at.value("a").toMap().value("x").toDouble(), 1.5);
        QCOMPARE(at.value("b").toMap().value("y").toDouble(), 1.0);
        pool.setFreeformTileSize(220);
        pool.setViewState("guides:1", QVariantMap{{"vertical", QVariantList{0.25}}});
        // Saved with the project, remapped when files move, gone on New Project.
        const QJsonObject saved = pool.organization();
        MediaPool reopened;
        reopened.setOrganization(saved);
        QCOMPARE(reopened.freeformTileSize(), 220.0);
        QCOMPARE(reopened.freeformPositions().value("a").toMap().value("x").toDouble(), 1.5);
        QCOMPARE(reopened.viewState("guides:1").toMap().value("vertical").toList().value(0).toDouble(), 0.25);
        const QJsonObject moved = MediaPool::remapOrganization(saved, {{"a", "/new/a"}});
        QVERIFY(moved.value("freeform").toObject().value("positions").toObject().contains("/new/a"));
        reopened.clearFreeformPositions({"a"});
        QVERIFY(!reopened.freeformPositions().contains("a"));
        reopened.clear();
        QVERIFY(reopened.freeformPositions().isEmpty());
        QCOMPARE(reopened.freeformTileSize(), 150.0);
        QVERIFY(!reopened.viewState("guides:1").isValid());
    }

    // ---- Keyboard presets -----------------------------------------------------------

    void keyboardPresetsSaveLoadExportImport()
    {
        QTemporaryDir dir;
        Keymap keymap(dir.path() + "/keyboard.json");
        keymap.define("edit.undo", "Undo", "Edit", {"Ctrl+Z"});
        keymap.define("tool.razor", "Razor Tool", "Tools", {"C"});
        QCOMPARE(keymap.currentPreset(), Keymap::defaultPresetName());
        keymap.addKey("tool.razor", "Ctrl+Z"); // takes it from Undo
        QCOMPARE(keymap.currentPreset(), QString());
        QVERIFY(keymap.savePreset("Mine"));
        QCOMPARE(keymap.presets(), QStringList({Keymap::defaultPresetName(), "Mine"}));
        QVERIFY(keymap.loadPreset(Keymap::defaultPresetName()));
        QCOMPARE(keymap.keys("edit.undo"), QStringList{"Ctrl+Z"});
        QVERIFY(keymap.loadPreset("Mine"));
        QCOMPARE(keymap.keys("tool.razor"), QStringList({"C", "Ctrl+Z"}));
        QVERIFY(keymap.keys("edit.undo").isEmpty());
        QCOMPARE(keymap.currentPreset(), QString("Mine"));
        // The preset in use survives a restart.
        {
            Keymap again(dir.path() + "/keyboard.json");
            again.define("edit.undo", "Undo", "Edit", {"Ctrl+Z"});
            QCOMPARE(again.currentPreset(), QString("Mine"));
            QVERIFY(again.keys("edit.undo").isEmpty());
        }
        // Export, then import into a fresh keyboard elsewhere.
        const QString file = dir.path() + "/out/editor.json";
        QVERIFY(keymap.exportTo(file, "Editor"));
        QTemporaryDir other;
        Keymap fresh(other.path() + "/keyboard.json");
        fresh.define("edit.undo", "Undo", "Edit", {"Ctrl+Z"});
        fresh.define("tool.razor", "Razor Tool", "Tools", {"C"});
        QCOMPARE(fresh.importFrom(file), QString("Editor"));
        QCOMPARE(fresh.commandFor("Ctrl+Z"), QString("tool.razor"));
        QCOMPARE(fresh.currentPreset(), QString("Editor"));
        QVERIFY(fresh.presets().contains("Editor"));
        // Something that isn't a preset changes nothing.
        write(other.path() + "/junk.json", R"({"nothing": "here"})");
        QCOMPARE(fresh.importFrom(other.path() + "/junk.json"), QString());
        QCOMPARE(fresh.commandFor("Ctrl+Z"), QString("tool.razor"));
        QVERIFY(fresh.deletePreset("Editor"));
        QVERIFY(!fresh.presets().contains("Editor"));
        QVERIFY(!fresh.deletePreset(Keymap::defaultPresetName()));
    }

    // ---- Translations -------------------------------------------------------------------

    void translatorLanguageOverride()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "fr\n");
        write(dir.path() + "/de.json", R"({"Save": "Speichern"})");
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("fr"));
        QVERIFY(translator.translate("Main", "Save").isNull()); // no French catalog: English
        translator.setLanguageOverride("de");
        QCOMPARE(translator.language(), QString("de"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Speichern"));
        QVERIFY(translator.translate("Main", "Open").isNull()); // missing string: English
        translator.setLanguageOverride("");
        QCOMPARE(translator.language(), QString("fr"));
        translator.setLanguageOverride("../etc"); // not a language code
        QCOMPARE(translator.languageOverride(), QString());
    }

    void bundledCatalogsTranslateAndKeepPlaceholders()
    {
        Translator translator({}, ":/i18n");
        const QStringList codes{"de", "es", "fr", "ja", "ne"};
        QStringList available;
        for (const QVariant &entry : translator.languages())
            available.append(entry.toMap().value("code").toString());
        for (const QString &code : codes)
            QVERIFY2(available.contains(code), qPrintable(code));
        static const QRegularExpression placeholder("%(\\d|n)");
        for (const QString &code : codes) {
            QFile file(":/i18n/" + code + ".json");
            QVERIFY(file.open(QIODevice::ReadOnly));
            QJsonParseError error;
            const QJsonObject catalog = QJsonDocument::fromJson(file.readAll(), &error).object();
            QVERIFY2(error.error == QJsonParseError::NoError, qPrintable(code + ": " + error.errorString()));
            QVERIFY2(catalog.size() > 300, qPrintable(code));
            for (const char *core : {"Save", "Open Project…", "Interpret Footage", "Keyboard Shortcuts", "Preferences", "Freeform View"})
                QVERIFY2(!catalog.value(core).toString().isEmpty(), qPrintable(code + ": " + core));
            // A translation must keep every %1 and %n its English has, or
            // the app shows the wrong numbers or none.
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                auto marks = [](const QString &text) {
                    QStringList found;
                    for (auto m = placeholder.globalMatch(text); m.hasNext();)
                        found.append(m.next().captured());
                    found.sort();
                    found.removeDuplicates();
                    return found;
                };
                const QStringList expected = marks(it.key());
                const QStringList forms = it.value().isObject() ? QStringList{it.value().toObject().value("other").toString()}
                                                               : QStringList{it.value().toString()};
                for (const QString &form : forms)
                    if (!form.isEmpty())
                        QVERIFY2(marks(form) == expected, qPrintable(code + ": " + it.key() + " -> " + form));
            }
        }
        translator.setLanguageOverride("de");
        QVERIFY(!translator.translate("Main", "Save").isEmpty());
        // A string no catalog has falls back to English (Qt shows the source).
        QVERIFY(translator.translate("Main", "A sentence nobody translated").isNull());
    }

    void settingsHaveMonitorButtonsAndLanguage()
    {
        const QVariantMap defaults = Settings::defaults();
        QVERIFY(defaults.value("monitorSourceButtons").toStringList().contains("insert"));
        QVERIFY(defaults.value("monitorProgramButtons").toStringList().contains("lift"));
        QCOMPARE(defaults.value("generalLanguage").toString(), QString());
        QTemporaryDir dir;
        {
            Settings prefs(dir.path() + "/preferences.json");
            prefs.set("monitorProgramButtons", QStringList{"play", "spacer", "addMarker"});
        }
        Settings reopened(dir.path() + "/preferences.json");
        QCOMPARE(reopened.get("monitorProgramButtons").toStringList(), QStringList({"play", "spacer", "addMarker"}));
    }

private:
    static void write(const QString &path, const QByteArray &contents)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }
};

QTEST_MAIN(PremiercroTests)
#include "premiercro_tests.moc"
