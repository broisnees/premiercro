#pragma once

#ifdef PREMIERCRO_PORTAL

#include "filepicker.h"

#include <QDBusContext>
#include <QHash>
#include <QVariantMap>

// File dialogs through xdg-desktop-portal's FileChooser over D-Bus, so the
// desktop's own picker opens (and sandboxes work). Follows the approach of
// Omacut's portalfilepicker (MIT, David Heinemeier Hansson).
class PortalFilePicker : public FilePicker, protected QDBusContext {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);

    void openFiles(const QString &purpose, const QString &title, bool multiple, const QString &filterName,
                   const QStringList &patterns) override;
    void saveFile(const QString &purpose, const QString &title, const QString &suggestedName,
                  const QString &filterName, const QStringList &patterns) override;

private slots:
    void onResponse(uint response, const QVariantMap &results);

private:
    void request(const QString &method, const QString &purpose, const QString &title, QVariantMap options,
                 const QString &filterName, const QStringList &patterns);

    QHash<QString, QString> m_pending; // request handle -> purpose
    int m_counter = 0;
};

#endif
