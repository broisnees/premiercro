#include "presetlibrary.h"
#include "apppaths.h"

#include "colorlut.h"
#include "compositor.h"

#include "effects.h"
#include "timeline.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QXmlStreamReader>
#include <cmath>

PresetLibrary::PresetLibrary(Timeline *timeline, const QString &directory, QObject *parent)
    : QObject(parent), m_timeline(timeline),
      m_directory(!directory.isEmpty() ? directory
                  : apppaths::writable(QStandardPaths::GenericDataLocation) + "/a1edit")
{
}

QString PresetLibrary::presetDir() const { return m_directory + "/presets"; }
QString PresetLibrary::templateDir() const { return m_directory + "/templates"; }
QString PresetLibrary::lookDir() const { return m_directory + "/looks"; }

// The Lumetri Presets subfolder a built-in look belongs in, from its
// file name: cinematic-, filmstock-, speedlook- and technical- files, and
// the rest are Creative.
static QString lookFolder(const QString &file)
{
    static const QList<QPair<QString, QString>> folders{{"cinematic-", "Cinematic"}, {"filmstock-", "Filmstocks"},
                                                        {"speedlook-", "SpeedLooks"}, {"technical-", "Technical"}};
    for (const auto &folder : folders)
        if (file.startsWith(folder.first))
            return folder.second;
    return "Creative";
}

static QString cubeTitle(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    for (int i = 0; i < 4 && !file.atEnd(); ++i) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.startsWith("TITLE"))
            return line.mid(5).trimmed().remove('"');
    }
    return {};
}

QVariantList PresetLibrary::looks() const
{
    QVariantList list;
    auto add = [&](const QString &folder, bool builtIn) {
        QDir dir(folder);
        const QStringList files = dir.entryList({"*.cube", "*.CUBE", "*.look", "*.LOOK"}, QDir::Files, QDir::Name);
        for (const QString &file : files) {
            // "teal-and-orange.cube" reads as "Teal And Orange".
            QString name = QFileInfo(file).completeBaseName().replace('-', ' ').replace('_', ' ');
            if (builtIn) {
                QStringList words = name.split(' ', Qt::SkipEmptyParts);
                for (QString &word : words)
                    if (word != "and")
                        word[0] = word[0].toUpper();
                name = words.join(' ');
                // Built-in looks carry their proper name in TITLE.
                if (const QString title = cubeTitle(dir.filePath(file)); !title.isEmpty())
                    name = title;
            }
            list.append(QVariantMap{{"name", name}, {"path", dir.filePath(file)}, {"builtIn", builtIn},
                                    {"folder", builtIn ? lookFolder(file) : QStringLiteral("Creative")}});
        }
    };
    // The built-in looks never change: read their titles once, not on every
    // binding that asks (each title read used to decompress a whole .cube).
    static const QVariantList builtIns = [&] {
        add(":/looks", true);
        return std::exchange(list, {});
    }();
    list = builtIns;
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
        target = QDir(lookDir()).filePath(QString("%1 %2.%3").arg(QFileInfo(source).completeBaseName()).arg(n).arg(QFileInfo(source).suffix()));
    if (!QFile::copy(source, target)) {
        emit message(tr("Couldn't copy %1 into the looks folder.").arg(QFileInfo(source).fileName()));
        return {};
    }
    emit changed();
    emit message(tr("Imported the look %1.").arg(QFileInfo(target).completeBaseName()));
    return target;
}

