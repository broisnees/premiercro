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
