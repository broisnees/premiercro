#include "keymap.h"

#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QRegularExpression>

Keymap::Keymap(const QString &file, QObject *parent)
    : QObject(parent),
      m_file(file.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
                                  + "/premiercro/keyboard.json"
                            : file)
{
    load();
}

static QString normalize(const QString &sequence)
{
    return QKeySequence::fromString(sequence, QKeySequence::PortableText).toString(QKeySequence::PortableText);
}

void Keymap::load()
{
    m_preset = defaultPresetName();
    QFile file(m_file);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    m_preset = object.contains("__preset") ? object.value("__preset").toString()
                                           : object.isEmpty() ? defaultPresetName() : QString();
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (it.key().startsWith("__"))
            continue;
        QStringList keys;
        for (const QJsonValue value : it.value().toArray())
            keys.append(normalize(value.toString()));
        m_overrides.insert(it.key(), keys);
    }
}

void Keymap::save()
{
    QJsonObject object;
    for (const Command &command : m_commands)
        if (command.keys != command.defaults)
            object.insert(command.id, QJsonArray::fromStringList(command.keys));
    if (!m_preset.isEmpty())
        object.insert("__preset", m_preset);
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile file(m_file);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(object).toJson());
        file.commit();
    }
}

int Keymap::indexOf(const QString &id) const
{
    for (int i = 0; i < m_commands.size(); ++i)
        if (m_commands[i].id == id)
            return i;
    return -1;
}

void Keymap::defineAll(const QVariantList &list)
{
    QSignalBlocker blocker(this);
    for (const QVariant &entry : list) {
        const QVariantMap map = entry.toMap();
        define(map.value("id").toString(), map.value("label").toString(), map.value("category").toString(),
               map.value("keys").toStringList());
    }
    blocker.unblock();
    emit changed();
}

void Keymap::define(const QString &id, const QString &label, const QString &category, const QStringList &defaults)
{
    QStringList normalized;
    for (const QString &key : defaults)
        normalized.append(normalize(key));
    Command command{id, label, category, normalized, m_overrides.value(id, normalized)};
    const int index = indexOf(id);
    if (index >= 0)
        m_commands[index] = command;
    else
        m_commands.append(command);
    emit changed();
}

QVariantList Keymap::bindings() const
{
    QVariantList list;
    for (const Command &command : m_commands)
        for (const QString &key : command.keys)
            if (!key.isEmpty())
                list.append(QVariantMap{{"id", command.id}, {"sequence", key}});
    return list;
}

QVariantList Keymap::commands() const
{
    QVariantList list;
    for (const Command &command : m_commands) {
        QStringList shown;
        for (const QString &key : command.keys)
            shown.append(nativeText(key));
        list.append(QVariantMap{{"id", command.id}, {"label", command.label}, {"category", command.category},
                                {"keys", command.keys}, {"display", shown}, {"defaults", command.defaults},
                                {"modified", command.keys != command.defaults}});
    }
    return list;
}

QStringList Keymap::keys(const QString &id) const
{
    const int index = indexOf(id);
    return index >= 0 ? m_commands[index].keys : QStringList();
}

QString Keymap::shortcutText(const QString &id) const
{
    const QStringList list = keys(id);
    return list.isEmpty() ? QString() : nativeText(list.first());
}

QString Keymap::labelFor(const QString &id) const
{
    const int index = indexOf(id);
    return index >= 0 ? m_commands[index].label : QString();
}

QString Keymap::commandFor(const QString &sequence) const
{
    const QString key = normalize(sequence);
    for (const Command &command : m_commands)
        if (command.keys.contains(key))
            return command.id;
    return {};
}

void Keymap::setKeys(const QString &id, const QStringList &keys)
{
    const int index = indexOf(id);
    if (index < 0)
        return;
    QStringList normalized;
    for (const QString &key : keys)
        if (!key.isEmpty() && !normalized.contains(normalize(key)))
            normalized.append(normalize(key));
    m_commands[index].keys = normalized;
    m_preset.clear();
    save();
    emit changed();
}

QString Keymap::scopeOf(const QString &id)
{
    return id.startsWith(QLatin1String("panel.")) ? id.section('.', 1, 1) : QString();
}

QString Keymap::conflictFor(const QString &id, const QString &sequence) const
{
    const QString key = normalize(sequence), scope = scopeOf(id);
    for (const Command &command : m_commands)
        if (command.id != id && scopeOf(command.id) == scope && command.keys.contains(key))
            return command.id;
    return {};
}

QString Keymap::listText() const
{
    QString text;
    for (const Command &command : m_commands) {
        QStringList shown;
        for (const QString &key : command.keys)
            shown.append(nativeText(key));
        text += command.category + '\t' + command.label + '\t' + shown.join(QLatin1String(", ")) + '\n';
    }
    return text;
}

void Keymap::copyText(const QString &text)
{
    QGuiApplication::clipboard()->setText(text);
}

int Keymap::keyboardModifiers()
{
    return int(QGuiApplication::queryKeyboardModifiers());
}

