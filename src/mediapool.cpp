#include "mediapool.h"

#include "compositor.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QPointer>
#include <QThreadPool>
#include <QUrl>
#include <cmath>

MediaPool::MediaPool(QObject *parent)
    : QAbstractListModel(parent)
{
}

int MediaPool::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_items.size();
}

QHash<int, QByteArray> MediaPool::roleNames() const
{
    return {{PathRole, "path"},         {NameRole, "name"},       {DurationUsRole, "durationUs"},
            {DurationTextRole, "durationText"}, {HasVideoRole, "hasVideo"}, {HasAudioRole, "hasAudio"},
            {StillRole, "isStill"},     {WidthRole, "mediaWidth"}, {HeightRole, "mediaHeight"},
            {FpsRole, "fps"},           {SummaryRole, "summary"}, {OfflineRole, "offline"},
            {InUsRole, "inUs"},         {OutUsRole, "outUs"},     {CodecRole, "codec"},
            {VideoInfoRole, "videoInfo"}, {AudioInfoRole, "audioInfo"}, {BinRole, "bin"}, {LabelRole, "label"}};
}

QVariant MediaPool::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Item &item = m_items[index.row()];
    const MediaInfo &info = item.info;
    switch (role) {
    case PathRole: return info.path;
    case NameRole: return info.name;
    case DurationUsRole: return info.durationUs;
    case DurationTextRole: return info.isStill ? QString() : formatDuration(info.durationUs, info.fps());
    case HasVideoRole: return info.hasVideo;
    case HasAudioRole: return info.hasAudio;
    case StillRole: return info.isStill;
    case WidthRole: return info.width;
    case HeightRole: return info.height;
    case FpsRole: return info.fps();
    case SummaryRole: return info.valid ? info.summary() : info.error;
    case OfflineRole: return !info.valid || m_forcedOffline.contains(info.path);
    case InUsRole: return item.inUs;
    case OutUsRole: return item.outUs;
    case CodecRole: return QStringList{info.videoCodec, info.audioCodec}.filter(QRegularExpression(".")).join(" / ");
    case VideoInfoRole:
        return info.hasVideo ? QString("%1 x %2%3").arg(info.width).arg(info.height)
                                   .arg(info.isStill ? QString() : QString(" (%1)").arg(info.videoCodec))
                             : QString();
    case AudioInfoRole:
        return info.hasAudio ? tr("%1 Hz - %2").arg(info.sampleRate)
                                   .arg(info.channels == 1 ? tr("Mono") : info.channels == 2 ? tr("Stereo") : tr("%1 channels").arg(info.channels))
                             : QString();
    case BinRole: return m_binOf.value(info.path, 0);
    case LabelRole: return m_labelOf.value(info.path, -1);
    }
    return {};
}

QString MediaPool::formatDuration(qint64 us, double fps)
{
    if (us < 0)
        return {};
    const qint64 nominal = qMax<qint64>(1, std::llround(fps > 0 ? fps : 30));
    const qint64 frames = us * nominal / 1'000'000;
    const qint64 seconds = frames / nominal;
    return QString("%1:%2:%3:%4")
        .arg(seconds / 3600, 2, 10, QChar('0'))
        .arg(seconds / 60 % 60, 2, 10, QChar('0'))
        .arg(seconds % 60, 2, 10, QChar('0'))
        .arg(frames % nominal, 2, 10, QChar('0'));
}

int MediaPool::rowOf(const QString &path) const
{
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].info.path == path)
            return i;
    return -1;
}

const MediaInfo *MediaPool::info(const QString &path) const
{
    const int row = rowOf(path);
    return row < 0 ? nullptr : &m_items[row].info;
}

QStringList MediaPool::paths() const
{
    QStringList list;
    for (const Item &item : m_items)
        list.append(item.info.path);
    return list;
}

QHash<QString, QPair<qint64, qint64>> MediaPool::marks() const
{
    QHash<QString, QPair<qint64, qint64>> result;
    for (const Item &item : m_items)
        if (item.inUs >= 0 || item.outUs >= 0)
            result.insert(item.info.path, {item.inUs, item.outUs});
    return result;
}

void MediaPool::add(const MediaInfo &info)
{
    const int row = rowOf(info.path);
    if (row >= 0) {
        m_items[row].info = info;
        emit dataChanged(index(row), index(row));
        bump();
        return;
    }
    beginInsertRows({}, m_items.size(), m_items.size());
    m_items.append(Item{info});
    endInsertRows();
    emit countChanged();
    bump();
}

