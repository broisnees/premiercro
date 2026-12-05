#include "mediapool.h"

#include <QJSValue>

#include "colorlut.h"
#include "imageedit.h"
#include "compositor.h"
#include "facefind.h"
#include "imageseq.h"
#include "psd.h"
#include "rawsdk.h"
#include "videodecoder.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QMetaMethod>
#include <QRegularExpression>
#include <QPointer>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentMap>
#include <QUrl>
#include <QSet>
#include <algorithm>
#include <cmath>

MediaPool::MediaPool(QObject *parent)
    : QAbstractListModel(parent)
{
    connect(this, &QAbstractItemModel::rowsInserted, this, &MediaPool::updateOffline);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &MediaPool::updateOffline);
    connect(this, &QAbstractItemModel::modelReset, this, &MediaPool::updateOffline);
    connect(this, &QAbstractItemModel::dataChanged, this, &MediaPool::updateOffline);
}

void MediaPool::updateOffline()
{
    QSet<QString> now;
    for (const Item &item : m_items)
        if (!item.info.valid || m_forcedOffline.contains(item.info.path))
            now.insert(item.info.path);
    if (now == m_offlineSet)
        return;
    m_offlineSet = std::move(now);
    ++m_offlineRevision;
    emit offlineChanged();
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
        // Non-square pixels read as Premiere shows them: stored size, then aspect.
        return info.hasVideo ? (std::abs(info.pixelAspect - 1.0) > 0.001 && info.codedWidth > 0
                                    ? QString("%1 x %2 (%3)").arg(info.codedWidth).arg(info.height).arg(info.pixelAspect, 0, 'f', 4)
                                    : QString("%1 x %2").arg(info.width).arg(info.height))
                                   + (info.isStill ? QString() : QString(" (%1)").arg(info.videoCodec))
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
    // Views and the renderers ask for files by path all the time: a found
    // row is remembered, and checked on use since rows move and relink.
    if (const auto it = m_rowCache.constFind(path); it != m_rowCache.cend() && *it < m_items.size()
                                                     && m_items[*it].info.path == path)
        return *it;
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].info.path == path) {
            m_rowCache.insert(path, i);
            return i;
        }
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
    // Opening a project probes every file. Side by side on the pool's
    // threads, and announced once at the end, that no longer costs one
    // probe after another on the GUI thread plus a rebuild of every view
    // that lists media for each file.
    const QList<MediaInfo> infos = QtConcurrent::blockingMapped<QList<MediaInfo>>(paths, &MediaInfo::probe);
    beginResetModel();
    for (int i = 0; i < infos.size(); ++i) {
        int row = rowOf(infos[i].path);
        if (row >= 0) {
            m_items[row].info = infos[i];
        } else {
            row = int(m_items.size());
            m_items.append(Item{infos[i]});
        }
        const auto mark = marks.value(paths[i], {-1, -1});
        m_items[row].inUs = mark.first;
        m_items[row].outUs = mark.second;
    }
    endResetModel();
    emit countChanged();
    bump();
}

void MediaPool::clear()
{
    beginResetModel();
    m_items.clear();
    m_rowCache.clear();
    m_subclips.clear();
    m_forcedOffline.clear();
    m_hidden.clear();
    for (auto it = m_colorOverrides.begin(); it != m_colorOverrides.end(); ++it)
        colorpipe::setLogOverride(it.key(), -1);
    m_colorOverrides.clear();
    for (auto it = m_inputLuts.begin(); it != m_inputLuts.end(); ++it)
        colorpipe::setInputLut(it.key(), {});
    m_inputLuts.clear();
    m_markers.clear();
    m_audioFormats.clear();
    m_masterSpeeds.clear();
    m_offlineFiles.clear();
    m_layered.clear();
    publishOffline();
    clearInterpretations();
    m_freeform.clear();
    m_freeformTileSize = 150;
    m_viewState = {};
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
                                   "*.tiff", "*.bmp", "*.gif", "*.webp", "*.exr", "*.dpx", "*.braw", "*.r3d"};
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

