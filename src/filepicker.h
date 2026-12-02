#pragma once

#include <QObject>
#include <QStringList>

// Open and save dialogs, behind an interface so tests can answer them.
// `purpose` comes back with the answer so one picker serves every caller.
class FilePicker : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    Q_INVOKABLE virtual void openFiles(const QString &purpose, const QString &title, bool multiple,
                                       const QString &filterName, const QStringList &patterns) = 0;
    Q_INVOKABLE virtual void saveFile(const QString &purpose, const QString &title, const QString &suggestedName,
                                      const QString &filterName, const QStringList &patterns) = 0;

signals:
    void picked(const QString &purpose, const QStringList &paths);
    void canceled(const QString &purpose);
    void failed(const QString &purpose, const QString &message);
};