bool PresetLibrary::saveLumetriCube(const QString &path, const QVariantMap &values, const QVariantMap &strings)
{
    Effect effect = effects::make("lumetri");
    for (auto it = values.begin(); it != values.end(); ++it)
        if (effect.params.contains(it.key()))
            effect.params[it.key()] = Param{it.value().toDouble(), {}};
    for (auto it = strings.begin(); it != strings.end(); ++it)
        effect.strings.insert(it.key(), it.value().toString());
    effect = lumetri::withSections(effect);
    // Basic Correction runs in the shader ahead of the baked table, so the
    // file does both in that order. Vignette and Sharpen aren't color, so
    // a LUT can't carry them.
    ColorParams basic;
    basic.exposure = float(effect.param("exposure", 0));
    basic.contrast = float(effect.param("contrast", 0));
    basic.highlights = float(effect.param("highlights", 0));
    basic.shadows = float(effect.param("shadows", 0));
    basic.whites = float(effect.param("whites", 0));
    basic.blacks = float(effect.param("blacks", 0));
    basic.temperature = float(effect.param("temperature", 0));
    basic.tint = float(effect.param("tint", 0));
    basic.saturation = float(effect.param("saturation", 0));
    basic.vibrance = float(effect.param("vibrance", 0));
    QString error;
    // A .look path saves SpeedGrade's format, anything else a .cube.
    const bool look = QFileInfo(path).suffix().compare("look", Qt::CaseInsensitive) == 0;
    const auto basicFirst = [&](float &r, float &g, float &b) { gradeColor(r, g, b, basic); };
    const bool ok = look ? lumetri::writeLook(path, {&effect}, 0, basicFirst, 33, QFileInfo(path).completeBaseName(), &error)
                         : lumetri::writeCube(path, {&effect}, 0, basicFirst, 33, QFileInfo(path).completeBaseName(), &error);
    emit message(ok ? tr("Saved %1").arg(QFileInfo(path).fileName())
                    : tr("Couldn't save the %1: %2").arg(look ? ".look" : ".cube", error));
    return ok;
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

namespace {

// The built-in audio chains (restoration and speech), as effect lists:
// path "builtin:<key>", effects made from their defaults with these values.
struct BuiltInChain {
    const char *key, *name, *description;
    QList<QPair<const char *, QList<QPair<const char *, double>>>> effects;
};

const QList<BuiltInChain> &builtInChains()
{
    static const QList<BuiltInChain> chains{
        {"enhanceSpeech", QT_TRANSLATE_NOOP("PresetLibrary", "Enhance Speech"),
         QT_TRANSLATE_NOOP("PresetLibrary", "High pass, DeNoise, DeEsser, compressor and limiter: a clean, even voice in one go."),
         {{"highpass", {{"cutoff", 80}, {"slope", 3}}},
          {"denoise", {{"amount", 45}}},
          {"deesser", {{"threshold", -30}, {"reduction", 8}}},
          {"compressor", {{"threshold", -24}, {"ratio", 3}, {"knee", 6}, {"attack", 5}, {"release", 120}, {"autoMakeup", 1}}},
          {"limiter", {{"ceiling", -1}, {"lookahead", 5}, {"release", 80}}}}},
        {"podcastCleanup", QT_TRANSLATE_NOOP("PresetLibrary", "Podcast Cleanup"),
         QT_TRANSLATE_NOOP("PresetLibrary", "Rumble, hum and noise out, mouth clicks and sibilance tamed, levelled for streaming."),
         {{"highpass", {{"cutoff", 70}, {"slope", 3}}},
          {"dehummer", {{"frequency", 2}, {"harmonics", 4}, {"reduction", 30}}},
          {"denoise", {{"amount", 35}}},
          {"mouthDeclick", {}},
          {"deesser", {{"threshold", -32}, {"reduction", 6}}},
          {"compressor", {{"threshold", -22}, {"ratio", 2.5}, {"knee", 8}, {"attack", 8}, {"release", 150}, {"autoMakeup", 1}}},
          {"loudnessMaximizer", {{"threshold", -3}, {"ceiling", -1}, {"release", 200}, {"clip", 10}}}}},
        {"interviewRescue", QT_TRANSLATE_NOOP("PresetLibrary", "Interview Rescue"),
         QT_TRANSLATE_NOOP("PresetLibrary", "For a noisy, roomy location interview: strong noise and reverb reduction, hum out, voice brought forward."),
         {{"highpass", {{"cutoff", 100}, {"slope", 3}}},
          {"dehummer", {{"frequency", 2}, {"harmonics", 6}, {"reduction", 40}, {"track", 1}}},
          {"denoise", {{"amount", 65}}},
          {"dereverb", {{"amount", 50}}},
          {"compressor", {{"threshold", -26}, {"ratio", 3}, {"knee", 6}, {"attack", 5}, {"release", 120}, {"autoMakeup", 1}}}}},
        {"vinylRestore", QT_TRANSLATE_NOOP("PresetLibrary", "Vinyl Restore"),
         QT_TRANSLATE_NOOP("PresetLibrary", "Clicks, crackle, surface hiss and rumble taken out of a record transfer."),
         {{"highpass", {{"cutoff", 25}, {"slope", 3}}},
          {"declick", {{"sensitivity", 60}, {"width", 2}}},
          {"decrackle", {{"sensitivity", 55}}},
          {"dehiss", {{"reduction", 10}, {"frequency", 4000}}}}},
        {"phoneCall", QT_TRANSLATE_NOOP("PresetLibrary", "Phone Call Cleanup"),
         QT_TRANSLATE_NOOP("PresetLibrary", "A recorded call made clearer: the band it carries, its hiss down, the level evened out."),
         {{"highpass", {{"cutoff", 200}, {"slope", 3}}},
          {"lowpass", {{"cutoff", 4000}, {"slope", 3}}},
          {"denoise", {{"amount", 40}}},
          {"compressor", {{"threshold", -28}, {"ratio", 4}, {"knee", 6}, {"attack", 3}, {"release", 100}, {"autoMakeup", 1}}}}},
    };
    return chains;
}

const BuiltInChain *builtInChain(const QString &path)
{
    if (!path.startsWith(QLatin1String("builtin:")))
        return nullptr;
    for (const BuiltInChain &c : builtInChains())
        if (path.mid(8) == QLatin1String(c.key))
            return &c;
    return nullptr;
}

QJsonArray builtInEffects(const BuiltInChain &chain)
{
    QJsonArray list;
    for (const auto &[type, values] : chain.effects) {
        Effect e = effects::make(QString::fromLatin1(type));
        for (const auto &[key, value] : values)
            e.params[QString::fromLatin1(key)] = Param{value, {}};
        list.append(effectToJson(e));
    }
    return list;
}

}

QVariantList PresetLibrary::builtInPresets() const
{
    QVariantList list;
    for (const BuiltInChain &chain : builtInChains()) {
        QStringList names;
        for (const auto &effect : chain.effects)
            if (const EffectDef *def = effects::find(QString::fromLatin1(effect.first)))
                names.append(def->name);
        list.append(QVariantMap{{"name", QCoreApplication::translate("PresetLibrary", chain.name)},
                                {"path", QStringLiteral("builtin:") + QLatin1String(chain.key)}, {"video", false}, {"effects", names},
                                {"source", QString()}, {"type", QStringLiteral("scale")}, {"builtIn", true},
                                {"description", QCoreApplication::translate("PresetLibrary", chain.description)}});
    }
    return list;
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
                                {"source", json.value("source").toString()},
                                {"type", json.value("type").toString("in")}, {"description", json.value("description").toString()}});
    }
    std::sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("name").toString().localeAwareCompare(b.toMap().value("name").toString()) < 0;
    });
    return list;
}