void MediaPool::importFiles(const QVariantList &pathsOrUrls, int bin, int sequence)
{
    const bool asSequence = sequence < 0 ? m_importSequence : sequence > 0;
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
            if (asSequence) {
                // Each numbered run goes into the bin its first still was headed for.
                for (const QString &item : imageseq::group(found)) {
                    if (!imageseq::isPattern(item) || rowOf(item) >= 0 || m_inFlight.contains(item))
                        continue;
                    const std::shared_ptr<const imageseq::Run> run = imageseq::scan(item);
                    const int target = m_arrivingBin.value(run->files.first());
                    for (const QString &file : run->files)
                        if (found.removeOne(file))
                            m_arrivingBin.remove(file);
                    found.append(item);
                    if (target)
                        m_arrivingBin.insert(item, target);
                }
            }
            paths += found;
            continue;
        }
        // Image Sequence: a numbered still brings in its whole run, once.
        if (asSequence)
            if (const QString pattern = imageseq::patternFor(path); !pattern.isEmpty()) {
                if (rowOf(pattern) >= 0 || m_inFlight.contains(pattern) || paths.contains(pattern))
                    continue;
                path = pattern;
            }
        // A PSD with layers asks how to come in (Import Layered File), when
        // there's a window to ask in; otherwise its flattened picture does.
        if (QFileInfo(path).suffix().compare("psd", Qt::CaseInsensitive) == 0
            && isSignalConnected(QMetaMethod::fromSignal(&MediaPool::layeredFileImport)) && psd::layerCount(path) > 1) {
            emit layeredFileImport(path, bin);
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

bool MediaPool::addNow(const QString &path, int bin)
{
    const MediaInfo info = MediaInfo::probe(path);
    if (!info.valid) {
        emit message(info.error);
        return false;
    }
    add(info);
    if (bin)
        moveToBin({info.path}, bin);
    emit edited();
    emit imported({info.path});
    return true;
}

void MediaPool::remove(const QString &path)
{
    const int row = rowOf(path);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    m_items.removeAt(row);
    endRemoveRows();
    m_binOf.remove(path);
    m_labelOf.remove(path);
    m_layered.remove(path);
    emit countChanged();
    emit edited();
    bump();
}

QVariantMap MediaPool::get(const QString &path) const
{
    const int row = rowOf(path);
    if (row < 0)
        return {};
    QVariantMap map;
    const auto roles = roleNames();
    for (auto it = roles.begin(); it != roles.end(); ++it)
        map.insert(QString::fromUtf8(it.value()), data(index(row), it.key()));
    map.insert("pixelAspect", m_items[row].info.pixelAspect);
    map.insert("channels", m_items[row].info.channels); // Modify > Audio Channels reads it
    return map;
}

QVariantMap MediaPool::probe(const QString &path)
{
    const MediaInfo info = MediaInfo::probe(path);
    return {{"path", info.path}, {"valid", info.valid}, {"error", info.error}, {"durationUs", double(info.durationUs)},
            {"hasVideo", info.hasVideo}, {"isStill", info.isStill}, {"mediaWidth", info.width}, {"mediaHeight", info.height},
            {"fps", info.fps()}, {"videoCodec", info.videoCodec}, {"pixelAspect", info.pixelAspect},
            {"fieldOrder", info.fieldOrder}, {"bitDepth", info.bitDepth}, {"hdr", info.hdr},
            {"hasAudio", info.hasAudio}, {"sampleRate", info.sampleRate}, {"channels", info.channels},
            {"audioCodec", info.audioCodec}};
}

QStringList MediaPool::offlinePaths() const
{
    QStringList list;
    for (const Item &item : m_items)
        if (!item.info.valid || m_forcedOffline.contains(item.info.path))
            list.append(item.info.path);
    return list;
}

void MediaPool::setGrowingRefresh(bool on, int seconds)
{
    if (!m_growTimer) {
        m_growTimer = new QTimer(this);
        connect(m_growTimer, &QTimer::timeout, this, &MediaPool::refreshGrowing);
    }
    m_growTimer->stop();
    if (!on)
        return;
    m_growTimer->setInterval(qBound(1, seconds, 3600) * 1000);
    m_growTimer->start();
}

int MediaPool::refreshGrowing()
{
    int grew = 0;
    for (int row = 0; row < m_items.size(); ++row) {
        const QString path = m_items[row].info.path;
        if (m_items[row].info.isStill || m_forcedOffline.contains(path))
            continue;
        const qint64 size = QFileInfo(path).size();
        const qint64 before = m_seenSize.value(path, -1);
        m_seenSize.insert(path, size);
        if (before < 0 || size == before)
            continue;
        const MediaInfo info = MediaInfo::probe(path);
        if (!info.valid || info.durationUs == m_items[row].info.durationUs)
            continue;
        m_items[row].info = info;
        emit dataChanged(index(row), index(row));
        emit grown(path, info.durationUs);
        ++grew;
    }
    if (grew)
        bump();
    return grew;
}

bool MediaPool::reprobe(const QString &path)
{
    const int row = rowOf(path);
    if (row < 0)
        return false;
    const MediaInfo info = MediaInfo::probe(path);
    if (!info.valid)
        return false;
    const qint64 before = m_items[row].info.durationUs;
    m_items[row].info = info;
    emit dataChanged(index(row), index(row));
    if (info.durationUs != before)
        emit grown(path, info.durationUs);
    bump();
    return true;
}

bool MediaPool::relink(const QString &from, const QString &toPath)
{
    const int row = rowOf(from);
    if (row < 0)
        return false;
    // An image sequence links to the run of whichever still is picked.
    QString to = toPath;
    if (imageseq::isPattern(from) && !imageseq::isPattern(to))
        if (const QString pattern = imageseq::patternFor(to); !pattern.isEmpty())
            to = pattern;
    const MediaInfo info = MediaInfo::probe(to);
    if (!info.valid)
        return false;
    m_items[row].info = info;
    m_offlineFiles.remove(from);
    if (m_forcedOffline.remove(from) || m_forcedOffline.remove(info.path))
        publishOffline();
    if (from != info.path) {
        if (m_binOf.contains(from))
            m_binOf.insert(info.path, m_binOf.take(from));
        if (m_labelOf.contains(from))
            m_labelOf.insert(info.path, m_labelOf.take(from));
    }
    emit dataChanged(index(row), index(row));
    emit edited();
    bump();
    return true;
}

void MediaPool::setMarks(const QString &path, qint64 inUs, qint64 outUs)
{
    const int row = rowOf(path);
    if (row < 0)
        return;
    Item &item = m_items[row];
    if (inUs >= 0 && outUs >= 0 && outUs <= inUs)
        outUs = -1;
    if (item.inUs == inUs && item.outUs == outUs)
        return;
    item.inUs = inUs;
    item.outUs = outUs;
    emit dataChanged(index(row), index(row), {InUsRole, OutUsRole});
    emit edited();
    bump();
}

void MediaPool::bump()
{
    ++m_revision;
    emit revisionChanged();
}

QVariantList MediaPool::items() const
{
    QVariantList list;
    for (const Item &item : m_items)
        list.append(get(item.info.path));
    return list;
}

QVariantList MediaPool::bins() const
{
    QVariantList list;
    for (const Bin &bin : m_bins)
        list.append(QVariantMap{{"id", bin.id}, {"name", bin.name}, {"parent", bin.parent}});
    return list;
}

QString MediaPool::binName(int id) const
{
    for (const Bin &bin : m_bins)
        if (bin.id == id)
            return bin.name;
    return {};
}

int MediaPool::binParent(int id) const
{
    for (const Bin &bin : m_bins)
        if (bin.id == id)
            return bin.parent;
    return 0;
}

bool MediaPool::isInside(int bin, int ancestor) const
{
    // Walks up; the guard stops a corrupt file with a cycle from hanging.
    for (int guard = 0; bin != 0 && guard < 1000; ++guard) {
        if (bin == ancestor)
            return true;
        bin = binParent(bin);
    }
    return ancestor == 0;
}

int MediaPool::newBin(const QString &name, int parent)
{
    int id = 1;
    for (const Bin &bin : m_bins)
        id = qMax(id, bin.id + 1);
    if (parent && binName(parent).isNull())
        parent = 0;
    // Premiere numbers new bins: Bin, Bin 01, Bin 02...
    QString unique = name.trimmed().isEmpty() ? tr("Bin") : name.trimmed();
    QSet<QString> taken;
    for (const Bin &bin : m_bins)
        if (bin.parent == parent)
            taken.insert(bin.name);
    for (int n = 1; taken.contains(unique); ++n)
        unique = QString("%1 %2").arg(name.trimmed().isEmpty() ? tr("Bin") : name.trimmed()).arg(n, 2, 10, QChar('0'));
    m_bins.append(Bin{id, unique, parent});
    emit organizationChanged();
    emit edited();
    bump();
    return id;
}

bool MediaPool::renameBin(int id, const QString &name)
{
    for (Bin &bin : m_bins)
        if (bin.id == id && !name.trimmed().isEmpty() && bin.name != name.trimmed()) {
            bin.name = name.trimmed();
            emit organizationChanged();
            emit edited();
            bump();
            return true;
        }
    return false;
}

bool MediaPool::deleteBin(int id)
{
    const int index = [&] {
        for (int i = 0; i < m_bins.size(); ++i)
            if (m_bins[i].id == id)
                return i;
        return -1;
    }();
    if (index < 0)
        return false;
    const int parent = m_bins[index].parent;
    for (Bin &bin : m_bins)
        if (bin.parent == id)
            bin.parent = parent;
    for (auto it = m_binOf.begin(); it != m_binOf.end(); ++it)
        if (it.value() == id)
            it.value() = parent;
    m_bins.removeAt(index);
    emit organizationChanged();
    emit edited();
    bump();
    return true;
}

bool MediaPool::moveToBin(const QStringList &keys, int bin)
{
    if (bin && binName(bin).isNull())
        return false;
    bool changed = false;
    for (const QString &key : keys) {
        if (key.startsWith("bin:")) {
            changed |= moveBin(key.mid(4).toInt(), bin);
            continue;
        }
        if (m_binOf.value(key, 0) == bin)
            continue;
        if (bin)
            m_binOf.insert(key, bin);
        else
            m_binOf.remove(key);
        if (const int row = rowOf(key); row >= 0)
            emit dataChanged(index(row), index(row), {BinRole});
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        bump();
    }
    return changed;
}

bool MediaPool::moveBin(int id, int parent)
{
    // A bin can't go inside itself or its own children.
    if (id == parent || (parent && isInside(parent, id)))
        return false;
    for (Bin &bin : m_bins)
        if (bin.id == id && bin.parent != parent) {
            bin.parent = parent;
            emit organizationChanged();
            emit edited();
            bump();
            return true;
        }
    return false;
}

void MediaPool::setLabel(const QStringList &keys, int label)
{
    bool changed = false;
    for (const QString &key : keys) {
        if (m_labelOf.value(key, -1) == label)
            continue;
        if (label < 0)
            m_labelOf.remove(key);
        else
            m_labelOf.insert(key, label);
        if (const int row = rowOf(key); row >= 0)
            emit dataChanged(index(row), index(row), {LabelRole});
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        bump();
    }
}

void MediaPool::setHidden(const QStringList &keys, bool hidden)
{
    bool changed = false;
    for (const QString &key : keys)
        changed |= hidden ? (m_hidden.contains(key) ? false : (m_hidden.insert(key), true)) : m_hidden.remove(key);
    if (changed) {
        emit organizationChanged();
        emit edited();
        bump();
    }
}

void MediaPool::setAudioFormat(const QStringList &paths, int format)
{
    format = std::clamp(format, -1, 4);
    bool changed = false;
    for (const QString &path : paths) {
        if (rowOf(path) < 0 || audioFormat(path) == format)
            continue;
        if (format < 0)
            m_audioFormats.remove(path);
        else
            m_audioFormats.insert(path, format);
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        bump();
    }
}

void MediaPool::setMasterSpeed(const QStringList &paths, double speed, bool reverse)
{
    speed = std::clamp(speed, 0.01, 100.0);
    bool changed = false;
    for (const QString &path : paths) {
        if (rowOf(path) < 0 || (std::abs(masterSpeed(path) - speed) < 1e-9 && masterReverse(path) == reverse))
            continue;
        if (std::abs(speed - 1) < 1e-9 && !reverse)
            m_masterSpeeds.remove(path);
        else
            m_masterSpeeds.insert(path, {speed, reverse});
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        bump();
    }
}

bool MediaPool::addMarker(const QString &path, qint64 us)
{
    if (path.isEmpty() || us < 0)
        return false;
    QVariantList &list = m_markers[path];
    for (const QVariant &v : std::as_const(list))
        if (v.toMap().value("us").toLongLong() == us)
            return false;
    list.append(QVariantMap{{"us", us}, {"name", QString()}, {"comment", QString()}, {"color", 0}});
    std::sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("us").toLongLong() < b.toMap().value("us").toLongLong();
    });
    ++m_markersRevision;
    emit markersChanged();
    emit edited();
    return true;
}

