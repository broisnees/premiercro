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
    return map;
}

QStringList MediaPool::offlinePaths() const
{
    QStringList list;
    for (const Item &item : m_items)
        if (!item.info.valid || m_forcedOffline.contains(item.info.path))
            list.append(item.info.path);
    return list;
}

bool MediaPool::relink(const QString &from, const QString &to)
{
    const int row = rowOf(from);
    if (row < 0)
        return false;
    const MediaInfo info = MediaInfo::probe(to);
    if (!info.valid)
        return false;
    m_items[row].info = info;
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
    return {{"num", rate.first}, {"den", rate.second}, {"nativeNum", info.nativeFpsNum}, {"nativeDen", info.nativeFpsDen}};
}

void MediaPool::publishOffline()
{
    Compositor::setForcedOffline(m_forcedOffline);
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
    QJsonObject interpret;
    for (auto it = m_interpreted.begin(); it != m_interpreted.end(); ++it)
        interpret.insert(it.key(), QJsonArray{it->first, it->second});
    return QJsonObject{{"bins", binArray}, {"placement", placement}, {"labels", labels},
                       {"subclips", subclipArray}, {"offline", offline}, {"interpret", interpret}};
}

void MediaPool::setOrganization(const QJsonObject &json)
{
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
    publishOffline();
    for (auto it = m_interpreted.begin(); it != m_interpreted.end(); ++it)
        MediaInfo::setInterpretedRate(it.key(), 0, 1);
    m_interpreted.clear();
    const QJsonObject interpret = json.value("interpret").toObject();
    for (auto it = interpret.begin(); it != interpret.end(); ++it) {
        const QJsonArray rate = it.value().toArray();
        if (rate.at(0).toInt() > 0 && rate.at(1).toInt() > 0 && rowOf(it.key()) >= 0) {
            m_interpreted.insert(it.key(), {rate.at(0).toInt(), rate.at(1).toInt()});
            MediaInfo::setInterpretedRate(it.key(), rate.at(0).toInt(), rate.at(1).toInt());
            add(MediaInfo::probe(it.key()));
        }
    }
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
    return result;
}
