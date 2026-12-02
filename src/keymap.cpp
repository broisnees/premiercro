#include "keymap.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QSaveFile>
#include <QStandardPaths>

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
    QFile file(m_file);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    for (auto it = object.begin(); it != object.end(); ++it) {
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
    save();
    emit changed();
}

void Keymap::addKey(const QString &id, const QString &sequence)
{
    const QString key = normalize(sequence);
    if (key.isEmpty() || indexOf(id) < 0)
        return;
    // A key does one thing: take it from whatever had it.
    for (Command &command : m_commands)
        command.keys.removeAll(key);
    m_commands[indexOf(id)].keys.append(key);
    save();
    emit changed();
}

void Keymap::removeKey(const QString &id, const QString &sequence)
{
    const int index = indexOf(id);
    if (index < 0)
        return;
    m_commands[index].keys.removeAll(normalize(sequence));
    save();
    emit changed();
}

void Keymap::resetCommand(const QString &id)
{
    const int index = indexOf(id);
    if (index < 0)
        return;
    m_commands[index].keys = m_commands[index].defaults;
    save();
    emit changed();
}

void Keymap::resetAll()
{
    for (Command &command : m_commands)
        command.keys = command.defaults;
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