bool MediaPool::removeMarker(const QString &path, qint64 us)
{
    auto it = m_markers.find(path);
    if (it == m_markers.end())
        return false;
    const qsizetype before = it->size();
    it->removeIf([us](const QVariant &v) { return v.toMap().value("us").toLongLong() == us; });
    if (it->size() == before)
        return false;
    if (it->isEmpty())
        m_markers.erase(it);
    ++m_markersRevision;
    emit markersChanged();
    emit edited();
    return true;
}

bool MediaPool::clearMarkers(const QString &path)
{
    if (!m_markers.remove(path))
        return false;
    ++m_markersRevision;
    emit markersChanged();
    emit edited();
    return true;
}

void MediaPool::setInputLut(const QStringList &paths, const QString &lut)
{
    bool changed = false;
    for (const QString &path : paths) {
        if (rowOf(path) < 0 || m_inputLuts.value(path) == lut)
            continue;
        if (lut.isEmpty())
            m_inputLuts.remove(path);
        else
            m_inputLuts.insert(path, lut);
        colorpipe::setInputLut(path, lut);
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        emit sourceSettingsChanged();
        bump();
    }
}

void MediaPool::setColorOverride(const QStringList &paths, int transfer)
{
    bool changed = false;
    for (const QString &path : paths) {
        if (rowOf(path) < 0 || colorOverride(path) == transfer)
            continue;
        if (transfer < 0)
            m_colorOverrides.remove(path);
        else
            m_colorOverrides.insert(path, transfer);
        colorpipe::setLogOverride(path, transfer);
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        emit sourceSettingsChanged();
        bump();
    }
}

int MediaPool::detectedLog(const QString &path) const
{
    return colorpipe::logTransferFor(path);
}

QString MediaPool::logName(int transfer) const
{
    return transfer == 0 ? tr("Rec. 709") : colorpipe::logTransferName(transfer);
}

QVariantList MediaPool::subclips() const
{
    QVariantList list;
    for (const Subclip &sub : m_subclips)
        list.append(QVariantMap{{"key", QString("subclip://%1").arg(sub.id)}, {"id", sub.id}, {"name", sub.name},
                                {"path", sub.path}, {"inUs", sub.inUs}, {"outUs", sub.outUs}});
    return list;
}

QString MediaPool::makeSubclip(const QString &path, const QString &name, qint64 inUs, qint64 outUs, int bin)
{
    const int row = rowOf(path);
    if (row < 0)
        return {};
    const MediaInfo &info = m_items[row].info;
    inUs = std::max<qint64>(0, inUs);
    if (outUs <= inUs)
        outUs = info.durationUs > 0 ? info.durationUs : inUs + 5'000'000;
    int id = 1;
    for (const Subclip &sub : m_subclips)
        id = std::max(id, sub.id + 1);
    m_subclips.append({id, name.trimmed().isEmpty() ? info.name + tr(".Subclip") : name.trimmed(), path, inUs, outUs});
    const QString key = QString("subclip://%1").arg(id);
    if (bin)
        m_binOf.insert(key, bin);
    emit organizationChanged();
    emit edited();
    bump();
    return key;
}

bool MediaPool::removeSubclip(const QString &key)
{
    const int id = key.mid(QStringLiteral("subclip://").size()).toInt();
    const qsizetype before = m_subclips.size();
    m_subclips.removeIf([id](const Subclip &sub) { return sub.id == id; });
    if (m_subclips.size() == before)
        return false;
    m_binOf.remove(key);
    m_labelOf.remove(key);
    emit organizationChanged();
    emit edited();
    bump();
    return true;
}

bool MediaPool::setSubclipRange(const QString &key, qint64 inUs, qint64 outUs)
{
    const int id = key.mid(QStringLiteral("subclip://").size()).toInt();
    for (Subclip &sub : m_subclips) {
        if (sub.id != id)
            continue;
        const MediaInfo *media = info(sub.path);
        const qint64 length = media && media->durationUs > 0 ? media->durationUs : std::max(outUs, sub.outUs);
        inUs = std::clamp<qint64>(inUs, 0, std::max<qint64>(0, length - 1));
        outUs = std::clamp<qint64>(outUs, inUs + 1, length);
        if (inUs == sub.inUs && outUs == sub.outUs)
            return false;
        sub.inUs = inUs;
        sub.outUs = outUs;
        emit organizationChanged();
        emit edited();
        bump();
        return true;
    }
    return false;
}