QVariantList PresetLibrary::templates() const
{
    QVariantList list;
    QStringList directories{QStringLiteral(":/templates"), templateDir()};
    const QStringList folders = templateFolders();
    directories += folders;
    for (const QString &directory : std::as_const(directories)) {
        const bool local = folders.contains(directory);
        // Local folders are read in place with their subfolders (three deep
        // at most, a couple of thousand files, so a folder picked by mistake
        // can't stall the panels), exported .pgt files too; anything without
        // layers isn't a template.
        QStringList files;
        QStringList level{directory};
        for (int depth = 0; !level.isEmpty() && files.size() < 2000 && depth <= (local ? 3 : 0); ++depth) {
            QStringList next;
            for (const QString &folder : std::as_const(level)) {
                const QDir dir(folder);
                for (const QFileInfo &file : dir.entryInfoList(local ? QStringList{"*.json", "*.pgt"} : QStringList{"*.json"}, QDir::Files, QDir::Name))
                    files.append(file.filePath());
                if (local && next.size() < 400)
                    for (const QFileInfo &sub : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
                        next.append(sub.filePath());
            }
            level = next;
        }
        for (const QString &path : std::as_const(files)) {
            const QJsonObject json = readJson(path);
            if (local && json.value("layers").toArray().isEmpty())
                continue;
            list.append(QVariantMap{{"name", json.value("name").toString(QFileInfo(path).completeBaseName())},
                                    {"path", path}, {"builtIn", path.startsWith(":")},
                                    {"description", json.value("description").toString()},
                                    {"seconds", json.value("seconds").toDouble(5)},
                                    {"folder", local ? directory : QString()}});
        }
    }
    return list;
}

QString PresetLibrary::templateFoldersFile() const { return m_directory + "/template-folders.json"; }

QStringList PresetLibrary::templateFolders() const
{
    QStringList folders;
    for (const QJsonValue v : readJson(templateFoldersFile()).value("folders").toArray())
        if (QFileInfo(v.toString()).isDir())
            folders.append(v.toString());
    return folders;
}

bool PresetLibrary::addTemplateFolder(const QString &folder)
{
    const QString path = QDir::cleanPath(QFileInfo(folder.startsWith("file:") ? QUrl(folder).toLocalFile() : folder).absoluteFilePath());
    QStringList folders = templateFolders();
    if (!QFileInfo(path).isDir() || folders.contains(path) || path == templateDir())
        return false;
    folders.append(path);
    if (!writeJson(templateFoldersFile(), QJsonObject{{"folders", QJsonArray::fromStringList(folders)}}))
        return false;
    emit changed();
    return true;
}

bool PresetLibrary::removeTemplateFolder(const QString &folder)
{
    QStringList folders = templateFolders();
    if (!folders.removeOne(folder))
        return false;
    writeJson(templateFoldersFile(), QJsonObject{{"folders", QJsonArray::fromStringList(folders)}});
    emit changed();
    return true;
}

bool PresetLibrary::savePreset(const QString &name, int clipId, const QVariantList &indexes,
                               const QString &type, const QString &description)
{
    QJsonArray list = m_timeline->effectsJson(clipId, indexes);
    if (list.isEmpty())
        return false;
    QJsonObject json{{"name", name}, {"kind", "effects"}, {"effects", list},
                     {"type", type == "in" || type == "out" ? type : "scale"},
                     {"span", m_timeline->keySpan(clipId)}};
    if (!description.trimmed().isEmpty())
        json.insert("description", description.trimmed());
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
    if (const BuiltInChain *chain = builtInChain(path))
        return m_timeline->applyEffects(clipIds, builtInEffects(*chain),
                                        tr("Apply %1").arg(QCoreApplication::translate("PresetLibrary", chain->name)), "scale", 0);
    // Presets from before types kept their keys from the In Point.
    const QJsonObject json = readJson(path);
    return m_timeline->applyEffects(clipIds, json.value("effects").toArray(), tr("Apply %1").arg(json.value("name").toString()),
                                    json.value("type").toString("in"), json.value("span").toDouble());
}

bool PresetLibrary::applyLook(const QString &path, const QVariantList &clipIds)
{
    // A Lumetri Color with the look in its Creative section, as Premiere's
    // Lumetri Presets apply.
    Effect lumetri = effects::make("lumetri");
    lumetri.strings["look"] = path;
    QString name = QFileInfo(path).completeBaseName();
    for (const QVariant &look : looks())
        if (look.toMap().value("path").toString() == path)
            name = look.toMap().value("name").toString();
    return m_timeline->applyEffects(clipIds, QJsonArray{effectToJson(lumetri)}, tr("Apply %1").arg(name));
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

namespace {
QJsonArray scaleKeyTimes(QJsonArray layers, double factor);
}

int PresetLibrary::insertTemplate(const QString &path, qint64 frame)
{
    const QJsonObject json = readJson(path);
    const double fps = m_timeline->fps();
    const qint64 frames = std::llround(json.value("seconds").toDouble(5) * fps);
    QJsonArray layers = json.value("layers").toArray();
    // Built-in and exported templates time their keyframes in seconds so
    // they play the same at any frame rate.
    if (json.value("keySeconds").toBool())
        layers = scaleKeyTimes(layers, fps);
    return m_timeline->addGraphic(layers, frame, frames, json.value("name").toString());
}

QString PresetLibrary::templateThumbnail(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists())
        return {};
    const TimelineState &sequence = m_timeline->state();
    const QSize size = QSize(std::max(16, sequence.width), std::max(16, sequence.height)).scaled(320, 180, Qt::KeepAspectRatio);
    const QString dir = apppaths::writable(QStandardPaths::GenericCacheLocation) + "/a1edit/template-thumbs";
    const QString key = QString::number(qHash(path + "|" + info.lastModified().toString(Qt::ISODateWithMs) + "|"
                                              + QString::number(size.width()) + "x" + QString::number(size.height())), 16);
    const QString file = dir + "/" + key + ".png";
    if (QFileInfo::exists(file))
        return QUrl::fromLocalFile(file).toString();
    const QJsonObject json = readJson(path);
    const double fps = sequence.fps() > 0 ? sequence.fps() : 30;
    const qint64 frames = std::max<qint64>(1, std::llround(json.value("seconds").toDouble(5) * fps));
    QJsonArray layers = json.value("layers").toArray();
    if (json.value("keySeconds").toBool())
        layers = scaleKeyTimes(layers, fps);
    // The graphic alone on a sequence of the same shape, two thirds in
    // (after most templates have animated on, before they leave).
    TimelineState state = TimelineState::makeDefault(1, 0);
    state.width = sequence.width;
    state.height = sequence.height;
    state.fpsNum = sequence.fpsNum;
    state.fpsDen = sequence.fpsDen;
    const int id = state.placeTitle(0, 0, frames, QString());
    Clip *clip = state.find(id);
    if (!clip)
        return {};
    clip->effects.removeIf([](const Effect &e) { return effects::isLayer(e.type); });
    int at = 0;
    for (const QJsonValue value : layers) {
        const Effect effect = effectFromJson(value.toObject());
        if (effects::isLayer(effect.type))
            clip->effects.insert(at++, effect);
    }
    Compositor compositor(RenderOptions{false});
    const QImage graphic = Compositor::flatten(compositor.layers(state, frames * 2 / 3, double(size.width()) / std::max(1, state.width)), size);
    QDir().mkpath(dir);
    if (graphic.isNull() || !graphic.save(file))
        return {};
    return QUrl::fromLocalFile(file).toString();
}

bool PresetLibrary::deleteTemplate(const QString &path)
{
    // Templates in local folders stay where they are: remove the folder instead.
    const bool ok = !path.startsWith(":") && QFileInfo(path).absolutePath() == QFileInfo(templateDir()).absoluteFilePath() && QFile::remove(path);
    emit changed();
    return ok;
}

namespace {
// Keyframe times in a template's layers, scaled (frames to seconds or back).
QJsonArray scaleKeyTimes(QJsonArray layers, double factor)
{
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
                key[0] = key[0].toDouble() * factor;
                // Handle speeds are per frame, so they scale the other way.
                if (key.size() >= 8) {
                    key[3] = key[3].toDouble() / factor;
                    key[5] = key[5].toDouble() / factor;
                }
                keys[k] = key;
            }
            param["keys"] = keys;
            it.value() = param;
        }
        layer["params"] = params;
        layers[i] = layer;
    }
    return layers;
}
}

