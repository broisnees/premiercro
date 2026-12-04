// Clip > Edit in Compositor: a live link to an external compositor.

#include "clipops.h"

#include "compositor.h"
#include "ffmpeg.h"
#include "mediainfo.h"
#include "mediapool.h"
#include "timeline.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>
#include <QUrl>

#include <cmath>

namespace {

const char *kLinkKey = "compositorLink";

QJsonObject readLink(const QString &dir)
{
    QFile file(QDir(dir).filePath("link.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

QPair<qint64, qint64> stamp(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists() || info.size() <= 0)
        return {-1, -1};
    return {info.size(), info.lastModified().toMSecsSinceEpoch()};
}

}

bool ClipOps::sendToCompositor(int id, const QString &folder, const QString &command)
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (!clip || !clip->video || clip->kind != "media" || clip->sourceUs < 0 || !state.editable(clip->track)) {
        emit message(tr("Select a video clip to edit in a compositor."));
        return false;
    }
    // Already linked: open its comp again.
    const QString linked = clip->item.value(kLinkKey).toString();
    if (!linked.isEmpty() && QFileInfo::exists(QDir(linked).filePath("link.json"))) {
        const QJsonObject link = readLink(linked);
        armCompositorLink({linked, link.value("original").toString(), qint64(link.value("offsetUs").toDouble()), {-1, -1}, stamp(QDir(linked).filePath("render.mov"))});
        launchCompositor(linked, command);
        return true;
    }
    const MediaInfo *media = m_pool->info(clip->path);
    if (!media || !media->valid || !media->hasVideo)
        return false;
    // A second of handles each side, inside the file.
    const qint64 handle = 1'000'000;
    const qint64 firstUs = qMax<qint64>(0, state.framesToUs(clip->in) - handle);
    const qint64 lastUs = qMin(media->durationUs, state.framesToUs(clip->in + qint64(std::ceil(clip->duration * clip->speed))) + handle);
    if (lastUs <= firstUs)
        return false;
    QString dir = QDir(folder).filePath(QFileInfo(clip->path).completeBaseName() + tr(" Comp"));
    for (int i = 2; QFileInfo::exists(dir); ++i)
        dir = QDir(folder).filePath(QString("%1 %2").arg(QFileInfo(clip->path).completeBaseName() + tr(" Comp")).arg(i));
    if (!QDir().mkpath(dir)) {
        emit message(tr("Couldn't make a folder in %1.").arg(folder));
        return false;
    }
    const QString source = QDir(dir).filePath("source.mov");
    // At the sequence's rate, so comp frames are sequence frames.
    QStringList args{"-hide_banner", "-loglevel", "error", "-y", "-ss", QString::number(firstUs / 1e6, 'f', 6), "-i", clip->path,
                     "-t", QString::number((lastUs - firstUs) / 1e6, 'f', 6), "-map", "0:v:0", "-an",
                     "-r", QString("%1/%2").arg(state.fpsNum).arg(state.fpsDen)};
    args += ff::proresArguments("hq", "yuv422p10le");
    args.append(source);
    const QString original = clip->path;
    const int width = media->width, height = media->height;
    const qint64 frames = state.usToFrames(lastUs - firstUs);
    const QString rate = QString("%1/%2").arg(state.fpsNum).arg(state.fpsDen);
    enqueue(tr("Edit in Compositor"), {"ffmpeg", args, source, [=, this](bool ok, const QString &, const QByteArray &log) {
        if (!ok) {
            emit message(tr("Couldn't render %1 for the compositor: %2").arg(QFileInfo(original).fileName(), QString::fromUtf8(log).trimmed().left(200)));
            return;
        }
        const QJsonObject link{{"source", "source.mov"}, {"output", "render.mov"}, {"original", original}, {"offsetUs", double(firstUs)},
                               {"fps", rate}, {"frames", double(frames)}, {"width", width}, {"height", height}};
        QFile file(QDir(dir).filePath("link.json"));
        if (file.open(QIODevice::WriteOnly))
            file.write(QJsonDocument(link).toJson());
        file.close();
        m_timeline->editWith(tr("Edit in Compositor"), [&](TimelineState &next) {
            if (Clip *c = next.find(id); c && c->path == original)
                c->item.insert(kLinkKey, dir);
        });
        armCompositorLink({dir, original, firstUs, {-1, -1}, {-1, -1}});
        launchCompositor(dir, command);
    }});
    return true;
}

void ClipOps::launchCompositor(const QString &dir, const QString &command)
{
    const QJsonObject link = readLink(dir);
    const QHash<QString, QString> fill{{"{source}", QDir(dir).filePath("source.mov")}, {"{output}", QDir(dir).filePath("render.mov")},
                                       {"{dir}", dir}, {"{link}", QDir(dir).filePath("link.json")},
                                       {"{fps}", link.value("fps").toString()}, {"{frames}", QString::number(qint64(link.value("frames").toDouble()))},
                                       {"{width}", QString::number(link.value("width").toInt())}, {"{height}", QString::number(link.value("height").toInt())}};
    QStringList args = QProcess::splitCommand(command.trimmed());
    for (QString &arg : args)
        for (auto it = fill.constBegin(); it != fill.constEnd(); ++it)
            arg.replace(it.key(), it.value());
    bool started = false;
    if (!args.isEmpty()) {
        const QString program = args.takeFirst();
        started = QProcess::startDetached(program, args, dir);
        if (!started)
            emit message(tr("Couldn't start %1. Check Preferences > Media > Compositor.").arg(program));
    }
    if (!started)
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    emit message(tr("Render the comp to %1 (%2 frames at %3 fps); the clip updates each time it's written.")
                     .arg(QDir(dir).filePath("render.mov"), QString::number(qint64(link.value("frames").toDouble())), link.value("fps").toString()));
}

void ClipOps::armCompositorLink(const CompositorLink &link)
{
    if (!m_linkWatcher) {
        m_linkWatcher = new QFileSystemWatcher(this);
        m_linkTimer = new QTimer(this);
        m_linkTimer->setSingleShot(true);
        m_linkTimer->setInterval(700);
        // Nothing polls: a change in a link folder starts the timer, which
        // runs again only while a render is still being written.
        connect(m_linkWatcher, &QFileSystemWatcher::directoryChanged, m_linkTimer, qOverload<>(&QTimer::start));
        connect(m_linkWatcher, &QFileSystemWatcher::fileChanged, m_linkTimer, qOverload<>(&QTimer::start));
        connect(m_linkTimer, &QTimer::timeout, this, &ClipOps::checkCompositorLinks);
    }
    const QString render = QDir(link.dir).filePath("render.mov");
    const bool known = m_links.contains(render);
    CompositorLink &entry = m_links[render];
    if (!known)
        entry = link;
    if (!m_linkWatcher->directories().contains(link.dir))
        m_linkWatcher->addPath(link.dir);
    if (QFileInfo::exists(render) && !m_linkWatcher->files().contains(render))
        m_linkWatcher->addPath(render);
    m_linkTimer->start(); // a render made while nothing watched counts too
}

int ClipOps::watchCompositorLinks()
{
    QSet<QString> dirs;
    auto collect = [&](const TimelineState &state) {
        for (const Clip &clip : state.clips)
            if (const QString dir = clip.item.value(kLinkKey).toString(); !dir.isEmpty())
                dirs.insert(dir);
    };
    collect(m_timeline->state());
    for (const SequenceEntry &entry : m_timeline->library())
        collect(entry.state);
    for (const QString &dir : std::as_const(dirs)) {
        const QJsonObject link = readLink(dir);
        if (link.isEmpty())
            continue;
        const QString render = QDir(dir).filePath("render.mov");
        // A render already played (the clip uses it) isn't news.
        const bool playing = m_pool->info(render) != nullptr;
        armCompositorLink({dir, link.value("original").toString(), qint64(link.value("offsetUs").toDouble()), {-1, -1},
                           playing ? stamp(render) : QPair<qint64, qint64>{-1, -1}});
    }
    return int(m_links.size());
}

void ClipOps::checkCompositorLinks()
{
    bool settling = false;
    for (auto it = m_links.begin(); it != m_links.end(); ++it) {
        const QString &render = it.key();
        CompositorLink &link = it.value();
        if (QFileInfo::exists(render) && !m_linkWatcher->files().contains(render))
            m_linkWatcher->addPath(render);
        const QPair<qint64, qint64> now = stamp(render);
        if (now.first < 0 || now == link.applied)
            continue;
        if (now != link.seen) {
            // Still being written: look again once it stops changing.
            link.seen = now;
            settling = true;
            continue;
        }
        Compositor::fileChanged(render);
        const MediaInfo *made = m_pool->info(render) ? (m_pool->reprobe(render), m_pool->info(render)) : nullptr;
        if (!made && m_pool->addNow(render, m_pool->binOf(link.original)))
            made = m_pool->info(render);
        if (!made || !made->valid || !made->hasVideo) {
            // Half-written or not a movie yet; the next write tries again.
            continue;
        }
        link.applied = now;
        QVariantMap rendered = m_pool->viewState("renderedFrom").toMap();
        rendered.insert(render, QVariantMap{{"path", link.original}, {"offsetUs", link.offsetUs}});
        m_pool->setViewState("renderedFrom", rendered);
        const bool switched = m_timeline->editWith(tr("Compositor Render"), [&](TimelineState &next) {
            for (Clip &c : next.clips)
                if (c.item.value(kLinkKey).toString() == link.dir && c.path == link.original) {
                    c.path = render;
                    c.name = made->name;
                    c.in = qMax<qint64>(0, c.in - next.usToFrames(link.offsetUs));
                    c.sourceUs = made->durationUs;
                }
        });
        if (!switched)
            m_timeline->touch();
        emit message(tr("Updated from the compositor: %1").arg(QDir(link.dir).dirName()));
    }
    if (settling)
        m_linkTimer->start();
}