void Keymap::addKey(const QString &id, const QString &sequence)
{
    const QString key = normalize(sequence);
    if (key.isEmpty() || indexOf(id) < 0)
        return;
    // A key does one thing in its scope: take it from whatever had it there.
    const QString scope = scopeOf(id);
    for (Command &command : m_commands)
        if (scopeOf(command.id) == scope)
            command.keys.removeAll(key);
    m_commands[indexOf(id)].keys.append(key);
    m_preset.clear();
    save();
    emit changed();
}

void Keymap::removeKey(const QString &id, const QString &sequence)
{
    const int index = indexOf(id);
    if (index < 0)
        return;
    m_commands[index].keys.removeAll(normalize(sequence));
    m_preset.clear();
    save();
    emit changed();
}

void Keymap::resetCommand(const QString &id)
{
    const int index = indexOf(id);
    if (index < 0)
        return;
    m_commands[index].keys = m_commands[index].defaults;
    m_preset.clear();
    save();
    emit changed();
}

void Keymap::resetAll()
{
    for (Command &command : m_commands)
        command.keys = command.defaults;
    m_preset = defaultPresetName();
    save();
    emit changed();
}

QString Keymap::sequenceFor(int key, int modifiers)
{
    if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta
        || key == Qt::Key_unknown || key == 0)
        return {};
    // Shift is part of the character for symbols like "?" and "+".
    Qt::KeyboardModifiers mods = Qt::KeyboardModifiers(modifiers) & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    if (key >= Qt::Key_Exclam && key <= Qt::Key_AsciiTilde && !(key >= Qt::Key_A && key <= Qt::Key_Z)
        && !(key >= Qt::Key_0 && key <= Qt::Key_9))
        mods &= ~Qt::ShiftModifier;
    return QKeySequence(QKeyCombination(mods, Qt::Key(key))).toString(QKeySequence::PortableText);
}

QString Keymap::nativeText(const QString &sequence)
{
    return QKeySequence::fromString(sequence, QKeySequence::PortableText).toString(QKeySequence::NativeText);
}

QString Keymap::defaultPresetName()
{
    return tr("Premiere Pro Default");
}

QString Keymap::presetDirectory() const
{
    return QFileInfo(m_file).absolutePath() + "/keyboard-presets";
}

// Names become file names; anything a file system could trip on goes.
QString Keymap::presetFile(const QString &name) const
{
    QString safe = name.trimmed();
    safe.replace(QRegularExpression(R"([/\\:*?"<>|])"), "_");
    return presetDirectory() + "/" + safe + ".json";
}

// The other built-in layouts Premiere ships: Avid Media Composer and Final
// Cut Pro 7, as changes from Premiere's own keys (apply() starts from those
// and takes each key away from whatever else held it).
static const QList<QPair<QString, QJsonObject>> &builtinPresets()
{
    static const QList<QPair<QString, QJsonObject>> list = [] {
        auto keys = [](std::initializer_list<std::pair<const char *, QStringList>> pairs) {
            QJsonObject object;
            for (const auto &[id, list] : pairs)
                object.insert(QString::fromLatin1(id), QJsonArray::fromStringList(list));
            return object;
        };
        return QList<QPair<QString, QJsonObject>>{
            {QStringLiteral("Avid Media Composer"),
             keys({{"markers.in", {"I", "E"}},
                   {"markers.out", {"O", "R"}},
                   {"markers.clip", {"T"}},
                   {"markers.clearIn", {"D"}},
                   {"markers.clearOut", {"F"}},
                   {"markers.clearInOut", {"G"}},
                   {"markers.goIn", {"Q"}},
                   {"markers.goOut", {"W"}},
                   {"clip.insert", {"V"}},
                   {"clip.overwrite", {"B"}},
                   {"sequence.lift", {"Z"}},
                   {"sequence.extract", {"X"}},
                   {"sequence.addEdit", {"H"}},
                   {"play.toggle", {"Space", "5"}},
                   {"play.stepBack", {"Left", "3"}},
                   {"play.stepForward", {"Right", "4"}},
                   {"sequence.matchFrame", {"N"}},
                   {"tool.select", {"Shift+V"}},
                   {"tool.razor", {"Shift+C"}},
                   {"tool.ripple", {"Shift+B"}},
                   {"tool.roll", {"Shift+N"}},
                   {"tool.slip", {"Shift+Y"}},
                   {"tool.trackForward", {"Shift+A"}},
                   {"tool.trackBackward", {}},
                   {"tool.zoom", {"Shift+Z"}},
                   {"edit.undo", {"Ctrl+Z"}}})},
            {QStringLiteral("Final Cut Pro 7"),
             keys({{"tool.select", {"A"}},
                   {"tool.trackForward", {"T"}},
                   {"tool.trackBackward", {"Shift+T"}},
                   {"tool.roll", {"R"}},
                   {"tool.ripple", {"Shift+R"}},
                   {"tool.razor", {"B"}},
                   {"tool.slip", {"S"}},
                   {"tool.slide", {"Shift+S"}},
                   {"tool.pen", {"P"}},
                   {"tool.hand", {"H"}},
                   {"tool.zoom", {"Z"}},
                   {"tool.rateStretch", {}},
                   {"clip.insert", {"F9"}},
                   {"clip.overwrite", {"F10"}},
                   {"sequence.addEdit", {"Ctrl+V"}},
                   {"sequence.snap", {"N"}},
                   {"sequence.linkedSelection", {"Shift+L"}},
                   {"sequence.matchFrame", {"F"}},
                   {"sequence.renderEffectsInOut", {"Ctrl+R"}},
                   {"clip.speed", {"Ctrl+J"}},
                   {"sequence.lift", {"Delete"}},
                   {"edit.rippleDelete", {"Shift+Delete"}},
                   {"markers.clip", {"X"}},
                   {"markers.clearInOut", {"Alt+X"}},
                   {"markers.clearIn", {"Alt+I"}},
                   {"markers.clearOut", {"Alt+O"}}})}};
    }();
    return list;
}