bool PresetLibrary::exportTemplate(const QString &path, int clipId)
{
    const QVariantMap clip = m_timeline->clip(clipId);
    if (clip.value("kind").toString() != "title") {
        emit message(tr("Select a graphic to export it as a template."));
        return false;
    }
    const double fps = qMax(1.0, m_timeline->fps());
    const QJsonArray layers = m_timeline->effectsJson(clipId, {});
    QJsonArray fonts;
    for (const QJsonValue layer : layers) {
        const QJsonObject o = layer.toObject();
        if (o.value("type").toString() == "text") {
            const QString font = o.value("strings").toObject().value("font").toString("Noto Sans");
            if (!fonts.contains(font))
                fonts.append(font);
        }
    }
    const QJsonObject json{{"name", QFileInfo(path).completeBaseName()}, {"kind", "graphic"},
                           {"format", "a1edit-graphics-template"}, {"version", 1},
                           {"description", clip.value("name").toString()},
                           {"seconds", clip.value("length").toDouble() / fps}, {"keySeconds", true},
                           {"fonts", fonts}, {"layers", scaleKeyTimes(layers, 1.0 / fps)}};
    if (!writeJson(path, json)) {
        emit message(tr("Couldn't write %1").arg(QFileInfo(path).fileName()));
        return false;
    }
    emit message(tr("Exported %1").arg(QFileInfo(path).fileName()));
    return true;
}