void MediaPool::load(const QStringList &paths, const QHash<QString, QPair<qint64, qint64>> &marks)
{
    clear();
    for (const QString &path : paths) {
        add(MediaInfo::probe(path));
        const auto mark = marks.value(path, {-1, -1});
        m_items.last().inUs = mark.first;
        m_items.last().outUs = mark.second;
    }
}

void MediaPool::clear()
{
    beginResetModel();
    m_items.clear();
    m_subclips.clear();
    m_forcedOffline.clear();
    publishOffline();
    for (auto it = m_interpreted.begin(); it != m_interpreted.end(); ++it)
        MediaInfo::setInterpretedRate(it.key(), 0, 1);
    m_interpreted.clear();
    m_bins.clear();
    m_binOf.clear();
    m_labelOf.clear();
    endResetModel();
    emit countChanged();
    emit organizationChanged();
    bump();
}

void MediaPool::collectFolder(const QString &folder, int bin, QStringList *files, int depth)
{
    // Only what could be media; the probe has the final word.
    static const QStringList kinds{"*.mp4", "*.mov", "*.mkv", "*.webm", "*.avi", "*.mxf", "*.m4v", "*.mts", "*.m2ts",
                                   "*.mpg", "*.mpeg", "*.wmv", "*.flv", "*.3gp", "*.wav", "*.mp3", "*.aac", "*.m4a",
                                   "*.flac", "*.ogg", "*.opus", "*.aif", "*.aiff", "*.png", "*.jpg", "*.jpeg", "*.tif",
                                   "*.tiff", "*.bmp", "*.gif", "*.webp", "*.exr", "*.dpx"};
    QDir dir(folder);
    QStringList patterns = kinds;
    for (const QString &kind : kinds)
        patterns.append(kind.toUpper());
    for (const QString &name : dir.entryList(patterns, QDir::Files | QDir::Readable, QDir::Name)) {
        const QString path = dir.absoluteFilePath(name);
        if (rowOf(path) >= 0 || m_inFlight.contains(path))
            continue;
        files->append(path);
        if (bin)
            m_arrivingBin.insert(path, bin);
    }
    if (depth >= 8)
        return;
    for (const QString &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable, QDir::Name)) {
        if (name.startsWith('.'))
            continue;
        const int sub = newBin(name, bin);
        collectFolder(dir.absoluteFilePath(name), sub, files, depth + 1);
    }
}

void MediaPool::importFiles(const QVariantList &pathsOrUrls, int bin)
{
    QStringList paths;
    for (const QVariant &value : pathsOrUrls) {
        const QString text = value.toString();
        const QUrl url = value.toUrl();
        QString path = url.isLocalFile() ? url.toLocalFile() : text.startsWith("file:") ? QUrl(text).toLocalFile() : text;
        path = QFileInfo(path).absoluteFilePath();
        if (path.isEmpty() || rowOf(path) >= 0 || m_inFlight.contains(path))
            continue;
        if (QFileInfo(path).isDir()) {
            if (!m_importFolders) {
                emit message(tr("%1 is a folder; import the files inside it, or turn on folder import in Preferences.")
                                 .arg(QFileInfo(path).fileName()));
                continue;
            }
            const int folderBin = newBin(QFileInfo(path).fileName(), bin);
            QStringList found;
            collectFolder(path, folderBin, &found, 0);
            if (found.isEmpty())
                emit message(tr("%1 has no media files.").arg(QFileInfo(path).fileName()));
            paths += found;
            continue;
        }
        if (bin)
            m_arrivingBin.insert(path, bin);
        paths.append(path);
    }
    for (const QString &path : paths) {
        m_inFlight.insert(path);
        ++m_pending;
        QPointer<MediaPool> self(this);
        QThreadPool::globalInstance()->start([self, path] {
            const MediaInfo info = MediaInfo::probe(path);
            if (!self)
                return;
            QMetaObject::invokeMethod(self, [self, info] {
                if (!self)
                    return;
                self->m_inFlight.remove(info.path);
                --self->m_pending;
                emit self->pendingChanged();
                if (!info.valid) {
                    self->m_arrivingBin.remove(info.path);
                    emit self->message(info.error);
                    return;
                }
                self->add(info);
                if (const int target = self->m_arrivingBin.take(info.path))
                    self->moveToBin({info.path}, target);
                emit self->edited();
                emit self->imported({info.path});
            }, Qt::QueuedConnection);
        });
    }
    if (!paths.isEmpty())
        emit pendingChanged();
}