static const QJsonObject *builtinPreset(const QString &name)
{
    for (const auto &preset : builtinPresets())
        if (preset.first == name)
            return &preset.second;
    return nullptr;
}

QStringList Keymap::presets() const
{
    QStringList list{defaultPresetName()};
    for (const auto &preset : builtinPresets())
        list.append(preset.first);
    QDir dir(presetDirectory());
    for (const QFileInfo &info : dir.entryInfoList({"*.json"}, QDir::Files, QDir::Name)) {
        QFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString name = QJsonDocument::fromJson(file.readAll()).object().value("name").toString(info.completeBaseName());
        if (!list.contains(name))
            list.append(name);
    }
    return list;
}

QJsonObject Keymap::snapshot() const
{
    QJsonObject keys;
    for (const Command &command : m_commands)
        keys.insert(command.id, QJsonArray::fromStringList(command.keys));
    return keys;
}

bool Keymap::exportTo(const QString &path, const QString &name) const
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const QString title = name.isEmpty() ? (m_preset.isEmpty() ? tr("Custom") : m_preset) : name;
    file.write(QJsonDocument(QJsonObject{{"premiercroKeyboard", 1}, {"name", title}, {"keys", snapshot()}}).toJson());
    return file.commit();
}

bool Keymap::savePreset(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || trimmed == defaultPresetName() || builtinPreset(trimmed))
        return false;
    if (!exportTo(presetFile(trimmed), trimmed))
        return false;
    m_preset = trimmed;
    save();
    emit presetsChanged();
    emit changed();
    return true;
}

// Commands the file names take its keys; the rest keep their defaults, as a
// preset describes a whole keyboard. A key claimed twice goes to the last.
void Keymap::apply(const QJsonObject &keys)
{
    for (Command &command : m_commands)
        command.keys = command.defaults;
    for (auto it = keys.begin(); it != keys.end(); ++it) {
        const int index = indexOf(it.key());
        if (index < 0 || !it.value().isArray())
            continue;
        QStringList list;
        for (const QJsonValue value : it.value().toArray()) {
            const QString key = normalize(value.toString());
            if (!key.isEmpty() && !list.contains(key))
                list.append(key);
        }
        for (Command &other : m_commands)
            if (other.id != it.key())
                for (const QString &key : list)
                    other.keys.removeAll(key);
        m_commands[index].keys = list;
    }
}

bool Keymap::loadPreset(const QString &name)
{
    if (name == defaultPresetName()) {
        resetAll();
        return true;
    }
    if (const QJsonObject *builtin = builtinPreset(name)) {
        apply(*builtin);
        m_preset = name;
        save();
        emit changed();
        return true;
    }
    QFile file(presetFile(name));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    if (!object.value("keys").isObject())
        return false;
    apply(object.value("keys").toObject());
    m_preset = name;
    save();
    emit changed();
    return true;
}

bool Keymap::deletePreset(const QString &name)
{
    if (name == defaultPresetName() || builtinPreset(name) || !QFile::remove(presetFile(name)))
        return false;
    if (m_preset == name)
        m_preset.clear();
    save();
    emit presetsChanged();
    emit changed();
    return true;
}

QString Keymap::importFrom(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return {};
    const QJsonObject object = document.object();
    // My own export, or the bare overrides keyboard.json holds.
    QJsonObject keys = object.value("keys").isObject() ? object.value("keys").toObject() : object;
    bool known = false;
    for (auto it = keys.begin(); it != keys.end(); ++it)
        known |= indexOf(it.key()) >= 0 && it.value().isArray();
    if (!known)
        return {};
    QString name = object.value("name").toString(QFileInfo(path).completeBaseName()).trimmed();
    if (name.isEmpty() || name == defaultPresetName())
        name = QFileInfo(path).completeBaseName();
    apply(keys);
    exportTo(presetFile(name), name);
    m_preset = name;
    save();
    emit presetsChanged();
    emit changed();
    return name;
}