QString PresetLibrary::installTemplate(const QString &path)
{
    if (path.endsWith(".mogrt", Qt::CaseInsensitive)) {
        emit message(tr("Adobe .mogrt templates hold After Effects projects, which A1Edit can't play."));
        return {};
    }
    QJsonObject json = readJson(path);
    const QJsonArray layers = json.value("layers").toArray();
    bool anyLayer = false;
    for (const QJsonValue layer : layers)
        anyLayer |= effects::isLayer(layer.toObject().value("type").toString());
    if (!anyLayer) {
        emit message(tr("%1 isn't a graphics template.").arg(QFileInfo(path).fileName()));
        return {};
    }
    const QString name = json.value("name").toString(QFileInfo(path).completeBaseName());
    json["name"] = name;
    json["kind"] = "graphic";
    const QString target = fileNameFor(templateDir(), name);
    if (!writeJson(target, json)) {
        emit message(tr("Couldn't install %1").arg(name));
        return {};
    }
    // Fonts the template asks for that this system lacks fall back quietly
    // when drawn; say so now.
    QStringList missing;
    const QStringList families = QFontDatabase::families();
    for (const QJsonValue font : json.value("fonts").toArray())
        if (!families.contains(font.toString()))
            missing.append(font.toString());
    emit changed();
    emit message(missing.isEmpty() ? tr("Installed template %1").arg(name)
                                   : tr("Installed template %1 (missing fonts: %2)").arg(name, missing.join(", ")));
    return target;
}

// ---- Custom bins ---------------------------------------------------------------
// Premiere's Effects panel lets me gather effects, transitions and presets
// I use into bins of my own; they live beside the presets, not in a project.

QString PresetLibrary::customBinsFile() const { return m_directory + "/custom-bins.json"; }

QVariantList PresetLibrary::customBins() const
{
    QVariantList list;
    for (const QJsonValue bin : readJson(customBinsFile()).value("bins").toArray()) {
        const QJsonObject o = bin.toObject();
        list.append(QVariantMap{{"name", o.value("name").toString()}, {"items", o.value("items").toArray().toVariantList()}});
    }
    return list;
}

bool PresetLibrary::writeCustomBins(const QJsonArray &bins)
{
    if (!writeJson(customBinsFile(), QJsonObject{{"bins", bins}}))
        return false;
    emit changed();
    return true;
}

int PresetLibrary::newCustomBin(const QString &name)
{
    QJsonArray bins = readJson(customBinsFile()).value("bins").toArray();
    QString base = name.trimmed().isEmpty() ? tr("Custom Bin") : name.trimmed().left(80);
    QString unique = base;
    for (int i = 2;; ++i) {
        bool taken = false;
        for (const QJsonValue bin : bins)
            taken |= bin.toObject().value("name").toString() == unique;
        if (!taken)
            break;
        unique = QString("%1 %2").arg(base).arg(i, 2, 10, QChar('0'));
    }
    bins.append(QJsonObject{{"name", unique}, {"items", QJsonArray()}});
    return writeCustomBins(bins) ? int(bins.size()) - 1 : -1;
}

