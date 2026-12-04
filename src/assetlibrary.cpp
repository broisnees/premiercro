#include "assetlibrary.h"

#include "apppaths.h"
#include "mediapool.h"
#include "timeline.h"

#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUuid>

#include <algorithm>
#include <cmath>

namespace {

QJsonObject readJson(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool writeJson(const QString &path, const QJsonObject &json)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(json).toJson(QJsonDocument::Indented));
    return file.commit();
}

bool isImage(const QString &path)
{
    static const QStringList kinds{"png", "jpg", "jpeg", "gif", "bmp", "tif", "tiff", "webp", "svg", "exr", "tga", "psd", "heic"};
    return kinds.contains(QFileInfo(path).suffix().toLower());
}

} // namespace

AssetLibrary::AssetLibrary(Timeline *timeline, MediaPool *pool, QObject *parent)
    : QObject(parent), m_timeline(timeline), m_pool(pool)
{
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &AssetLibrary::refresh);
    // Synced and network folders don't always say when they change.
    m_poll.setInterval(5000);
    connect(&m_poll, &QTimer::timeout, this, &AssetLibrary::refresh);
    setFolder({});
}

QString AssetLibrary::defaultFolder()
{
    return apppaths::writable(QStandardPaths::GenericConfigLocation) + "/a1edit/Library";
}

QString AssetLibrary::itemsDir() const { return QDir(m_folder).filePath("items"); }
QString AssetLibrary::assetsDir() const { return QDir(m_folder).filePath("assets"); }

void AssetLibrary::setFolder(const QString &folder)
{
    const QString next = QFileInfo(folder.trimmed().isEmpty() ? defaultFolder() : folder.trimmed()).absoluteFilePath();
    if (next == m_folder && !m_folder.isEmpty())
        return;
    m_folder = next;
    QDir().mkpath(itemsDir());
    QDir().mkpath(assetsDir());
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    m_watcher.addPath(itemsDir());
    m_poll.start();
    m_stamps.clear();
    m_items.clear();
    emit folderChanged();
    refresh();
}

QString AssetLibrary::author() const
{
    if (!m_author.trimmed().isEmpty())
        return m_author.trimmed();
    const QString user = qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME"));
    return user.isEmpty() ? tr("Editor") : user;
}

void AssetLibrary::setAuthor(const QString &author)
{
    if (author == m_author)
        return;
    m_author = author;
    emit folderChanged();
}

void AssetLibrary::refresh()
{
    QHash<QString, qint64> stamps;
    const QFileInfoList files = QDir(itemsDir()).entryInfoList({"*.json"}, QDir::Files);
    for (const QFileInfo &file : files)
        stamps.insert(file.completeBaseName(), file.lastModified().toMSecsSinceEpoch() ^ file.size());
    if (stamps == m_stamps && !m_stamps.isEmpty())
        return;
    m_stamps = stamps;
    QVariantList list;
    for (const QFileInfo &file : files) {
        QVariantMap item = readJson(file.absoluteFilePath()).toVariantMap();
        if (item.value("type").toString().isEmpty())
            continue; // half-synced, or not ours
        item.insert("id", file.completeBaseName());
        const QString asset = item.value("asset").toString();
        if (!asset.isEmpty())
            item.insert("file", QDir(assetsDir()).filePath(asset));
        item.insert("available", asset.isEmpty() || QFileInfo::exists(item.value("file").toString()));
        list.append(item);
    }
    // Oldest first. Items added in the same instant (or by an older version
    // that stored whole seconds) keep a fixed order by id, rather than the
    // directory's, which differs from one listing to the next.
    std::sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap x = a.toMap(), y = b.toMap();
        const QString cx = x.value("created").toString(), cy = y.value("created").toString();
        if (cx != cy)
            return cx < cy;
        return x.value("id").toString() < y.value("id").toString();
    });
    m_items = list;
    emit itemsChanged();
}