bool MediaPool::renameSubclip(const QString &key, const QString &name)
{
    const int id = key.mid(QStringLiteral("subclip://").size()).toInt();
    for (Subclip &sub : m_subclips)
        if (sub.id == id && !name.trimmed().isEmpty()) {
            sub.name = name.trimmed();
            emit organizationChanged();
            emit edited();
            bump();
            return true;
        }
    return false;
}

void MediaPool::makeOffline(const QStringList &paths)
{
    for (const QString &path : paths)
        if (rowOf(path) >= 0)
            m_forcedOffline.insert(path);
    publishOffline();
    if (!m_items.isEmpty())
        emit dataChanged(index(0), index(m_items.size() - 1), {OfflineRole});
    emit organizationChanged();
    emit edited();
    bump();
}

void MediaPool::interpret(const QStringList &paths, int num, int den)
{
    for (const QString &path : paths) {
        const int row = rowOf(path);
        if (row < 0)
            continue;
        if (num > 0 && den > 0)
            m_interpreted.insert(path, {num, den});
        else
            m_interpreted.remove(path);
        MediaInfo::setInterpretedRate(path, num, den);
        add(MediaInfo::probe(path));
    }
    emit organizationChanged();
    emit edited();
    bump();
}

QVariantMap MediaPool::interpretation(const QString &path) const
{
    const int row = rowOf(path);
    if (row < 0)
        return {};
    const MediaInfo &info = m_items[row].info;
    const auto rate = m_interpreted.value(path, {0, 1});
    return {{"num", rate.first}, {"den", rate.second}, {"nativeNum", info.nativeFpsNum}, {"nativeDen", info.nativeFpsDen},
            {"pixelAspect", m_aspects.value(path, 0.0)}, {"nativePixelAspect", info.nativePixelAspect},
            {"fieldOrder", m_fieldOrders.value(path)}, {"nativeFieldOrder", info.nativeFieldOrder},
            {"alpha", m_alphaModes.value(path)}, {"hasAlpha", info.hasAlpha},
            {"hasVideo", info.hasVideo && !info.isStill}, {"isStill", info.isStill}};
}

void MediaPool::interpretFormat(const QStringList &paths, double pixelAspect, const QString &fieldOrder)
{
    for (const QString &path : paths) {
        if (rowOf(path) < 0)
            continue;
        if (pixelAspect > 0)
            m_aspects.insert(path, pixelAspect);
        else
            m_aspects.remove(path);
        if (fieldOrder.isEmpty())
            m_fieldOrders.remove(path);
        else
            m_fieldOrders.insert(path, fieldOrder);
        MediaInfo::setInterpretedAspect(path, pixelAspect);
        MediaInfo::setInterpretedFieldOrder(path, fieldOrder);
        add(MediaInfo::probe(path));
    }
    emit organizationChanged();
    emit edited();
    bump();
}

void MediaPool::interpretAlpha(const QStringList &paths, const QString &mode)
{
    for (const QString &path : paths) {
        if (rowOf(path) < 0)
            continue;
        if (mode == "ignore" || mode == "invert" || mode == "premultiplied")
            m_alphaModes.insert(path, mode);
        else
            m_alphaModes.remove(path);
        MediaInfo::setInterpretedAlpha(path, mode);
    }
    // Open decoders read the mode once; pictures decode again.
    emit sourceSettingsChanged();
    emit organizationChanged();
    emit edited();
    bump();
}

void MediaPool::clearInterpretations()
{
    for (auto it = m_interpreted.begin(); it != m_interpreted.end(); ++it)
        MediaInfo::setInterpretedRate(it.key(), 0, 1);
    m_interpreted.clear();
    for (auto it = m_aspects.begin(); it != m_aspects.end(); ++it)
        MediaInfo::setInterpretedAspect(it.key(), 0);
    m_aspects.clear();
    for (auto it = m_fieldOrders.begin(); it != m_fieldOrders.end(); ++it)
        MediaInfo::setInterpretedFieldOrder(it.key(), {});
    m_fieldOrders.clear();
    for (auto it = m_alphaModes.begin(); it != m_alphaModes.end(); ++it)
        MediaInfo::setInterpretedAlpha(it.key(), {});
    m_alphaModes.clear();
}

QVariantMap MediaPool::freeformPositions() const
{
    QVariantMap map;
    for (auto it = m_freeform.begin(); it != m_freeform.end(); ++it)
        map.insert(it.key(), QVariantMap{{"x", it->x()}, {"y", it->y()}});
    return map;
}

void MediaPool::setFreeformPositions(const QVariantMap &positions)
{
    bool changed = false;
    for (auto it = positions.begin(); it != positions.end(); ++it) {
        const QVariantMap p = it.value().toMap();
        // Tiles stay on the canvas: nothing left of or above its corner.
        const QPointF point(std::max(0.0, p.value("x").toDouble()), std::max(0.0, p.value("y").toDouble()));
        if (!std::isfinite(point.x()) || !std::isfinite(point.y()))
            continue;
        if (m_freeform.value(it.key(), QPointF(-1, -1)) != point) {
            m_freeform.insert(it.key(), point);
            changed = true;
        }
    }
    if (!changed)
        return;
    emit organizationChanged();
    emit edited();
    bump();
}

void MediaPool::clearFreeformPositions(const QStringList &keys)
{
    bool changed = false;
    for (const QString &key : keys)
        changed |= m_freeform.remove(key) > 0;
    if (!changed)
        return;
    emit organizationChanged();
    emit edited();
    bump();
}

void MediaPool::alignFreeformToGrid(const QStringList &keys, double cellW, double cellH)
{
    if (cellW <= 0 || cellH <= 0)
        return;
    // Top-left items claim their cells first; anything that would land on a
    // taken cell moves along the row to the next free one, so aligning never
    // stacks two tiles on top of each other.
    QStringList ordered;
    for (const QString &key : keys)
        if (m_freeform.contains(key))
            ordered.append(key);
    std::sort(ordered.begin(), ordered.end(), [this](const QString &a, const QString &b) {
        const QPointF pa = m_freeform.value(a), pb = m_freeform.value(b);
        return pa.y() != pb.y() ? pa.y() < pb.y() : pa.x() < pb.x();
    });
    QSet<QPair<int, int>> taken;
    QVariantMap next;
    for (const QString &key : ordered) {
        const QPointF p = m_freeform.value(key);
        int column = std::max(0, int(std::lround(p.x() / cellW)));
        const int row = std::max(0, int(std::lround(p.y() / cellH)));
        while (taken.contains({column, row}))
            ++column;
        taken.insert({column, row});
        next.insert(key, QVariantMap{{"x", column * cellW}, {"y", row * cellH}});
    }
    setFreeformPositions(next);
}

void MediaPool::resetFreeformToGrid(const QStringList &keys, int columns, double cellW, double cellH)
{
    columns = std::max(1, columns);
    QVariantMap next;
    for (int i = 0; i < keys.size(); ++i)
        next.insert(keys[i], QVariantMap{{"x", (i % columns) * cellW}, {"y", (i / columns) * cellH}});
    setFreeformPositions(next);
}