bool PresetLibrary::renameCustomBin(int bin, const QString &name)
{
    QJsonArray bins = readJson(customBinsFile()).value("bins").toArray();
    if (bin < 0 || bin >= bins.size() || name.trimmed().isEmpty())
        return false;
    QJsonObject o = bins[bin].toObject();
    o["name"] = name.trimmed().left(80);
    bins[bin] = o;
    return writeCustomBins(bins);
}

bool PresetLibrary::deleteCustomBin(int bin)
{
    QJsonArray bins = readJson(customBinsFile()).value("bins").toArray();
    if (bin < 0 || bin >= bins.size())
        return false;
    bins.removeAt(bin);
    return writeCustomBins(bins);
}

bool PresetLibrary::addToCustomBin(int bin, const QString &key)
{
    QJsonArray bins = readJson(customBinsFile()).value("bins").toArray();
    static const QRegularExpression valid("^[etp]:.+$");
    if (bin < 0 || bin >= bins.size() || !valid.match(key).hasMatch())
        return false;
    QJsonObject o = bins[bin].toObject();
    QJsonArray items = o.value("items").toArray();
    if (items.contains(key))
        return false;
    items.append(key);
    o["items"] = items;
    bins[bin] = o;
    return writeCustomBins(bins);
}

bool PresetLibrary::removeFromCustomBin(int bin, const QString &key)
{
    QJsonArray bins = readJson(customBinsFile()).value("bins").toArray();
    if (bin < 0 || bin >= bins.size())
        return false;
    QJsonObject o = bins[bin].toObject();
    QJsonArray items = o.value("items").toArray();
    for (int i = 0; i < items.size(); ++i)
        if (items[i].toString() == key) {
            items.removeAt(i);
            o["items"] = items;
            bins[bin] = o;
            return writeCustomBins(bins);
        }
    return false;
}

// ---- Premiere .prfpst -------------------------------------------------------------
//
// A .prfpst is Premiere's XML project serialization cut down to filters:
// <FilterPreset>s hold a component (<VideoFilterComponent> and friends) with
// a <MatchName> and <Param Index="n" ObjectRef="id"/> references; the params
// themselves are elements elsewhere with that ObjectID, carrying <Name>,
// <StartKeyframe> ("ticks,value,...") or <CurrentValue>, and <Keyframes>
// ("ticks,value,...;ticks,value,..."). Premiere's clock has 254016000000
// ticks a second.

namespace {

constexpr double kTicksPerSecond = 254016000000.0;

struct ParamValue {
    QString name;
    double value = 0;
    bool hasValue = false;
    QString text; // points ("0.5:0.5") and colors
    QVector<QPair<double, double>> keys; // seconds, value
};

double firstNumber(const QString &text, bool *ok)
{
    // StartKeyframe looks like "-91445760000000000,15.,0,0,0,0,0,0": the
    // value is the second field.
    const QStringList parts = text.split(',');
    const QString field = parts.size() > 1 ? parts[1] : parts.value(0);
    return field.trimmed().toDouble(ok);
}

}

