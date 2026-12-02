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

    void lumetriHueSaturationCurves()
    {
        const auto run = [](const QVariantMap &strings, float r, float g, float b) {
            Effect e = effects::make("lumetri");
            for (auto it = strings.begin(); it != strings.end(); ++it)
                e.strings[it.key()] = it.value();
            const auto lut = lumetri::bake(e, 0);
            if (lut)
                lut->apply(r, g, b);
            return QVector<float>{r, g, b, lut ? 1.0f : 0.0f};
        };
        // Missing (an older project), empty or flat at 0.5: no curve.
        Effect old = effects::make("lumetri");
        for (const char *key : {"curveHueHue", "curveHueLuma", "curveLumaSat", "curveSatSat"}) {
            QVERIFY(old.strings.contains(key));
            old.strings.remove(key);
        }
        QVERIFY(!lumetri::bake(old, 0));
        for (const char *key : {"curveHueSat", "curveHueHue", "curveHueLuma", "curveLumaSat", "curveSatSat"})
            QVERIFY2(run({{key, "0.2,0.5;0.6,0.5"}}, 1, 0, 0)[3] == 0, key);
        QCOMPARE(ToneCurve().atFlat(0.3), 0.5);
        QCOMPARE(ToneCurve::parse("0,0.2;1,0.2").atFlat(0.7), 0.2);

        // Hue vs Hue: red pulled a third of a turn becomes green; blue,
        // away from the points, stays.
        const QString redToGreen = "0,0.8333;0.1,0.5;0.9,0.5";
        QVector<float> c = run({{"curveHueHue", redToGreen}}, 1, 0, 0);
        QVERIFY2(c[1] > 0.9f && c[0] < 0.1f, qPrintable(QString("%1 %2 %3").arg(c[0]).arg(c[1]).arg(c[2])));
        c = run({{"curveHueHue", redToGreen}}, 0, 0, 1);
        QVERIFY(c[2] > 0.95f && c[0] < 0.05f && c[1] < 0.05f);
        c = run({{"curveHueHue", redToGreen}}, 0.5f, 0.5f, 0.5f);
        QVERIFY(std::abs(c[0] - 0.5f) < 0.01f && std::abs(c[1] - 0.5f) < 0.01f); // gray has no hue

        // Hue vs Luma: blue brightens, gray doesn't.
        const QString brightBlue = "0.567,0.5;0.667,1;0.767,0.5";
        c = run({{"curveHueLuma", brightBlue}}, 0, 0, 0.8f);
        QVERIFY(0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2] > 0.0722f * 0.8f + 0.2f);
        c = run({{"curveHueLuma", brightBlue}}, 0.4f, 0.4f, 0.4f);
        QVERIFY(std::abs(c[0] - 0.4f) < 0.01f && std::abs(c[2] - 0.4f) < 0.01f);

        // Luma vs Saturation: highlights lose their color, shadows keep it.
        const QString paleHighlights = "0,0.5;0.5,0.5;1,0";
        c = run({{"curveLumaSat", paleHighlights}}, 1, 1, 0.1f); // yellow, luma 0.93
        QVERIFY2(c[2] > 0.6f, qPrintable(QString::number(c[2])));
        c = run({{"curveLumaSat", paleHighlights}}, 0.4f, 0, 0); // dark red, luma 0.09
        QVERIFY(c[0] > 0.38f && c[1] < 0.02f);

        // Saturation vs Saturation: full color drops, muted color stays.
        const QString tameVivid = "0,0.5;0.5,0.5;1,0.1";
        c = run({{"curveSatSat", tameVivid}}, 1, 0, 0);
        QVERIFY(c[1] > 0.6f);
        c = run({{"curveSatSat", tameVivid}}, 0.6f, 0.5f, 0.5f);
        QVERIFY(std::abs(c[0] - 0.6f) < 0.01f && std::abs(c[1] - 0.5f) < 0.01f);

        // Hue vs Saturation still works as it did.
        c = run({{"curveHueSat", "0,0;0.1,0.5;0.9,0.5"}}, 1, 0, 0);
        QVERIFY(std::abs(c[0] - c[1]) < 0.05f);
    }

    void lumetriSavesCube()
    {
        // The grade written out reads back as a look that does the same.
        Effect e = effects::make("lumetri");
        e.strings["curveHueHue"] = "0,0.8333;0.1,0.5;0.9,0.5";
        e.strings["curveRed"] = "0,0;0.5,0.6;1,1";
        const QString path = m_media.filePath("grade.cube");
        QString error;
        QVERIFY2(lumetri::writeCube(path, {&e}, 0, {}, 17, "grade", &error), qPrintable(error));
        const auto cube = lumetri::loadCube(path, &error);
        QVERIFY2(cube && cube->size == 17, qPrintable(error));
        const auto baked = lumetri::bake(e, 0);
        QVERIFY(baked);
        for (const QVector<float> &color : {QVector<float>{1, 0, 0}, QVector<float>{0.3f, 0.6f, 0.2f}, QVector<float>{0.5f, 0.5f, 0.5f}}) {
            float r1 = color[0], g1 = color[1], b1 = color[2], r2 = r1, g2 = g1, b2 = b1;
            cube->apply(r1, g1, b1);
            baked->apply(r2, g2, b2);
            QVERIFY2(std::abs(r1 - r2) < 0.04f && std::abs(g1 - g2) < 0.04f && std::abs(b1 - b2) < 0.04f,
                     qPrintable(QString("%1 %2 %3 / %4 %5 %6").arg(r1).arg(g1).arg(b1).arg(r2).arg(g2).arg(b2)));
        }
        // Basic Correction goes first: one stop of exposure doubles a gray.
        ColorParams basic;
        basic.exposure = 1;
        const QString exposed = m_media.filePath("exposed.cube");
        QVERIFY(lumetri::writeCube(exposed, {}, 0, [&](float &r, float &g, float &b) { gradeColor(r, g, b, basic); }, 33, {}, &error));
        const auto bright = lumetri::loadCube(exposed, &error);
        QVERIFY(bright);
        float r = 0.25f, g = 0.25f, b = 0.25f;
        bright->apply(r, g, b);
        QVERIFY2(std::abs(r - 0.5f) < 0.02f, qPrintable(QString::number(r)));
        QVERIFY(!lumetri::writeCube("/nonexistent-dir/x.cube", {&e}, 0, {}, 33, {}, &error));
    }

    void scopeVariantsAndEyedropper()
    {
        // Left half pure red, right half mid grey.
        QImage frame(64, 32, QImage::Format_RGBA8888);
        frame.fill(QColor(128, 128, 128));
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                frame.setPixelColor(x, y, Qt::red);
        ScopeItem::Options options;
        // Rec. 601 weighs red more than Rec. 709: 76 against 54.
        options.colorspace = "rec601";
        QCOMPARE(ScopeItem::histogram(frame, 3, "rec601")[76], 32 * 32);
        QCOMPARE(ScopeItem::histogram(frame, 3, "rec709")[54], 32 * 32);
        QImage wave = ScopeItem::waveform(frame, "luma", options);
        QVERIFY(qGreen(wave.pixel(10, 255 - 76)) > 100);
        // Unclamped, the plot runs -20 to 120 IRE over 358 rows.
        options.colorspace = "rec709";
        options.clamp = false;
        wave = ScopeItem::waveform(frame, "luma", options);
        QCOMPARE(wave.height(), 358);
        const auto row = [](double level) { return int(std::lround((1.2 - level) / 1.4 * 357)); };
        QVERIFY(qGreen(wave.pixel(50, row(128 / 255.0))) > 100);
        // YC: red's chroma swings its composite well above and below its
        // luma; grey has none.
        wave = ScopeItem::waveform(frame, "yc", options);
        const double redLuma = 0.2126, swing = std::hypot(0.492 * -redLuma, 0.877 * (1 - redLuma));
        QVERIFY(qBlue(wave.pixel(10, row(redLuma + swing))) > 100);
        QVERIFY(qBlue(wave.pixel(10, row(std::max(-0.2, redLuma - swing)))) > 100); // past -20 IRE, on the edge
        QVERIFY(qBlue(wave.pixel(50, row(redLuma + swing))) == 0);
        options.clamp = true;
        wave = ScopeItem::waveform(frame, "yc", options);
        QVERIFY(qBlue(wave.pixel(10, 255)) > 100); // cut off at 0 IRE
        // YUV parade: grey's Cb and Cr sit in the middle; red's Cr is at the top.
        options.paradeType = "yuv";
        const QImage parade = ScopeItem::parade(frame, options);
        QCOMPARE(parade.width(), 64 * 3);
        QVERIFY(qBlue(parade.pixel(64 + 50, 128)) > 100);
        QVERIFY(qRed(parade.pixel(128 + 10, 0)) > 100);
        // HLS vectorscope: red at the edge where the YUV scope's R target is.
        const QImage hls = ScopeItem::vectorscope(frame, true, options);
        QVERIFY(qGreen(hls.pixel(128, 128)) > 100);
        const double angle = std::atan2(0.5, -0.2126 / (2 * (1 - 0.0722)));
        const int hx = std::clamp(int(128 + std::cos(angle) * 0.5 * 254), 0, 255), hy = std::clamp(int(128 - std::sin(angle) * 0.5 * 254), 0, 255);
        QVERIFY(qGreen(hls.pixel(hx, hy)) > 100);

        // The eyedropper averages a small square; Auto reads the levels.
        QCOMPARE(ScopeSource::sample(frame, 0.1, 0.5, 2), QColor(Qt::red));
        QCOMPARE(ScopeSource::sample(frame, 0.9, 0.5, 2), QColor(128, 128, 128));
        QVERIFY(!ScopeSource::sample(QImage(), 0.5, 0.5, 2).isValid());
        const QVariantMap levels = ScopeSource::levelsOf(frame);
        QVERIFY(std::abs(levels.value("low").toDouble() - 54 / 255.0) < 0.01);
        QVERIFY(std::abs(levels.value("high").toDouble() - 128 / 255.0) < 0.01);
        QVERIFY(ScopeSource::levelsOf(QImage()).isEmpty());
        // Picking waits for a frame, then answers once.
        ScopeSource *source = ScopeSource::instance();
        QSignalSpy picked(source, &ScopeSource::picked);
        source->startPick("wb");
        QVERIFY(source->picking() && source->wanted());
        source->cancelPick();
        QVERIFY(!source->picking() && !source->wanted());
        source->startPick("wb");
        source->deliver(frame);
        QTRY_VERIFY(source->hasFrame());
        source->pick(0.1, 0.5);
        QCOMPARE(picked.size(), 1);
        QCOMPARE(picked[0][0].toString(), QString("wb"));
        QCOMPARE(picked[0][1].value<QColor>(), QColor(Qt::red));
        QVERIFY(!source->picking() && !source->wanted());
    }

    void keyframeBezierHandles()
    {
        // Eased keys are a smoothstep; dragging a handle bends the curve.
        Param p;
        p.keys = {{0, 0, 2}, {30, 100, 2}};
        QVERIFY(std::abs(p.at(15) - 50) < 1e-6);
        QVERIFY(std::abs(p.velocityAt(0.5)) < 1);
        QCOMPARE(p.outHandle(0).speed, 0.0);
        QVERIFY(p.setHandles(0, 0, 0.33, 10, 0.5));
        QVERIFY(p.at(5) > 30);                 // leaves fast now
        QCOMPARE(p.at(30), 100.0);             // ends stay put
        QVERIFY(std::abs(p.velocityAt(0.2) - 10) < 0.5);
        // Auto Bezier becomes Continuous when its handles move.
        Param a;
        a.keys = {{0, 0, 5}, {10, 50, 5}, {20, 0, 5}};
        QVERIFY(a.setHandles(10, 2, 0.4, 2, 0.4));
        QCOMPARE(a.keys[1].interpolation, 6);
        // Picking an interpolation drops the dragged handles.
        QVERIFY(a.setInterpolation(10, 0));
        QCOMPARE(a.keys[1].outInfluence, 0.0);
        QVERIFY(a.setInterpolation(0, 0));
        QCOMPARE(a.at(5), 25.0);
        // A curved spatial path passes through the keys but bows between them.
        Param x;
        x.keys = {{0, 0, 0}, {10, 100, 0}, {20, 100, 0}};
        const double straight = x.at(15);
        for (Keyframe &k : x.keys)
            k.spatial = 1;
        QCOMPARE(x.at(10), 100.0);
        QVERIFY(x.at(15) != straight);
        // Handles and spatial survive JSON; old three-number keys still read.
        Keyframe back;
        QVERIFY(keyframeFromJson(keyframeToJson(p.keys[0]), back));
        QCOMPARE(back, p.keys[0]);
        QCOMPARE(keyframeToJson(Keyframe{5, 1, 0}).size(), 3);
        QVERIFY(keyframeFromJson(QJsonArray{4, 2, 3}, back));
        QCOMPARE(back.interpolation, 3);
        QCOMPARE(back.outInfluence, 0.0);
    }

    void graphicLayersArrangeAndAlign()
    {
        Timeline timeline;
        const int id = timeline.addTitle(0, "Back", 60);
        QVERIFY(id);
        QVERIFY(timeline.addLayer(id, "shape"));
        QVERIFY(timeline.addLayer(id, "text"));
        auto layers = [&] {
            QStringList types;
            for (const Effect &e : timeline.state().find(id)->effects)
                if (effects::isLayer(e.type))
                    types << e.type + ":" + e.strings.value("text", "").toString();
            return types;
        };
        auto indexOf = [&](const QString &type, int nth = 0) {
            const auto &list = timeline.state().find(id)->effects;
            for (int i = 0; i < list.size(); ++i)
                if (list[i].type == type && nth-- == 0)
                    return i;
            return -1;
        };
        // The first text layer goes to the front (the end of the list).
        const int back = indexOf("text");
        const int front = timeline.arrangeLayer(id, back, "front");
        QVERIFY(front > back);
        QCOMPARE(layers().last(), QString("text:Back"));
        QCOMPARE(timeline.arrangeLayer(id, front, "front"), front); // already there
        const int moved = timeline.arrangeLayer(id, front, "backward");
        QVERIFY(moved < front);
        QVERIFY(timeline.arrangeLayer(id, moved, "back") >= 0);
        QCOMPARE(layers().first(), QString("text:Back"));
        // Align one layer to the frame's left edge, then several to each other.
        const int shape = indexOf("shape");
        QVERIFY(timeline.alignLayers(id, {shape}, "left", 0));
        const Effect &s = timeline.state().find(id)->effects[shape];
        QVERIFY(std::abs(s.param("x", 0) - (-1920 / 2.0 + 300)) < 0.11); // 600 wide by default
        QVERIFY(timeline.alignLayers(id, {shape}, "bottom", 0));
        QVERIFY(std::abs(timeline.state().find(id)->effects[shape].param("y", 0) - (1080 / 2.0 - 60)) < 0.11);
        QVERIFY(!timeline.alignLayers(id, {shape, indexOf("text")}, "distributeH", 0)); // needs three
        QVERIFY(timeline.addLayer(id, "shape"));
        const int a = indexOf("shape", 0), b = indexOf("shape", 1);
        timeline.setParam(id, a, "x", -600, 0);
        timeline.setParam(id, b, "x", 600, 0);
        timeline.setParam(id, b, "width", 200, 0);
        const int t = indexOf("text", 1);
        timeline.setParam(id, t, "x", 500, 0);
        QVERIFY(timeline.alignLayers(id, {a, b, t}, "distributeH", 0));
        // Even gaps: what's between the outer two splits in half around the middle one.
        const auto &fx = timeline.state().find(id)->effects;
        const QRectF ra = Compositor::layerBox(fx[a], 0).translated(fx[a].param("x", 0), 0);
        const QRectF rb = Compositor::layerBox(fx[b], 0).translated(fx[b].param("x", 0), 0);
        const QRectF rt = Compositor::layerBox(fx[t], 0).translated(fx[t].param("x", 0), 0);
        QVERIFY2(std::abs((rt.left() - ra.right()) - (rb.left() - rt.right())) < 0.5,
                 qPrintable(QString("%1 %2").arg(rt.left() - ra.right()).arg(rb.left() - rt.right())));
        // Replace Fonts reaches every text layer, as one undo step.
        QVERIFY(timeline.fontsInUse().contains("Noto Sans"));
        QCOMPARE(timeline.replaceFont("Noto Sans", "DejaVu Serif"), 2);
        QVERIFY(!timeline.fontsInUse().contains("Noto Sans"));
        timeline.undo();
        QVERIFY(timeline.fontsInUse().contains("Noto Sans"));
    }

    void textLayerControls()
    {
        Effect text = effects::make("text");
        text.strings["text"] = "Tall\nline";
        const QRectF plain = Compositor::layerBox(text, 0);
        Effect vertical = text;
        vertical.strings["orientation"] = "Vertical";
        QVERIFY(Compositor::layerBox(vertical, 0).height() > plain.height());
        Effect tsume = text;
        tsume.params["tsume"].value = 100;
        QVERIFY(Compositor::layerBox(tsume, 0).width() < plain.width());
        Effect small = text;
        small.strings["caps"] = "Small Caps";
        QVERIFY(Compositor::layerBox(small, 0).width() != plain.width());
        // Justified lines fill the block; every alignment draws something.
        for (const char *align : {"Left", "Right", "Justify Left", "Justify All", "Justify Center"}) {
            Effect e = text;
            e.strings["text"] = "a few words here\nshort";
            e.strings["align"] = align;
            e.params["underline"].value = 1;
            e.params["fauxItalic"].value = 1;
            e.params["fauxBold"].value = 1;
            e.strings["script"] = "Superscript";
            const QImage image = Compositor::renderGraphic({e}, 0, 0.25, QSize(1920, 1080));
            QVERIFY2(!image.isNull() && image.pixelColor(image.width() / 2, image.height() / 2).alpha() >= 0, align);
        }
        // A polygon is a closed shape with its corners on the box.
        Effect polygon = effects::make("shape");
        polygon.strings["shape"] = "Polygon";
        polygon.params["sides"].value = 3;
        polygon.params["width"].value = 400;
        polygon.params["height"].value = 400;
        const QRectF box = Compositor::layerBox(polygon, 0);
        QVERIFY(std::abs(box.top() + 200) < 0.5 && box.bottom() < 200); // point up, base above the box's floor
        // Mask with Text cuts the text out of the shape under it.
        Effect under = effects::make("shape");
        under.params["width"].value = 1920;
        under.params["height"].value = 1080;
        Effect mask = effects::make("text");
        mask.strings["text"] = "MMMM";
        mask.params["size"].value = 400;
        mask.params["maskWithText"].value = 1;
        const QImage cut = Compositor::renderGraphic({under, mask}, 0, 0.25, QSize(1920, 1080));
        QCOMPARE(cut.pixelColor(10, 10).alpha(), 255);
        int holes = 0;
        for (int x = 0; x < cut.width(); ++x)
            holes += cut.pixelColor(x, cut.height() / 2).alpha() == 0;
        QVERIFY(holes > 10);
        // Stroke positions all draw.
        for (int position = 0; position < 3; ++position) {
            Effect stroked = polygon;
            stroked.params["strokeOn"].value = 1;
            stroked.params["strokePosition"].value = position;
            QVERIFY(!Compositor::renderGraphic({stroked}, 0, 0.25, QSize(1920, 1080)).isNull());
        }
    }

    void imageLayerFromFile()
    {
        QTemporaryDir dir;
        QImage red(200, 100, QImage::Format_ARGB32);
        red.fill(Qt::red);
        const QString path = dir.filePath("logo.png");
        QVERIFY(red.save(path));
        Effect layer = effects::make("image");
        layer.strings["path"] = path;
        QCOMPARE(Compositor::layerBox(layer, 0).size(), QSizeF(200, 100));
        const QImage frame = Compositor::renderGraphic({layer}, 0, 0.5, QSize(1920, 1080));
        QCOMPARE(frame.pixelColor(480, 270), QColor(Qt::red));
        QCOMPARE(frame.pixelColor(10, 10).alpha(), 0);
        // A missing file keeps a box to find and relink it by.
        layer.strings["path"] = dir.filePath("gone.png");
        QCOMPARE(Compositor::layerBox(layer, 0).size(), QSizeF(320, 180));
        const QImage offline = Compositor::renderGraphic({layer}, 0, 0.5, QSize(1920, 1080));
        int marked = 0;
        for (int x = 380; x < 580; ++x)
            marked += offline.pixelColor(x, 270).alpha() > 0;
        QVERIFY(marked > 5);
    }

    void captionTracksAndStyles()
    {
        Timeline timeline;
        const int first = timeline.addCaption(0, 30, "One");
        QVERIFY(first);
        QCOMPARE(timeline.state().captionTracks.size(), 1);
        QCOMPARE(timeline.addCaptionTrack("French"), 1);
        timeline.addCaption(0, 30, "Un");
        QCOMPARE(timeline.captions().size(), 1);
        QCOMPARE(timeline.state().captions.size(), 2); // one per track, both kept
        QVERIFY(timeline.state().toSrt().contains("Un") && !timeline.state().toSrt().contains("One"));
        QCOMPARE(timeline.state().captionAt(10)->text, QString("Un"));
        const int style = timeline.newCaptionStyle("Big", {{"size", 9}, {"position", "Top"}, {"color", "#ff0000"}});
        QVERIFY(timeline.setCaptionTrackStyle(1, style));
        QCOMPARE(timeline.state().captionStyleFor(*timeline.state().captionAt(10)).size, 9.0);
        // A caption's own style wins over its track's.
        const int own = timeline.newCaptionStyle("Small", {{"size", 2}});
        QVERIFY(timeline.setCaptionsStyle({timeline.state().captionAt(10)->id}, own));
        QCOMPARE(timeline.state().captionStyleFor(*timeline.state().captionAt(10)).size, 2.0);
        // Everything survives a save, and old files read as one Subtitle track.
        const TimelineState back = TimelineState::fromJson(timeline.state().toJson());
        QCOMPARE(back.captionTracks, timeline.state().captionTracks);
        QCOMPARE(back.captionStyles, timeline.state().captionStyles);
        QCOMPARE(back.captions, timeline.state().captions);
        QCOMPARE(back.activeCaptionTrack, 1);
        QJsonObject old = timeline.state().toJson();
        old.remove("captionTracks");
        old.remove("captionStyles");
        old.remove("activeCaptionTrack");
        QJsonArray list;
        for (const QJsonValue c : old.value("captions").toArray()) {
            QJsonObject o = c.toObject();
            o.remove("track");
            o.remove("style");
            list.append(o);
        }
        old["captions"] = list;
        const TimelineState legacy = TimelineState::fromJson(old);
        QCOMPARE(legacy.captionTracks.size(), 1);
        QCOMPARE(legacy.captions.size(), 2);
        QVERIFY(legacy.captionAt(10));
        // Burned in with the style: red text at the top.
        const CaptionStyle red = timeline.state().findCaptionStyle(style) ? *timeline.state().findCaptionStyle(style) : CaptionStyle();
        const QImage image = Compositor::captionImage("Hello", QSize(640, 360), red);
        bool topRed = false, bottomAny = false;
        for (int y = 0; y < 180 && !topRed; ++y)
            for (int x = 0; x < 640; ++x)
                if (image.pixelColor(x, y).red() > 200 && image.pixelColor(x, y).green() < 60) { topRed = true; break; }
        for (int y = 200; y < 360; ++y)
            for (int x = 0; x < 640; ++x)
                bottomAny |= image.pixelColor(x, y).alpha() > 0;
        QVERIFY(topRed && !bottomAny);
        // Upgrade to a graphic: a title over the caption's time, the caption gone.
        const int captionId = timeline.state().captionAt(10)->id;
        timeline.setCaptionsStyle({captionId}, 0);
        const QVariantList made = timeline.upgradeCaptionsToGraphics({captionId});
        QCOMPARE(made.size(), 1);
        const Clip *title = timeline.state().find(made.first().toInt());
        QVERIFY(title && title->kind == "title" && title->start == 0 && title->duration == 30);
        QCOMPARE(title->effect("text")->strings.value("color").toString(), QString("#ff0000"));
        QVERIFY(title->effect("text")->param("y", 0) < 0);
        QVERIFY(!timeline.state().captionAt(10));
        // Next/previous track wraps; deleting a track takes its captions.
        QVERIFY(timeline.activateCaptionTrack(1));
        QCOMPARE(timeline.activeCaptionTrack(), 0);
        QVERIFY(timeline.removeCaptionTrack(1));
        QCOMPARE(timeline.state().captions.size(), 1);
        QVERIFY(timeline.deleteCaptionStyle(style));
        QVERIFY(timeline.state().captionStyles.size() == 1);
    }

    void graphicsTemplateExportInstall()
    {
        QTemporaryDir data;
        Timeline timeline;
        PresetLibrary library(&timeline, data.path());
        const int id = timeline.addTitle(0, "Exported", 60);
        const int text = timeline.clip(id).value("effects").toList().first().toMap().value("index").toInt();
        timeline.setAnimated(id, text, "opacity", true, 0);
        timeline.setParam(id, text, "opacity", 0, 30);
        timeline.state(); // keys at 0 and 30 frames
        QVERIFY(timeline.setKeyHandles(id, text, "opacity", 0, 0, 0.3, 3, 0.5));
        const QString file = data.filePath("lower.pgt");
        QVERIFY(library.exportTemplate(file, id));
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject json = QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(json.value("keySeconds").toBool(), true);
        QVERIFY(json.value("fonts").toArray().contains(QJsonValue("Noto Sans")));
        const int before = library.templates().size();
        const QString installed = library.installTemplate(file);
        QVERIFY(!installed.isEmpty());
        QCOMPARE(library.templates().size(), before + 1);
        QVERIFY(library.installTemplate(data.filePath("nothing.mogrt")).isEmpty());
        // Inserted at another frame rate, keys land at the same seconds with the same handles.
        timeline.setSequenceFormat(1920, 1080, 60, 1);
        const int placed = library.insertTemplate(installed, 0);
        QVERIFY(placed);
        const Effect *layer = timeline.state().find(placed)->effect("text");
        QVERIFY(layer);
        const Param &opacity = layer->params["opacity"];
        QCOMPARE(opacity.keys.size(), 2);
        QVERIFY(std::abs(opacity.keys[1].time - 60) < 1e-6);
        QVERIFY(std::abs(opacity.keys[0].outSpeed - 1.5) < 1e-6);
    }

    void responsiveDesignPosition()
    {
        Timeline timeline;
        const int id = timeline.addTitle(0, "Pinned", 60);
        QVERIFY(timeline.addLayer(id, "shape"));
        const auto indexOf = [&](const QString &type) {
            const auto &list = timeline.state().find(id)->effects;
            for (int i = 0; i < list.size(); ++i)
                if (list[i].type == type)
                    return i;
            return -1;
        };
        const int text = indexOf("text"), shape = indexOf("shape");
        const auto shown = [&](int index) {
            const QVector<Effect> pinned = Compositor::pinLayers(timeline.state().find(id)->effects, 0, QSizeF(1920, 1080));
            return Compositor::layerFrameRect(pinned[index], 0);
        };
        // The shape as a box behind the text, pinned by every edge.
        const QRectF before = shown(shape);
        const QRectF textBefore = shown(text);
        QVERIFY(timeline.pinLayer(id, shape, text, "ltrb", 0));
        QVERIFY(!timeline.pinLayer(id, text, shape, "l", 0)); // no loops
        QCOMPARE(shown(shape), before);
        timeline.setString(id, text, "text", timeline.state().find(id)->effects[text].strings.value("text").toString() + " and much more text");
        const QRectF textAfter = shown(text);
        QVERIFY(textAfter.width() > textBefore.width() + 50);
        const QRectF after = shown(shape);
        QVERIFY(std::abs(after.width() - (before.width() + textAfter.width() - textBefore.width())) < 1);
        QVERIFY(std::abs(after.left() - before.left() - (textAfter.left() - textBefore.left())) < 1);
        // The renderer and the monitor's layer list see the same box.
        const QVariantMap listed = timeline.graphicLayers(id, 0).at(1).toMap();
        QCOMPARE(listed.value("index").toInt(), shape);
        QVERIFY(std::abs(listed.value("w").toDouble() - after.width()) < 1);
        // Re-pinning keeps it where it shows.
        QVERIFY(timeline.pinLayer(id, shape, -2, "", 0));
        QVERIFY(std::abs(shown(shape).width() - after.width()) < 1);
        QVERIFY(!timeline.state().find(id)->effects[shape].strings.contains("pinTo"));
        // Pinned to the frame's right edge, it keeps its margin when the frame widens.
        QVERIFY(timeline.pinLayer(id, text, -1, "r", 0));
        const double margin = 960 - shown(text).right();
        timeline.setSequenceFormat(2400, 1080, 30, 1);
        const QVector<Effect> wide = Compositor::pinLayers(timeline.state().find(id)->effects, 0, QSizeF(2400, 1080));
        QVERIFY(std::abs(1200 - Compositor::layerFrameRect(wide[text], 0).right() - margin) < 1e-6);
        // Undo takes the pin away again.
        timeline.undo();
        timeline.undo();
        QVERIFY(timeline.state().find(id)->effects[text].strings.value("pinTo").toString().isEmpty());
    }

    void graphicsTextStyles()
    {
        Timeline timeline;
        const int a = timeline.addTitle(0, "First", 60);
        const int b = timeline.addTitle(100, "Second", 60);
        const auto textOf = [&](int id) {
            const auto &list = timeline.state().find(id)->effects;
            for (int i = 0; i < list.size(); ++i)
                if (list[i].type == "text")
                    return i;
            return -1;
        };
        const int ta = textOf(a), tb = textOf(b);
        timeline.setString(a, ta, "color", "#ff0000");
        timeline.setParam(a, ta, "size", 120, 0);
        timeline.setParam(a, ta, "x", 300, 0);
        const int style = timeline.createTextStyle(a, ta, "Red Title");
        QVERIFY(style > 0);
        QCOMPARE(timeline.textStyles().size(), 1);
        QVERIFY(timeline.textStyleMatches(a, ta));
        // Applying it to another graphic's text gives the look, not the place or words.
        QVERIFY(timeline.setLayerTextStyle(b, {tb}, style));
        const Effect *eb = &timeline.state().find(b)->effects[tb];
        QCOMPARE(eb->strings.value("color").toString(), QString("#ff0000"));
        QCOMPARE(eb->param("size", 0), 120.0);
        QCOMPARE(eb->param("x", 0), 0.0);
        QCOMPARE(eb->strings.value("text").toString(), QString("Second"));
        QCOMPARE(timeline.textStyles().first().toMap().value("uses").toInt(), 2);
        // An edit unlinks the look until it's pushed or synced.
        timeline.setString(a, ta, "font", "Noto Serif");
        QVERIFY(!timeline.textStyleMatches(a, ta));
        QVERIFY(timeline.pushTextStyle(a, ta));
        QVERIFY(timeline.textStyleMatches(a, ta));
        QCOMPARE(timeline.state().find(b)->effects[tb].strings.value("font").toString(), QString("Noto Serif"));
        timeline.setParam(b, tb, "size", 40, 100);
        QVERIFY(!timeline.textStyleMatches(b, tb));
        QVERIFY(timeline.syncTextStyle(b, tb));
        QCOMPARE(timeline.state().find(b)->effects[tb].param("size", 0), 120.0);
        // Styles save with the sequence.
        const TimelineState loaded = TimelineState::fromJson(timeline.state().toJson());
        QCOMPARE(loaded.textStyles.size(), 1);
        QCOMPARE(loaded.textStyles.first().name, QString("Red Title"));
        // Deleting the style leaves the layers as they look, unlinked.
        QVERIFY(timeline.deleteTextStyle(style));
        QVERIFY(timeline.textStyles().isEmpty());
        QVERIFY(!timeline.state().find(b)->effects[tb].strings.contains("styleId"));
        QCOMPARE(timeline.state().find(b)->effects[tb].strings.value("font").toString(), QString("Noto Serif"));
    }

    void effectPresetTypes()
    {
        QTemporaryDir data;
        Timeline timeline;
        PresetLibrary library(&timeline, data.path());
        // A 60-frame clip with blur keys at 10 and 50, with a dragged handle.
        const int source = timeline.addTitle(0, "Source", 60);
        QVERIFY(timeline.addEffect({source}, "blur"));
        const int blur = timeline.clip(source).value("effects").toList().last().toMap().value("index").toInt();
        timeline.setAnimated(source, blur, "blurriness", true, 10);
        timeline.setParam(source, blur, "blurriness", 80, 50);
        QVERIFY(timeline.setKeyHandles(source, blur, "blurriness", 10, 0, 0.3, 2, 0.4));
        QCOMPARE(timeline.keySpan(source), 60.0);
        const auto keysOn = [&](const QString &type) {
            const QString name = "Blur " + type;
            library.savePreset(name, source, {blur}, type, "a test");
            const QVariantMap preset = [&] {
                for (const QVariant &p : library.presets())
                    if (p.toMap().value("name") == name)
                        return p.toMap();
                return QVariantMap();
            }();
            if (preset.value("type") != type || preset.value("description") != "a test")
                return QList<Keyframe>();
            // Applied to a clip twice as long.
            const int target = timeline.addTitle(1000, "Target", 120);
            library.applyPreset(preset.value("path").toString(), {target});
            const Effect *fx = timeline.state().find(target)->effect("blur");
            return fx ? fx->params["blurriness"].keys : QList<Keyframe>();
        };
        const QList<Keyframe> scaled = keysOn("scale");
        QCOMPARE(scaled.size(), 2);
        QCOMPARE(scaled[0].time, 20.0);
        QCOMPARE(scaled[1].time, 100.0);
        QVERIFY(std::abs(scaled[0].outSpeed - 1.0) < 1e-9); // half as steep over twice the time
        const QList<Keyframe> fromIn = keysOn("in");
        QCOMPARE(fromIn.size(), 2);
        QCOMPARE(fromIn[0].time, 10.0);
        QCOMPARE(fromIn[1].time, 50.0);
        QVERIFY(std::abs(fromIn[0].outSpeed - 2.0) < 1e-9);
        const QList<Keyframe> fromOut = keysOn("out");
        QCOMPARE(fromOut.size(), 2);
        QCOMPARE(fromOut[0].time, 70.0);
        QCOMPARE(fromOut[1].time, 110.0);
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