void MediaPool::setViewState(const QString &key, const QVariant &value)
{
    // JS arrays and objects arrive wrapped in a QJSValue, which
    // QJsonValue doesn't read; unwrap them first.
    const QVariant plain = value.metaType() == QMetaType::fromType<QJSValue>() ? value.value<QJSValue>().toVariant() : value;
    const QJsonValue next = QJsonValue::fromVariant(plain);
    if (m_viewState.value(key) == next)
        return;
    if (next.isNull() || next.isUndefined())
        m_viewState.remove(key);
    else
        m_viewState.insert(key, next);
    emit organizationChanged();
    emit edited();
}

void MediaPool::setFreeformTileSize(double size)
{
    size = std::clamp(size, 60.0, 400.0);
    if (std::abs(size - m_freeformTileSize) < 0.5)
        return;
    m_freeformTileSize = size;
    emit organizationChanged();
    emit edited();
}

void MediaPool::publishOffline()
{
    Compositor::setForcedOffline(m_forcedOffline);
    updateOffline();
}

QJsonObject MediaPool::organization() const
{
    QJsonArray binArray;
    for (const Bin &bin : m_bins)
        binArray.append(QJsonObject{{"id", bin.id}, {"name", bin.name}, {"parent", bin.parent}});
    QJsonObject placement, labels;
    for (auto it = m_binOf.begin(); it != m_binOf.end(); ++it)
        placement.insert(it.key(), it.value());
    for (auto it = m_labelOf.begin(); it != m_labelOf.end(); ++it)
        labels.insert(it.key(), it.value());
    QJsonArray subclipArray;
    for (const Subclip &sub : m_subclips)
        subclipArray.append(QJsonObject{{"id", sub.id}, {"name", sub.name}, {"path", sub.path},
                                        {"in", double(sub.inUs)}, {"out", double(sub.outUs)}});
    QJsonArray offline;
    for (const QString &path : m_forcedOffline)
        offline.append(path);
    QJsonArray hidden;
    for (const QString &key : m_hidden)
        hidden.append(key);
    QJsonObject colorOverrides;
    for (auto it = m_colorOverrides.begin(); it != m_colorOverrides.end(); ++it)
        colorOverrides.insert(it.key(), it.value());
    QJsonObject audioFormats;
    for (auto it = m_audioFormats.begin(); it != m_audioFormats.end(); ++it)
        audioFormats.insert(it.key(), it.value());
    QJsonObject inputLuts;
    for (auto it = m_inputLuts.begin(); it != m_inputLuts.end(); ++it)
        inputLuts.insert(it.key(), it.value());
    QJsonObject markers;
    for (auto it = m_markers.begin(); it != m_markers.end(); ++it)
        markers.insert(it.key(), QJsonArray::fromVariantList(it.value()));
    QJsonObject masterSpeeds;
    for (auto it = m_masterSpeeds.begin(); it != m_masterSpeeds.end(); ++it)
        masterSpeeds.insert(it.key(), QJsonArray{it->first, it->second});
    QJsonObject interpret;
    for (auto it = m_interpreted.begin(); it != m_interpreted.end(); ++it)
        interpret.insert(it.key(), QJsonArray{it->first, it->second});
    QJsonObject aspects, fields;
    for (auto it = m_aspects.begin(); it != m_aspects.end(); ++it)
        aspects.insert(it.key(), it.value());
    for (auto it = m_fieldOrders.begin(); it != m_fieldOrders.end(); ++it)
        fields.insert(it.key(), it.value());
    QJsonObject alphas;
    for (auto it = m_alphaModes.begin(); it != m_alphaModes.end(); ++it)
        alphas.insert(it.key(), it.value());
    QJsonObject positions;
    for (auto it = m_freeform.begin(); it != m_freeform.end(); ++it)
        positions.insert(it.key(), QJsonArray{it->x(), it->y()});
    auto layeredJson = [this] {
        QJsonObject layered;
        for (auto it = m_layered.begin(); it != m_layered.end(); ++it)
            layered.insert(it.key(), it.value());
        return layered;
    };
    return QJsonObject{{"bins", binArray}, {"placement", placement}, {"labels", labels}, {"hidden", hidden}, {"colorOverride", colorOverrides}, {"audioFormat", audioFormats}, {"masterSpeed", masterSpeeds}, {"inputLut", inputLuts}, {"mediaMarkers", markers},
                       {"subclips", subclipArray}, {"offline", offline}, {"interpret", interpret},
                       {"pixelAspect", aspects}, {"fieldOrder", fields}, {"alphaMode", alphas},
                       {"freeform", QJsonObject{{"positions", positions}, {"tileSize", m_freeformTileSize}}},
                       {"viewState", m_viewState}, {"offlineFiles", offlineFilesJson()}, {"imageEdits", imageedit::recipes()},
                       {"layered", layeredJson()}};
}

