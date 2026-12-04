#pragma once

#include "commandregistry.h"

#include <QObject>
#include <QPointer>

class McpServer;
namespace mcp {
class LocalTransport;
}

// Attach mode, the app's side: the open window serves MCP on a local
// socket (`a1edit mcp --attach` relays to it), against its own timeline, so
// I watch every agent edit happen and can undo it like my own. Destructive
// tools ask me first in a dialog; read-only mode turns edits away.
class AgentBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool listening READ listening NOTIFY changed)
    Q_PROPERTY(int connections READ connections NOTIFY changed)
    Q_PROPERTY(bool readOnly READ readOnly WRITE setReadOnly NOTIFY changed)
    Q_PROPERTY(QString lastAction READ lastAction NOTIFY changed)
    Q_PROPERTY(QString socketName READ socketName CONSTANT)

public:
    explicit AgentBridge(const agent::Context &context, QObject *parent = nullptr);
    ~AgentBridge() override;

    bool listening() const { return m_listening; }
    int connections() const;
    bool readOnly() const { return m_context.readOnly; }
    void setReadOnly(bool on);
    QString lastAction() const { return m_lastAction; }
    QString socketName() const { return m_name; }

    // Main.qml's command list (Ui.registry), so ui_run and commands_list
    // reach every menu command.
    Q_INVOKABLE void setUiRegistry(QObject *registry);
    // The dialog's answer to confirmRequested.
    Q_INVOKABLE void answer(bool yes);
    // Runs a registry command for the panels (Animated Captions, Remove
    // Silences), as one undo step named after the command. Returns
    // {ok, result, error}.
    Q_INVOKABLE QVariantMap run(const QString &id, const QVariantMap &args = {});

    agent::Context &context() { return m_context; }

signals:
    void changed();
    void confirmRequested(const QString &question);
    void acted(const QString &text); // for a toast

private:
    bool confirm(const QString &question);

    agent::Context m_context;
    McpServer *m_server = nullptr;
    mcp::LocalTransport *m_transport = nullptr;
    QPointer<QObject> m_registry;
    QString m_name;
    QString m_lastAction;
    bool m_listening = false;
    int m_answer = -1; // -1 waiting, 0 no, 1 yes
};
