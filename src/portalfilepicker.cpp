#ifdef PREMIERCRO_PORTAL
#include "portalfilepicker.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusObjectPath>
#include <QRandomGenerator>
#include <QUrl>

struct PortalFilterRule {
    uint type = 0; // 0: glob pattern, 1: MIME type
    QString pattern;
};
struct PortalFilter {
    QString name;
    QList<PortalFilterRule> rules;
};
Q_DECLARE_METATYPE(PortalFilterRule)
Q_DECLARE_METATYPE(PortalFilter)
Q_DECLARE_METATYPE(QList<PortalFilter>)

static QDBusArgument &operator<<(QDBusArgument &argument, const PortalFilterRule &rule)
{
    argument.beginStructure();
    argument << rule.type << rule.pattern;
    argument.endStructure();
    return argument;
}

static const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFilterRule &rule)
{
    argument.beginStructure();
    argument >> rule.type >> rule.pattern;
    argument.endStructure();
    return argument;
}

static QDBusArgument &operator<<(QDBusArgument &argument, const PortalFilter &filter)
{
    argument.beginStructure();
    argument << filter.name << filter.rules;
    argument.endStructure();
    return argument;
}

static const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFilter &filter)
{
    argument.beginStructure();
    argument >> filter.name >> filter.rules;
    argument.endStructure();
    return argument;
}

PortalFilePicker::PortalFilePicker(QObject *parent)
    : FilePicker(parent)
{
    qDBusRegisterMetaType<PortalFilterRule>();
    qDBusRegisterMetaType<QList<PortalFilterRule>>();
    qDBusRegisterMetaType<PortalFilter>();
    qDBusRegisterMetaType<QList<PortalFilter>>();
}

void PortalFilePicker::openFiles(const QString &purpose, const QString &title, bool multiple,
                                 const QString &filterName, const QStringList &patterns)
{
    request("OpenFile", purpose, title, {{"multiple", multiple}, {"modal", true}}, filterName, patterns);
}

void PortalFilePicker::saveFile(const QString &purpose, const QString &title, const QString &suggestedName,
                                const QString &filterName, const QStringList &patterns)
{
    request("SaveFile", purpose, title, {{"current_name", suggestedName}, {"modal", true}}, filterName, patterns);
}

void PortalFilePicker::request(const QString &method, const QString &purpose, const QString &title,
                               QVariantMap options, const QString &filterName, const QStringList &patterns)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed(purpose, tr("No D-Bus session, so no file chooser. Drop files onto the window instead."));
        return;
    }

    // Subscribe to the reply before asking, at the handle the portal will
    // use, so a fast answer can't slip past.
    const QString token = QString("premiercro%1_%2").arg(++m_counter).arg(QRandomGenerator::global()->generate());
    QString sender = bus.baseService().mid(1);
    sender.replace('.', '_');
    const QString handle = QString("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    options.insert("handle_token", token);
    if (!patterns.isEmpty()) {
        PortalFilter filter{filterName, {}};
        for (const QString &pattern : patterns)
            filter.rules.append({0, pattern});
        options.insert("filters", QVariant::fromValue(QList<PortalFilter>{filter}));
    }
    bus.connect("org.freedesktop.portal.Desktop", handle, "org.freedesktop.portal.Request", "Response", this,
                SLOT(onResponse(uint, QVariantMap)));
    m_pending.insert(handle, purpose);

    QDBusMessage message = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop",
                                                          "/org/freedesktop/portal/desktop",
                                                          "org.freedesktop.portal.FileChooser", method);
    message << QString() << title << options;
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message, 30 * 60 * 1000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, handle, purpose] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        if (reply.isError()) {
            m_pending.remove(handle);
            QDBusConnection::sessionBus().disconnect("org.freedesktop.portal.Desktop", handle,
                                                     "org.freedesktop.portal.Request", "Response", this,
                                                     SLOT(onResponse(uint, QVariantMap)));
            emit failed(purpose, tr("The file chooser isn't available (%1). Drop files onto the window instead.")
                                     .arg(reply.error().message()));
        }
    });
}

void PortalFilePicker::onResponse(uint response, const QVariantMap &results)
{
    const QString handle = message().path();
    const QString purpose = m_pending.take(handle);
    QDBusConnection::sessionBus().disconnect("org.freedesktop.portal.Desktop", handle, "org.freedesktop.portal.Request",
                                             "Response", this, SLOT(onResponse(uint, QVariantMap)));
    if (response != 0) {
        emit canceled(purpose);
        return;
    }
    QStringList paths;
    const QVariant uris = results.value("uris");
    const QStringList list = uris.canConvert<QDBusArgument>() ? qdbus_cast<QStringList>(uris.value<QDBusArgument>())
                                                                : uris.toStringList();
    for (const QString &uri : list) {
        const QUrl url(uri);
        if (url.isLocalFile())
            paths.append(url.toLocalFile());
    }
    if (paths.isEmpty())
        emit canceled(purpose);
    else
        emit picked(purpose, paths);
}

#endif
