#include "presetlibrary.h"

#include "colorlut.h"

#include "effects.h"
#include "timeline.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QXmlStreamReader>
#include <cmath>

PresetLibrary::PresetLibrary(Timeline *timeline, const QString &directory, QObject *parent)
    : QObject(parent), m_timeline(timeline),
      m_directory(!directory.isEmpty() ? directory
                  : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/premiercro")
{
}

QString PresetLibrary::presetDir() const { return m_directory + "/presets"; }
QString PresetLibrary::templateDir() const { return m_directory + "/templates"; }
QString PresetLibrary::lookDir() const { return m_directory + "/looks"; }

QVariantList PresetLibrary::looks() const
{
    QVariantList list;
    auto add = [&](const QString &folder, bool builtIn) {
        QDir dir(folder);
        const QStringList files = dir.entryList({"*.cube", "*.CUBE"}, QDir::Files, QDir::Name);
        for (const QString &file : files) {
            // "teal-and-orange.cube" reads as "Teal And Orange".
            QString name = QFileInfo(file).completeBaseName().replace('-', ' ').replace('_', ' ');
            if (builtIn) {
                QStringList words = name.split(' ', Qt::SkipEmptyParts);
                for (QString &word : words)
                    if (word != "and")
                        word[0] = word[0].toUpper();
                name = words.join(' ');
            }
            list.append(QVariantMap{{"name", name}, {"path", dir.filePath(file)}, {"builtIn", builtIn}});
        }
    };
    add(":/looks", true);
    add(lookDir(), false);
    return list;
}

QString PresetLibrary::importLook(const QString &source)
{
    QString error;
    if (!lumetri::loadCube(source, &error)) {
        emit message(error);
        return {};
    }
    QDir().mkpath(lookDir());
    QString target = QDir(lookDir()).filePath(QFileInfo(source).fileName());
    for (int n = 2; QFileInfo::exists(target); ++n)
        target = QDir(lookDir()).filePath(QString("%1 %2.cube").arg(QFileInfo(source).completeBaseName()).arg(n));
    if (!QFile::copy(source, target)) {
        emit message(tr("Couldn't copy %1 into the looks folder.").arg(QFileInfo(source).fileName()));
        return {};
    }
    emit changed();
    emit message(tr("Imported the look %1.").arg(QFileInfo(target).completeBaseName()));
    return target;
}

QJsonObject PresetLibrary::readJson(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

bool PresetLibrary::writeJson(const QString &path, const QJsonObject &json)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(json).toJson());
    return file.commit();
}

QString PresetLibrary::fileNameFor(const QString &directory, const QString &name)
{
    QString base = name.trimmed();
    base.replace(QRegularExpression("[^A-Za-z0-9 _.-]"), "_");
    if (base.isEmpty())
        base = "Preset";
    QString path = directory + "/" + base + ".json";
    for (int i = 2; QFileInfo::exists(path); ++i)
        path = QString("%1/%2 %3.json").arg(directory, base).arg(i);
    return path;
}

QVariantList PresetLibrary::presets() const
{
    QVariantList list;
    QDirIterator it(presetDir(), {"*.json"}, QDir::Files);
    while (it.hasNext()) {
        const QString path = it.next();
        const QJsonObject json = readJson(path);
        QStringList names;
        bool video = true;
        for (const QJsonValue value : json.value("effects").toArray()) {
            const QString type = value.toObject().value("type").toString();
            if (const EffectDef *def = effects::find(type)) {
                names.append(def->name);
                video = def->video;
            }
        }
        list.append(QVariantMap{{"name", json.value("name").toString(QFileInfo(path).completeBaseName())},
                                {"path", path}, {"video", video}, {"effects", names},
                                {"source", json.value("source").toString()}});
    }
    std::sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("name").toString().localeAwareCompare(b.toMap().value("name").toString()) < 0;
    });
    return list;
}

QVariantList PresetLibrary::templates() const
{
    QVariantList list;
    for (const QString &directory : {QStringLiteral(":/templates"), templateDir()}) {
        QDirIterator it(directory, {"*.json"}, QDir::Files);
        while (it.hasNext()) {
            const QString path = it.next();
            const QJsonObject json = readJson(path);
            list.append(QVariantMap{{"name", json.value("name").toString(QFileInfo(path).completeBaseName())},
                                    {"path", path}, {"builtIn", path.startsWith(":")},
                                    {"description", json.value("description").toString()},
                                    {"seconds", json.value("seconds").toDouble(5)}});
        }
    }
    return list;
}

bool PresetLibrary::savePreset(const QString &name, int clipId, const QVariantList &indexes)
{
    QJsonArray list = m_timeline->effectsJson(clipId, indexes);
    if (list.isEmpty())
        return false;
    const QJsonObject json{{"name", name}, {"kind", "effects"}, {"effects", list}};
    if (!writeJson(fileNameFor(presetDir(), name), json)) {
        emit message(tr("Couldn't save the preset."));
        return false;
    }
    emit changed();
    emit message(tr("Saved preset %1").arg(name));
    return true;
}

bool PresetLibrary::applyPreset(const QString &path, const QVariantList &clipIds)
{
    const QJsonObject json = readJson(path);
    return m_timeline->applyEffects(clipIds, json.value("effects").toArray(), tr("Apply %1").arg(json.value("name").toString()));
}

bool PresetLibrary::deletePreset(const QString &path)
{
    const bool ok = QFileInfo(path).absolutePath() == QFileInfo(presetDir()).absoluteFilePath() && QFile::remove(path);
    emit changed();
    return ok;
}

bool PresetLibrary::saveTemplate(const QString &name, int clipId)
{
    const QVariantMap clip = m_timeline->clip(clipId);
    if (clip.value("kind").toString() != "title") {
        emit message(tr("Select a graphic to save it as a template."));
        return false;
    }
    const double seconds = clip.value("length").toDouble() / qMax(1.0, m_timeline->fps());
    const QJsonObject json{{"name", name}, {"kind", "graphic"}, {"seconds", seconds},
                           {"layers", m_timeline->effectsJson(clipId, {})}};
    if (!writeJson(fileNameFor(templateDir(), name), json))
        return false;
    emit changed();
    emit message(tr("Saved template %1").arg(name));
    return true;
}

int PresetLibrary::insertTemplate(const QString &path, qint64 frame)
{
    const QJsonObject json = readJson(path);
    const double fps = m_timeline->fps();
    const qint64 frames = std::llround(json.value("seconds").toDouble(5) * fps);
    QJsonArray layers = json.value("layers").toArray();
    if (json.value("keySeconds").toBool()) {
        // Built-in templates time their keyframes in seconds so they play the
        // same at any frame rate.
        for (int i = 0; i < layers.size(); ++i) {
            QJsonObject layer = layers[i].toObject();
            QJsonObject params = layer.value("params").toObject();
            for (auto it = params.begin(); it != params.end(); ++it) {
                if (!it.value().isObject())
                    continue;
                QJsonObject param = it.value().toObject();
                QJsonArray keys = param.value("keys").toArray();
                for (int k = 0; k < keys.size(); ++k) {
                    QJsonArray key = keys[k].toArray();
                    key[0] = key[0].toDouble() * fps;
                    keys[k] = key;
                }
                param["keys"] = keys;
                it.value() = param;
            }
            layer["params"] = params;
            layers[i] = layer;
        }
    }
    return m_timeline->addGraphic(layers, frame, frames, json.value("name").toString());
}