void MediaPool::setOrganization(const QJsonObject &json)
{
    // Image editor recipes; a project without any has none.
    imageedit::setRecipes(json.value("imageEdits").toObject());
    m_bins.clear();
    m_binOf.clear();
    m_labelOf.clear();
    QSet<int> ids;
    for (const QJsonValue value : json.value("bins").toArray()) {
        const QJsonObject object = value.toObject();
        const int id = object.value("id").toInt();
        if (id <= 0 || ids.contains(id))
            continue;
        ids.insert(id);
        m_bins.append(Bin{id, object.value("name").toString(tr("Bin")), object.value("parent").toInt()});
    }
    // Parents that don't exist, or that loop back, fall to the root.
    for (Bin &bin : m_bins) {
        if (!ids.contains(bin.parent))
            bin.parent = 0;
        int walk = bin.parent;
        for (int guard = 0; walk && guard <= m_bins.size(); ++guard) {
            if (walk == bin.id) {
                bin.parent = 0;
                break;
            }
            walk = binParent(walk);
        }
    }
    const QJsonObject placement = json.value("placement").toObject();
    for (auto it = placement.begin(); it != placement.end(); ++it)
        if (ids.contains(it.value().toInt()))
            m_binOf.insert(it.key(), it.value().toInt());
    const QJsonObject labels = json.value("labels").toObject();
    for (auto it = labels.begin(); it != labels.end(); ++it)
        if (it.value().toInt(-1) >= 0)
            m_labelOf.insert(it.key(), it.value().toInt());
    m_subclips.clear();
    for (const QJsonValue value : json.value("subclips").toArray()) {
        const QJsonObject o = value.toObject();
        if (o.value("id").toInt() > 0 && !o.value("path").toString().isEmpty())
            m_subclips.append({o.value("id").toInt(), o.value("name").toString(), o.value("path").toString(),
                               qint64(o.value("in").toDouble()), qint64(o.value("out").toDouble())});
    }
    m_forcedOffline.clear();
    for (const QJsonValue value : json.value("offline").toArray())
        m_forcedOffline.insert(value.toString());
    m_hidden.clear();
    for (const QJsonValue value : json.value("hidden").toArray())
        m_hidden.insert(value.toString());
    for (auto it = m_colorOverrides.begin(); it != m_colorOverrides.end(); ++it)
        colorpipe::setLogOverride(it.key(), -1);
    m_colorOverrides.clear();
    const QJsonObject colorOverrides = json.value("colorOverride").toObject();
    for (auto it = colorOverrides.begin(); it != colorOverrides.end(); ++it) {
        m_colorOverrides.insert(it.key(), it.value().toInt());
        colorpipe::setLogOverride(it.key(), it.value().toInt());
    }
    m_audioFormats.clear();
    const QJsonObject audioFormats = json.value("audioFormat").toObject();
    for (auto it = audioFormats.begin(); it != audioFormats.end(); ++it)
        m_audioFormats.insert(it.key(), std::clamp(it.value().toInt(), -1, 4));
    for (auto it = m_inputLuts.begin(); it != m_inputLuts.end(); ++it)
        colorpipe::setInputLut(it.key(), {});
    m_inputLuts.clear();
    const QJsonObject inputLuts = json.value("inputLut").toObject();
    for (auto it = inputLuts.begin(); it != inputLuts.end(); ++it)
        if (!it.value().toString().isEmpty()) {
            m_inputLuts.insert(it.key(), it.value().toString());
            colorpipe::setInputLut(it.key(), it.value().toString());
        }
    m_markers.clear();
    const QJsonObject markers = json.value("mediaMarkers").toObject();
    for (auto it = markers.begin(); it != markers.end(); ++it)
        if (const QVariantList list = it.value().toArray().toVariantList(); !list.isEmpty())
            m_markers.insert(it.key(), list);
    ++m_markersRevision;
    emit markersChanged();
    m_masterSpeeds.clear();
    const QJsonObject masterSpeeds = json.value("masterSpeed").toObject();
    for (auto it = masterSpeeds.begin(); it != masterSpeeds.end(); ++it) {
        const QJsonArray pair = it.value().toArray();
        m_masterSpeeds.insert(it.key(), {std::clamp(pair.at(0).toDouble(1), 0.01, 100.0), pair.at(1).toBool()});
    }
    emit sourceSettingsChanged();
    publishOffline();
    QSet<QString> reprobe;
    for (auto it = m_aspects.begin(); it != m_aspects.end(); ++it)
        reprobe.insert(it.key());
    for (auto it = m_fieldOrders.begin(); it != m_fieldOrders.end(); ++it)
        reprobe.insert(it.key());
    clearInterpretations();
    const QJsonObject interpret = json.value("interpret").toObject();
    for (auto it = interpret.begin(); it != interpret.end(); ++it) {
        const QJsonArray rate = it.value().toArray();
        if (rate.at(0).toInt() > 0 && rate.at(1).toInt() > 0 && rowOf(it.key()) >= 0) {
            m_interpreted.insert(it.key(), {rate.at(0).toInt(), rate.at(1).toInt()});
            MediaInfo::setInterpretedRate(it.key(), rate.at(0).toInt(), rate.at(1).toInt());
            reprobe.insert(it.key());
        }
    }
    const QJsonObject aspects = json.value("pixelAspect").toObject();
    for (auto it = aspects.begin(); it != aspects.end(); ++it)
        if (it.value().toDouble() > 0 && rowOf(it.key()) >= 0) {
            m_aspects.insert(it.key(), it.value().toDouble());
            MediaInfo::setInterpretedAspect(it.key(), it.value().toDouble());
            reprobe.insert(it.key());
        }
    const QJsonObject fields = json.value("fieldOrder").toObject();
    for (auto it = fields.begin(); it != fields.end(); ++it)
        if (QStringList{"none", "upper", "lower"}.contains(it.value().toString()) && rowOf(it.key()) >= 0) {
            m_fieldOrders.insert(it.key(), it.value().toString());
            MediaInfo::setInterpretedFieldOrder(it.key(), it.value().toString());
            reprobe.insert(it.key());
        }
    const QJsonObject alphas = json.value("alphaMode").toObject();
    for (auto it = alphas.begin(); it != alphas.end(); ++it)
        if (QStringList{"ignore", "invert", "premultiplied"}.contains(it.value().toString()) && rowOf(it.key()) >= 0) {
            m_alphaModes.insert(it.key(), it.value().toString());
            MediaInfo::setInterpretedAlpha(it.key(), it.value().toString());
        }
    // Stills made from PSD layers: made again from the PSD when the cache
    // lost them or the PSD was saved since.
    m_layered.clear();
    const QJsonObject layered = json.value("layered").toObject();
    for (auto it = layered.begin(); it != layered.end(); ++it) {
        const QJsonObject spec = it.value().toObject();
        m_layered.insert(it.key(), spec);
        const QFileInfo still(it.key()), source(spec.value("psd").toString());
        if (source.isFile() && (!still.exists() || source.lastModified() > still.lastModified()) && renderLayered(it.key(), spec)
            && rowOf(it.key()) >= 0)
            reprobe.insert(it.key());
    }
    // Files that were interpreted before, or are now, probe again so their
    // rate and size match what the project says.
    for (const QString &path : reprobe)
        if (rowOf(path) >= 0)
            add(MediaInfo::probe(path));
    m_freeform.clear();
    const QJsonObject freeform = json.value("freeform").toObject();
    const QJsonObject positions = freeform.value("positions").toObject();
    for (auto it = positions.begin(); it != positions.end(); ++it) {
        const QJsonArray p = it.value().toArray();
        if (p.size() == 2)
            m_freeform.insert(it.key(), QPointF(std::max(0.0, p.at(0).toDouble()), std::max(0.0, p.at(1).toDouble())));
    }
    m_freeformTileSize = std::clamp(freeform.value("tileSize").toDouble(150), 60.0, 400.0);
    m_viewState = json.value("viewState").toObject();
    restoreOfflineFiles(json.value("offlineFiles").toObject());
    if (!m_items.isEmpty())
        emit dataChanged(index(0), index(m_items.size() - 1), {BinRole, LabelRole, OfflineRole});
    emit organizationChanged();
    bump();
}

QJsonObject MediaPool::remapOrganization(const QJsonObject &json, const QHash<QString, QString> &paths)
{
    QJsonObject result = json;
    for (const char *section : {"placement", "labels"}) {
        QJsonObject remapped;
        const QJsonObject object = json.value(section).toObject();
        for (auto it = object.begin(); it != object.end(); ++it)
            remapped.insert(paths.value(it.key(), it.key()), it.value());
        result.insert(section, remapped);
    }
    QJsonArray subclips;
    for (const QJsonValue value : json.value("subclips").toArray()) {
        QJsonObject o = value.toObject();
        o.insert("path", paths.value(o.value("path").toString(), o.value("path").toString()));
        subclips.append(o);
    }
    result.insert("subclips", subclips);
    QJsonArray offline;
    for (const QJsonValue value : json.value("offline").toArray())
        offline.append(paths.value(value.toString(), value.toString()));
    result.insert("offline", offline);
    QJsonObject interpret;
    const QJsonObject old = json.value("interpret").toObject();
    for (auto it = old.begin(); it != old.end(); ++it)
        interpret.insert(paths.value(it.key(), it.key()), it.value());
    result.insert("interpret", interpret);
    for (const char *section : {"pixelAspect", "fieldOrder", "alphaMode", "offlineFiles", "imageEdits", "mediaMarkers"}) {
        QJsonObject remapped;
        const QJsonObject object = json.value(section).toObject();
        for (auto it = object.begin(); it != object.end(); ++it)
            remapped.insert(paths.value(it.key(), it.key()), it.value());
        result.insert(section, remapped);
    }
    QJsonObject freeform = json.value("freeform").toObject();
    QJsonObject positions;
    const QJsonObject oldPositions = freeform.value("positions").toObject();
    for (auto it = oldPositions.begin(); it != oldPositions.end(); ++it)
        positions.insert(paths.value(it.key(), it.key()), it.value());
    freeform.insert("positions", positions);
    result.insert("freeform", freeform);
    return result;
}

