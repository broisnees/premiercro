#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>

// Keyboard shortcuts, remappable like Premiere's Keyboard Shortcuts dialog.
// QML defines each command with its default keys at startup; changes are
// saved to ~/.config/premiercro/keyboard.json as overrides of the defaults.
class Keymap : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList bindings READ bindings NOTIFY changed)
    Q_PROPERTY(QVariantList commands READ commands NOTIFY changed)

public:
    explicit Keymap(const QString &file = {}, QObject *parent = nullptr);

    QVariantList bindings() const; // [{id, sequence}] for every active key
    QVariantList commands() const; // [{id, label, category, keys, defaults, modified}]

    Q_INVOKABLE void define(const QString &id, const QString &label, const QString &category,
                            const QStringList &defaults);
    Q_INVOKABLE QStringList keys(const QString &id) const;
    Q_INVOKABLE QString shortcutText(const QString &id) const; // for menus
    Q_INVOKABLE void setKeys(const QString &id, const QStringList &keys);
    Q_INVOKABLE void addKey(const QString &id, const QString &sequence);
    Q_INVOKABLE void removeKey(const QString &id, const QString &sequence);
    Q_INVOKABLE QString commandFor(const QString &sequence) const;
    Q_INVOKABLE QString labelFor(const QString &id) const;
    Q_INVOKABLE void resetCommand(const QString &id);
    Q_INVOKABLE void resetAll();
    // Turns a key press from QML into a portable sequence, or "" for a lone modifier.
    Q_INVOKABLE static QString sequenceFor(int key, int modifiers);
    Q_INVOKABLE static QString nativeText(const QString &sequence);

signals:
    void changed();

private:
    struct Command {
        QString id;
        QString label;
        QString category;
        QStringList defaults;
        QStringList keys;
    };
    void load();
    void save();
    int indexOf(const QString &id) const;

    QString m_file;
    QList<Command> m_commands;
    QHash<QString, QStringList> m_overrides;
};