QVariantMap AssetLibrary::item(const QString &id) const
{
    for (const QVariant &v : m_items)
        if (v.toMap().value("id").toString() == id)
            return v.toMap();
    return {};
}

QString AssetLibrary::saveItem(QVariantMap item)
{
    const QString id = item.value("id").toString().isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces)
                                                              : item.value("id").toString();
    item.remove("id");
    item.remove("file");
    item.remove("available");
    if (!item.contains("created"))
        item.insert("created", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    if (!item.contains("author"))
        item.insert("author", author());
    if (!writeJson(QDir(itemsDir()).filePath(id + ".json"), QJsonObject::fromVariantMap(item))) {
        emit message(tr("Couldn't write to the library folder %1").arg(m_folder));
        return {};
    }
    refresh();
    return id;
}

QString AssetLibrary::addFile(const QString &path, const QString &name)
{
    const QFileInfo info(path);
    if (!info.isFile()) {
        emit message(tr("%1 isn't a file.").arg(path));
        return {};
    }
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString asset = id + (info.suffix().isEmpty() ? QString() : "." + info.suffix().toLower());
    if (!QFile::copy(path, QDir(assetsDir()).filePath(asset))) {
        emit message(tr("Couldn't copy %1 into the library").arg(info.fileName()));
        return {};
    }
    const QString saved = saveItem({{"id", id},
                                    {"type", isImage(path) ? "image" : "media"},
                                    {"name", name.isEmpty() ? info.completeBaseName() : name},
                                    {"asset", asset},
                                    {"source", info.fileName()}});
    if (!saved.isEmpty())
        emit message(tr("Added %1 to the library").arg(info.fileName()));
    return saved;
}

QString AssetLibrary::addPalette(const QString &name, const QStringList &colors)
{
    QStringList clean;
    for (const QString &c : colors)
        if (QColor::isValidColorName(c.trimmed()))
            clean.append(QColor(c.trimmed()).name());
    if (clean.isEmpty())
        return {};
    return saveItem({{"type", "colors"}, {"name", name.trimmed().isEmpty() ? tr("Colors") : name.trimmed()}, {"colors", clean}});
}

bool AssetLibrary::setPaletteColors(const QString &id, const QStringList &colors)
{
    QVariantMap existing = item(id);
    if (existing.value("type").toString() != "colors")
        return false;
    QStringList clean;
    for (const QString &c : colors)
        if (QColor::isValidColorName(c.trimmed()))
            clean.append(QColor(c.trimmed()).name());
    existing.insert("colors", clean);
    return !saveItem(existing).isEmpty();
}

QString AssetLibrary::addClip(int clipId)
{
    const QVariantMap clip = m_timeline->clip(clipId);
    const QString kind = clip.value("kind").toString();
    if (kind == "title") {
        const double seconds = clip.value("length").toDouble() / std::max(1.0, m_timeline->fps());
        const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        // Stored as a graphics template file, so it reads like one.
        const QString asset = id + ".json";
        const QString name = clip.value("name").toString().isEmpty() ? tr("Graphic") : clip.value("name").toString();
        if (!writeJson(QDir(assetsDir()).filePath(asset), {{"name", name}, {"kind", "graphic"}, {"seconds", seconds},
                                                           {"layers", m_timeline->effectsJson(clipId, {})}}))
            return {};
        const QString saved = saveItem({{"id", id}, {"type", "graphic"}, {"name", name}, {"asset", asset}, {"seconds", seconds}});
        if (!saved.isEmpty())
            emit message(tr("Added the graphic %1 to the library").arg(name));
        return saved;
    }
    const QString path = clip.value("path").toString();
    if (!path.isEmpty() && QFileInfo(path).isFile())
        return addFile(path);
    emit message(tr("Select a graphic or a media clip to add it to the library."));
    return {};
}

