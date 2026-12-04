#include "agentbridge.h"

#include "mcpserver.h"

#include <QDeadlineTimer>
#include <QEventLoop>
#include <QJSValue>
#include <QJsonArray>
#include <QTimer>
#include <QVariant>

AgentBridge::AgentBridge(const agent::Context &context, QObject *parent) : QObject(parent), m_context(context)
{
    m_context.headless = false;
    m_context.confirm = [this](const QString &question) { return confirm(question); };
    m_context.runUiCommand = [this](const QString &id) {
        if (!m_registry)
            return false;
        QVariant enabled;
        QMetaObject::invokeMethod(m_registry, "enabled", Q_RETURN_ARG(QVariant, enabled), Q_ARG(QVariant, id));
        QVariant label;
        QMetaObject::invokeMethod(m_registry, "label", Q_RETURN_ARG(QVariant, label), Q_ARG(QVariant, id));
        if (!enabled.toBool() || label.toString() == id)
            return false;
        QMetaObject::invokeMethod(m_registry, "run", Q_ARG(QVariant, id));
        return true;
    };
    m_context.uiCommands = [this] {
        QJsonArray out;
        if (!m_registry)
            return out;
        const QVariantList list = m_registry->property("list").value<QJSValue>().toVariant().toList();
        for (const QVariant &v : list) {
            const QVariantMap c = v.toMap();
            out.append(QJsonObject{{"id", c.value("id").toString()}, {"label", c.value("label").toString()},
                                   {"category", c.value("category").toString()}});
        }
        return out;
    };
    m_server = new McpServer(&m_context, this);
    connect(m_server, &McpServer::toolCalled, this, [this](const QString &name, bool ok, const QString &undoText) {
        m_lastAction = ok ? undoText : QString();
        emit changed();
        if (ok && !undoText.isEmpty() && name != "edit_undo" && name != "edit_redo")
            emit acted(undoText);
    });
    m_transport = new mcp::LocalTransport(m_server, this);
    connect(m_transport, &mcp::LocalTransport::connectionsChanged, this, &AgentBridge::changed);
    m_name = qEnvironmentVariable("A1EDIT_AGENT_SOCKET", mcp::LocalTransport::defaultName());
    // A second window leaves the socket to the first.
    m_listening = qEnvironmentVariable("A1EDIT_AGENT") != "off" && m_transport->listen(m_name);
}

AgentBridge::~AgentBridge() = default;

int AgentBridge::connections() const
{
    return m_transport ? m_transport->connections() : 0;
}

void AgentBridge::setReadOnly(bool on)
{
    if (m_context.readOnly == on)
        return;
    m_context.readOnly = on;
    emit changed();
}

void AgentBridge::setUiRegistry(QObject *registry)
{
    m_registry = registry;
}

void AgentBridge::answer(bool yes)
{
    m_answer = yes ? 1 : 0;
}

bool AgentBridge::confirm(const QString &question)
{
    // The tool call waits here, the window keeps running, until I answer
    // (or two minutes pass, which counts as no).
    m_answer = -1;
    emit confirmRequested(question);
    QEventLoop loop;
    QTimer tick;
    QDeadlineTimer deadline(120000);
    connect(&tick, &QTimer::timeout, &loop, [&] {
        if (m_answer >= 0 || deadline.hasExpired())
            loop.quit();
    });
    tick.start(50);
    loop.exec();
    return m_answer == 1;
}

QVariantMap AgentBridge::run(const QString &id, const QVariantMap &args)
{
    // My own click, not an agent's: no confirm dialog, no read-only gate.
    agent::Context context = m_context;
    context.readOnly = false;
    context.confirm = [](const QString &) { return true; };
    const agent::Command *command = agent::Registry::instance().find(id);
    agent::Options options;
    if (command)
        options.undoLabel = command->title;
    const agent::Outcome o = agent::Registry::instance().call(context, id, QJsonObject::fromVariantMap(args), options);
    return {{"ok", o.ok}, {"result", o.value.toVariant()}, {"error", o.error}, {"changed", o.changed}};
}