// ---- Offline files ----------------------------------------------------------------

MediaInfo MediaPool::offlineInfo(const QString &path, const QJsonObject &spec)
{
    MediaInfo info;
    info.path = path;
    info.name = QFileInfo(path).fileName();
    info.valid = true; // a placeholder the timeline can cut with; m_forcedOffline keeps it offline
    info.hasVideo = spec.value("hasVideo").toBool(true);
    info.hasAudio = spec.value("hasAudio").toBool(true);
    if (!info.hasVideo && !info.hasAudio)
        info.hasVideo = true;
    info.width = std::clamp(spec.value("width").toInt(1920), 16, 16384);
    info.height = std::clamp(spec.value("height").toInt(1080), 16, 16384);
    info.fpsNum = std::max(1, spec.value("fpsNum").toInt(30));
    info.fpsDen = std::max(1, spec.value("fpsDen").toInt(1));
    info.nativeFpsNum = info.fpsNum;
    info.nativeFpsDen = info.fpsDen;
    info.durationUs = std::max<qint64>(1000, qint64(spec.value("durationUs").toDouble(10e6)));
    info.sampleRate = info.hasAudio ? std::max(8000, spec.value("sampleRate").toInt(48000)) : 0;
    info.channels = info.hasAudio ? std::clamp(spec.value("channels").toInt(2), 1, 32) : 0;
    return info;
}

QString MediaPool::addOfflineFile(const QVariantMap &spec, int bin)
{
    QString name = spec.value("name").toString().trimmed();
    name.replace('/', '_');
    if (name.isEmpty())
        name = tr("Offline File");
    QString folder = spec.value("folder").toString();
    if (folder.isEmpty() || !QFileInfo(folder).isDir())
        folder = QDir::homePath();
    // Each needs a path of its own: Link Media matches by it.
    QString path = QDir(folder).filePath(name);
    for (int n = 2; rowOf(path) >= 0 || QFileInfo::exists(path); ++n)
        path = QDir(folder).filePath(QStringLiteral("%1 %2").arg(name).arg(n));
    QJsonObject json = QJsonObject::fromVariantMap(spec);
    json.remove("name");
    json.remove("folder");
    m_offlineFiles.insert(path, json);
    add(offlineInfo(path, json));
    m_forcedOffline.insert(path);
    publishOffline();
    if (bin > 0)
        m_binOf.insert(path, bin);
    emit dataChanged(index(rowOf(path)), index(rowOf(path)), {OfflineRole, BinRole});
    emit organizationChanged();
    emit edited();
    return path;
}

QVariantMap MediaPool::offlineSpec(const QString &path) const
{
    const int row = rowOf(path);
    if (row < 0)
        return {};
    QVariantMap spec = m_offlineFiles.value(path).toVariantMap();
    const MediaInfo &info = m_items[row].info;
    // Missing media without a spec of its own shows what the last probe knew.
    if (spec.isEmpty() && info.valid)
        spec = QVariantMap{{"width", info.width}, {"height", info.height}, {"fpsNum", info.fpsNum}, {"fpsDen", info.fpsDen},
                           {"durationUs", double(info.durationUs)}, {"hasVideo", info.hasVideo}, {"hasAudio", info.hasAudio},
                           {"sampleRate", info.sampleRate}, {"channels", info.channels}};
    spec.insert("name", info.name.isEmpty() ? QFileInfo(path).fileName() : info.name);
    spec.insert("path", path);
    spec.insert("offlineFile", m_offlineFiles.contains(path));
    return spec;
}

bool MediaPool::editOfflineFile(const QString &path, const QVariantMap &spec)
{
    const int row = rowOf(path);
    if (row < 0 || !offlinePaths().contains(path))
        return false;
    QJsonObject json = QJsonObject::fromVariantMap(spec);
    for (const char *key : {"name", "folder", "path", "offlineFile"})
        json.remove(key);
    m_offlineFiles.insert(path, json);
    m_items[row].info = offlineInfo(path, json);
    m_forcedOffline.insert(path);
    publishOffline();
    emit dataChanged(index(row), index(row));
    emit organizationChanged();
    emit edited();
    bump();
    return true;
}

QJsonObject MediaPool::offlineFilesJson() const
{
    QJsonObject json;
    for (auto it = m_offlineFiles.begin(); it != m_offlineFiles.end(); ++it)
        json.insert(it.key(), it.value());
    return json;
}

void MediaPool::restoreOfflineFiles(const QJsonObject &json)
{
    m_offlineFiles.clear();
    for (auto it = json.begin(); it != json.end(); ++it) {
        const int row = rowOf(it.key());
        if (row < 0)
            continue;
        m_offlineFiles.insert(it.key(), it.value().toObject());
        // Still offline: the placeholder's format stands in for the file's.
        if (m_forcedOffline.contains(it.key()) || !m_items[row].info.valid) {
            m_items[row].info = offlineInfo(it.key(), it.value().toObject());
            m_forcedOffline.insert(it.key());
        }
    }
    publishOffline();
}