QList<PresetLibrary::Imported> PresetLibrary::parsePremierePresets(const QByteArray &xml, double fps)
{
    Q_UNUSED(fps)
    // Pass 1: every element with an ObjectID, as name and value.
    QHash<QString, ParamValue> params;
    struct Component { QString match; QString display; QStringList refs; };
    struct Preset { QString name; QStringList componentRefs; };
    QHash<QString, Component> components;
    QList<Preset> presetList;

    QXmlStreamReader reader(xml);
    QStringList idStack;
    QStringList nameStack;
    QString currentPresetName;
    Preset *currentPreset = nullptr;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement()) {
            const QString element = reader.name().toString();
            const QString id = reader.attributes().value("ObjectID").toString();
            const QString ref = reader.attributes().value("ObjectRef").toString();
            idStack.append(id);
            nameStack.append(element);
            // A preset item wraps a FilterPreset; either alone starts one.
            const bool insideItem = nameStack.mid(0, nameStack.size() - 1).contains("PresetFilterPresetItem");
            if (element == "PresetFilterPresetItem" || (element == "FilterPreset" && !insideItem)) {
                presetList.append({reader.attributes().value("PresetName").toString(), {}});
                currentPreset = &presetList.last();
            }
            // Find the nearest enclosing object id for leaf values.
            QString owner;
            for (int i = idStack.size() - 1; i >= 0; --i)
                if (!idStack[i].isEmpty()) {
                    owner = idStack[i];
                    break;
                }
            if (element == "Param" && !ref.isEmpty() && !owner.isEmpty())
                components[owner].refs.append(ref);
            if ((element == "FilterComponent" || element == "Component" || element.endsWith("FilterComponent")) && !ref.isEmpty()
                && currentPreset)
                currentPreset->componentRefs.append(ref);
            if (element == "MatchName" && !owner.isEmpty())
                components[owner].match = reader.readElementText(), idStack.removeLast(), nameStack.removeLast();
            else if (element == "DisplayName" && !owner.isEmpty())
                components[owner].display = reader.readElementText(), idStack.removeLast(), nameStack.removeLast();
            else if (element == "Name" && !owner.isEmpty() && !params[owner].hasValue && params[owner].name.isEmpty()) {
                params[owner].name = reader.readElementText();
                idStack.removeLast();
                nameStack.removeLast();
                if (currentPreset && currentPreset->name.isEmpty() && nameStack.contains("FilterPreset"))
                    currentPreset->name = params[owner].name;
            } else if ((element == "StartKeyframe" || element == "CurrentValue") && !owner.isEmpty()) {
                const QString text = reader.readElementText();
                idStack.removeLast();
                nameStack.removeLast();
                bool ok = false;
                const double v = element == "CurrentValue" ? text.toDouble(&ok) : firstNumber(text, &ok);
                ParamValue &p = params[owner];
                if (ok) {
                    p.value = v;
                    p.hasValue = true;
                } else {
                    const QStringList parts = text.split(',');
                    p.text = element == "CurrentValue" ? text : parts.value(1);
                }
            } else if (element == "Keyframes" && !owner.isEmpty()) {
                const QString text = reader.readElementText();
                idStack.removeLast();
                nameStack.removeLast();
                for (const QString &key : text.split(';', Qt::SkipEmptyParts)) {
                    const QStringList parts = key.split(',');
                    bool tOk = false, vOk = false;
                    const double ticks = parts.value(0).toDouble(&tOk);
                    const double v = parts.value(1).toDouble(&vOk);
                    if (tOk && vOk)
                        params[owner].keys.append({ticks / kTicksPerSecond, v});
                }
            }
        } else if (reader.isEndElement() && !idStack.isEmpty()) {
            idStack.removeLast();
            nameStack.removeLast();
        }
    }

    // Pass 2: map Premiere's effects (by match name) and params (by name).
    struct Mapping { QString type; QHash<QString, QPair<QString, double>> params; }; // name -> (our key, scale)
    const QHash<QString, Mapping> mappings{
        {"AE.ADBE Motion", {"motion", {{"Scale", {"scale", 1}}, {"Scale Width", {"scaleWidth", 1}},
                                       {"Rotation", {"rotation", 1}}, {"Uniform Scale", {"uniform", 1}}}}},
        {"AE.ADBE Opacity", {"opacity", {{"Opacity", {"opacity", 1}}, {"Blend Mode", {"blend", 1}}}}},
        {"AE.ADBE Gaussian Blur 2", {"blur", {{"Blurriness", {"blurriness", 1}}}}},
        {"AE.ADBE Gaussian Blur", {"blur", {{"Blurriness", {"blurriness", 1}}}}},
        {"AE.ADBE Crop", {"crop", {{"Left", {"left", 1}}, {"Top", {"top", 1}}, {"Right", {"right", 1}}, {"Bottom", {"bottom", 1}}}}},
        {"AE.ADBE Tint", {"tint", {{"Amount to Tint", {"amount", 1}}}}},
        {"AE.ADBE Black&White", {"bw", {}}},
        {"AE.ADBE Invert", {"invert", {}}},
        {"AE.ADBE Brightness & Contrast 2", {"brightness", {{"Brightness", {"brightness", 1}}, {"Contrast", {"contrast", 1}}}}},
        {"AE.ADBE Mosaic", {"mosaic", {{"Horizontal Blocks", {"horizontal", 1}}, {"Vertical Blocks", {"vertical", 1}}}}},
        {"AE.ADBE Sharpen", {"sharpen", {{"Sharpen Amount", {"amount", 1}}}}},
        {"AE.ADBE Horizontal Flip", {"flipH", {}}},
        {"AE.ADBE Vertical Flip", {"flipV", {}}},
        {"AE.ADBE Gamma Correction", {"gamma", {{"Gamma", {"gamma", 1}}}}},
        {"AE.ADBE Lumetri", {"lumetri", {{"Exposure", {"exposure", 1}}, {"Contrast", {"contrast", 1}},
                                         {"Highlights", {"highlights", 1}}, {"Shadows", {"shadows", 1}},
                                         {"Whites", {"whites", 1}}, {"Blacks", {"blacks", 1}},
                                         {"Temperature", {"temperature", 1}}, {"Tint", {"tint", 1}},
                                         {"Saturation", {"saturation", 1}}, {"Vibrance", {"vibrance", 1}}}}},
        {"AE.ADBE Ultra Key", {"ultraKey", {}}},
        {"audio.Volume", {"volume", {{"Level", {"level", 1}}}}},
        {"audio.Balance", {"panner", {{"Balance", {"pan", 1}}}}},
    };

    QList<Imported> result;
    for (const Preset &preset : presetList) {
        Imported imported;
        imported.name = preset.name.isEmpty() ? QStringLiteral("Imported Preset") : preset.name;
        QStringList refs = preset.componentRefs;
        if (refs.isEmpty()) // some files list components only by containment
            for (auto it = components.begin(); it != components.end(); ++it)
                if (!it->match.isEmpty())
                    refs.append(it.key());
        for (const QString &ref : refs) {
            const Component component = components.value(ref);
            if (component.match.isEmpty())
                continue;
            const auto mapping = mappings.find(component.match);
            if (mapping == mappings.end()) {
                imported.skipped.append(component.display.isEmpty() ? component.match : component.display);
                continue;
            }
            Effect effect = effects::make(mapping->type);
            for (const QString &paramRef : component.refs) {
                const ParamValue p = params.value(paramRef);
                if (component.match == "AE.ADBE Motion" && (p.name == "Position" || p.name == "Anchor Point")) {
                    // Points are fractions of the frame; ours are pixel offsets
                    // from the center, filled in when applied. Keep centered.
                    continue;
                }
                const auto target = mapping->params.find(p.name);
                if (target == mapping->params.end() || !p.hasValue)
                    continue;
                Param &param = effect.params[target->first];
                param.value = p.value * target->second;
                for (const auto &[seconds, value] : p.keys)
                    param.keys.append({seconds * fps, value * target->second, 0});
            }
            imported.effects.append(effectToJson(effect));
        }
        if (!imported.effects.isEmpty() || !imported.skipped.isEmpty())
            result.append(imported);
    }
    return result;
}