QString AssetLibrary::addTextStyle(int styleId)
{
    for (const TimelineState::TextStyle &style : m_timeline->state().textStyles) {
        if (style.id != styleId)
            continue;
        const QJsonObject look = effectToJson(style.look);
        const QString saved = saveItem({{"type", "textStyle"},
                                        {"name", style.name},
                                        {"look", look.toVariantMap()},
                                        {"font", style.look.strings.value("font").toString()},
                                        {"size", style.look.param("size", 0)},
                                        {"color", style.look.strings.value("color").toString()}});
        if (!saved.isEmpty())
            emit message(tr("Added the text style %1 to the library").arg(style.name));
        return saved;
    }
    return {};
}

bool AssetLibrary::rename(const QString &id, const QString &name)
{
    QVariantMap existing = item(id);
    if (existing.isEmpty() || name.trimmed().isEmpty())
        return false;
    existing.insert("name", name.trimmed());
    return !saveItem(existing).isEmpty();
}

bool AssetLibrary::remove(const QString &id)
{
    const QVariantMap existing = item(id);
    if (existing.isEmpty())
        return false;
    if (!existing.value("asset").toString().isEmpty())
        QFile::remove(QDir(assetsDir()).filePath(existing.value("asset").toString()));
    const bool ok = QFile::remove(QDir(itemsDir()).filePath(id + ".json"));
    m_stamps.clear();
    refresh();
    return ok;
}

int AssetLibrary::insert(const QString &id, qint64 frame, int track)
{
    const QVariantMap entry = item(id);
    const QString type = entry.value("type").toString();
    if (type == "image" || type == "media") {
        const QString file = entry.value("file").toString();
        if (!QFileInfo::exists(file)) {
            emit message(tr("%1 hasn't arrived in the library folder yet.").arg(entry.value("name").toString()));
            return 0;
        }
        if (!m_pool->paths().contains(file) && !m_pool->addNow(file))
            return 0;
        const QVariantList ids = m_timeline->placeMedia(file, frame, track, false);
        return ids.isEmpty() ? 0 : ids.first().toInt();
    }
    if (type == "graphic") {
        const QJsonObject json = readJson(entry.value("file").toString());
        if (json.isEmpty())
            return 0;
        const qint64 frames = std::llround(json.value("seconds").toDouble(5) * m_timeline->fps());
        return m_timeline->addGraphic(json.value("layers").toArray(), frame, std::max<qint64>(1, frames),
                                      json.value("name").toString());
    }
    if (type == "textStyle") {
        importTextStyle(id);
        return 0;
    }
    return 0;
}

int AssetLibrary::importTextStyle(const QString &id)
{
    const QVariantMap entry = item(id);
    if (entry.value("type").toString() != "textStyle")
        return 0;
    Effect look = effectFromJson(QJsonObject::fromVariantMap(entry.value("look").toMap()));
    const QString name = entry.value("name").toString();
    int top = 0;
    for (const TimelineState::TextStyle &s : m_timeline->state().textStyles) {
        if (s.name == name && s.look == look)
            return s.id;
        top = std::max(top, s.id);
    }
    const int styleId = top + 1;
    m_timeline->editWith(tr("Add Text Style from Library"), [&](TimelineState &state) {
        state.textStyles.append({styleId, name, look});
    });
    emit message(tr("Added the text style %1 to this sequence").arg(name));
    return styleId;
}

bool AssetLibrary::applyTextStyle(const QString &id, int clipId, const QVariantList &layers)
{
    if (layers.isEmpty())
        return false;
    const int styleId = importTextStyle(id);
    if (!styleId || !m_timeline->setLayerTextStyle(clipId, layers, styleId))
        return false;
    for (const QVariant &layer : layers)
        m_timeline->syncTextStyle(clipId, layer.toInt());
    return true;
}

bool AssetLibrary::applyColor(const QString &color, int clipId, int layer)
{
    if (!QColor::isValidColorName(color) || clipId <= 0 || layer < 0)
        return false;
    return m_timeline->setString(clipId, layer, "color", QColor(color).name());
}