bool MediaPool::findFaces(const QStringList &paths)
{
    if (m_findingFaces)
        return false;
    // What to look through: video and stills, with how long each runs.
    QVector<QPair<QString, qint64>> sources;
    for (const Item &item : m_items) {
        if (!item.info.hasVideo || (!paths.isEmpty() && !paths.contains(item.info.path)))
            continue;
        sources.append({item.info.path, item.info.durationUs});
    }
    m_findingFaces = true;
    m_findFacesDone = 0;
    m_findFacesCancel = std::make_shared<std::atomic<bool>>(false);
    emit findFacesProgress();
    QPointer<MediaPool> self(this);
    const auto cancel = m_findFacesCancel;
    QThread *worker = QThread::create([self, cancel, sources] {
        QStringList found;
        for (int i = 0; i < sources.size() && !cancel->load(); ++i) {
            const auto &[path, durationUs] = sources[i];
            VideoDecoder decoder(path, false);
            if (decoder.isOpen()) {
                // Seven looks spread through the clip (one for a still).
                const int looks = durationUs > 0 ? 7 : 1;
                for (int k = 0; k < looks && !cancel->load(); ++k) {
                    const qint64 at = durationUs > 0 ? qint64(durationUs * (k + 0.5) / looks) : 0;
                    if (!facefind::faces(decoder.frameAt(at, QSize(320, 320))).isEmpty()) {
                        found.append(path);
                        break;
                    }
                }
            } else if (const QImage still(path); !still.isNull() && !facefind::faces(still).isEmpty()) {
                found.append(path);
            }
            const double done = double(i + 1) / sources.size();
            QMetaObject::invokeMethod(self, [self, done] {
                if (self) {
                    self->m_findFacesDone = done;
                    emit self->findFacesProgress();
                }
            }, Qt::QueuedConnection);
        }
        const int searched = int(sources.size());
        QMetaObject::invokeMethod(self, [self, found, searched] {
            if (!self)
                return;
            self->m_findingFaces = false;
            emit self->findFacesProgress();
            emit self->facesFound(found, searched);
            emit self->message(found.isEmpty() ? tr("Find Faces: no faces in %n item(s)", "", searched)
                                               : tr("Find Faces: faces in %1 of %n item(s)", "", searched).arg(found.size()));
        }, Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
    return true;
}

void MediaPool::cancelFindFaces()
{
    if (m_findFacesCancel)
        m_findFacesCancel->store(true);
}

QVariantMap MediaPool::rawSdkStatus() const
{
    QVariantMap out;
    for (const auto &[key, vendor] : {std::pair{"braw", rawsdk::Braw}, std::pair{"r3d", rawsdk::R3d}}) {
        QString error;
        const bool loaded = rawsdk::load(vendor, &error);
        out.insert(key, QVariantMap{{"built", rawsdk::built(vendor)}, {"loaded", loaded}, {"text", loaded ? rawsdk::status(vendor) : error}});
    }
    return out;
}

QVariantMap MediaPool::layeredFile(const QString &path)
{
    const psd::Document doc = psd::read(path, false);
    if (!doc.valid)
        return {{"valid", false}, {"error", doc.error}};
    QVariantList layers;
    for (int i = 0; i < doc.layers.size(); ++i) {
        const psd::Layer &layer = doc.layers[i];
        layers.append(QVariantMap{{"index", i}, {"name", layer.name}, {"folder", layer.folder}, {"visible", layer.visible},
                                  {"x", layer.rect.x()}, {"y", layer.rect.y()}, {"width", layer.rect.width()},
                                  {"height", layer.rect.height()}, {"opacity", layer.opacity}});
    }
    return {{"valid", true}, {"width", doc.size.width()}, {"height", doc.size.height()}, {"depth", doc.depth}, {"layers", layers}};
}

// The layers a spec names, found by index while the name still matches and
// by name when the PSD's layers moved.
static QList<int> specLayers(const psd::Document &doc, const QJsonObject &spec)
{
    QList<int> found;
    for (const QJsonValue value : spec.value("layers").toArray()) {
        const QJsonObject layer = value.toObject();
        const int index = layer.value("index").toInt(-1);
        const QString name = layer.value("name").toString();
        if (index >= 0 && index < doc.layers.size() && doc.layers[index].name == name) {
            found.append(index);
            continue;
        }
        for (int i = 0; i < doc.layers.size(); ++i)
            if (doc.layers[i].name == name) {
                found.append(i);
                break;
            }
    }
    return found;
}

bool MediaPool::renderLayered(const QString &still, const QJsonObject &spec)
{
    const psd::Document doc = psd::read(spec.value("psd").toString());
    if (!doc.valid)
        return false;
    const QList<int> layers = specLayers(doc, spec);
    if (layers.isEmpty())
        return false;
    const QImage image = psd::merge(doc, layers);
    QDir().mkpath(QFileInfo(still).absolutePath());
    return !image.isNull() && image.save(still, "PNG");
}

QVariantMap MediaPool::importLayered(const QString &path, const QString &mode, const QVariantList &layers, int bin)
{
    const QString source = QFileInfo(path).absoluteFilePath();
    if (mode == "document") {
        if (!addNow(source, bin))
            return {{"error", tr("%1 can't be read.").arg(QFileInfo(source).fileName())}};
        return {{"paths", QStringList{source}}, {"bin", bin}};
    }
    const psd::Document doc = psd::read(source);
    if (!doc.valid)
        return {{"error", doc.error}};
    QList<int> chosen;
    for (const QVariant &value : layers)
        if (const int i = value.toInt(); i >= 0 && i < doc.layers.size() && !chosen.contains(i))
            chosen.append(i);
    std::sort(chosen.begin(), chosen.end());
    if (chosen.isEmpty())
        return {{"error", tr("Pick at least one layer.")}};

    // The stills live in the cache folder, one folder per PSD; the project
    // keeps how to make them again.
    const QFileInfo info(source);
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha1).toHex().left(8));
    QDir folder(Compositor::cacheDirectoryPath() + "/Layered Files/" + info.completeBaseName() + "-" + hash);
    folder.mkpath(".");
    auto safe = [](QString name) {
        static const QRegularExpression bad(QStringLiteral("[/\\\\:*?\"<>|\\x00-\\x1f]"));
        name.replace(bad, "_");
        name = name.trimmed();
        return name.isEmpty() ? QStringLiteral("Layer") : name.left(120);
    };
    auto layerSpec = [&](const QList<int> &list) {
        QJsonArray array;
        for (const int i : list)
            array.append(QJsonObject{{"index", i}, {"name", doc.layers[i].name}});
        return QJsonObject{{"psd", source}, {"layers", array}};
    };
    auto make = [&](const QString &name, const QList<int> &list) -> QString {
        const QString still = folder.filePath(name + ".png");
        const QImage image = psd::merge(doc, list);
        if (image.isNull() || !image.save(still, "PNG"))
            return {};
        m_layered.insert(still, layerSpec(list));
        return still;
    };

    QStringList made;
    int target = bin;
    if (mode == "merged") {
        if (const QString still = make(info.completeBaseName() + " Merged", chosen); !still.isEmpty())
            made.append(still);
    } else if (mode == "individual" || mode == "sequence") {
        target = newBin(info.completeBaseName(), bin);
        QSet<QString> used;
        for (const int i : chosen) {
            QString name = safe(doc.layers[i].name);
            for (int n = 2; used.contains(name.toLower()); ++n)
                name = safe(doc.layers[i].name) + QString(" %1").arg(n);
            used.insert(name.toLower());
            if (const QString still = make(name, {i}); !still.isEmpty())
                made.append(still);
        }
    } else {
        return {{"error", tr("Unknown import mode %1.").arg(mode)}};
    }
    QStringList imported;
    for (const QString &still : made) {
        // A layer brought in again replaces its earlier still.
        if (rowOf(still) >= 0) {
            reprobe(still);
            moveToBin({still}, target);
            imported.append(still);
        } else if (addNow(still, target)) {
            imported.append(still);
        }
    }
    if (imported.isEmpty())
        return {{"error", tr("The layers of %1 can't be written to the cache folder.").arg(info.fileName())}};
    emit organizationChanged();
    emit edited();
    return {{"paths", imported}, {"bin", target}, {"width", doc.size.width()}, {"height", doc.size.height()},
            {"name", info.completeBaseName()}};
}

QString MediaPool::imageSequenceOf(const QString &file)
{
    return imageseq::patternFor(QFileInfo(file).absoluteFilePath());
}