bool PresetLibrary::exportPresetPack(const QString &path, const QStringList &presetPaths)
{
    QStringList files = presetPaths;
    if (files.isEmpty())
        for (const QVariant &preset : presets())
            files.append(preset.toMap().value("path").toString());
    QJsonArray list;
    for (const QString &file : files) {
        const QJsonObject json = readJson(file);
        if (!json.value("effects").toArray().isEmpty())
            list.append(json);
    }
    if (list.isEmpty()) {
        emit message(tr("There are no effect presets to export."));
        return false;
    }
    if (!writeJson(path, QJsonObject{{"format", "a1edit-presets"}, {"version", 1}, {"presets", list}})) {
        emit message(tr("Couldn't write %1.").arg(QFileInfo(path).fileName()));
        return false;
    }
    emit message(tr("Exported %n preset(s) to %1.", "", int(list.size())).arg(QFileInfo(path).fileName()));
    return true;
}

QString PresetLibrary::importPresetPack(const QString &path)
{
    const QJsonObject pack = readJson(path);
    if (pack.value("format").toString() != "a1edit-presets")
        return tr("%1 isn't a preset pack.").arg(QFileInfo(path).fileName());
    int saved = 0;
    for (const QJsonValue value : pack.value("presets").toArray()) {
        QJsonObject preset = value.toObject();
        // Effects A1Edit doesn't know (from a newer version) are dropped;
        // a preset left with none isn't saved.
        QJsonArray effects;
        for (const QJsonValue effect : preset.value("effects").toArray())
            if (effects::find(effect.toObject().value("type").toString()))
                effects.append(effect);
        const QString name = preset.value("name").toString().trimmed();
        if (effects.isEmpty() || name.isEmpty())
            continue;
        preset.insert("effects", effects);
        preset.insert("kind", "effects");
        if (writeJson(fileNameFor(presetDir(), name), preset))
            ++saved;
    }
    emit changed();
    const QString report = tr("Imported %n preset(s) from %1.", "", saved).arg(QFileInfo(path).fileName());
    emit message(report);
    return report;
}

QString PresetLibrary::importPremierePresets(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return tr("Couldn't open %1.").arg(QFileInfo(path).fileName());
    if (file.peek(64).trimmed().startsWith('{')) {
        file.close();
        return importPresetPack(path);
    }
    const QList<Imported> list = parsePremierePresets(file.readAll(), m_timeline ? m_timeline->fps() : 30);
    int saved = 0;
    QStringList skipped;
    for (const Imported &item : list) {
        if (!item.effects.isEmpty()) {
            writeJson(fileNameFor(presetDir(), item.name),
                      QJsonObject{{"name", item.name}, {"kind", "effects"}, {"source", "Premiere Pro"}, {"effects", item.effects}});
            ++saved;
        }
        skipped += item.skipped;
    }
    skipped.removeDuplicates();
    emit changed();
    QString report = tr("Imported %n preset(s) from %1.", "", saved).arg(QFileInfo(path).fileName());
    if (!skipped.isEmpty())
        report += " " + tr("Not supported yet: %1.").arg(skipped.join(", "));
    emit message(report);
    return report;
}
