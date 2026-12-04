#pragma once

#include "commandregistry.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <functional>

class QLocalServer;
class QLocalSocket;
class QTcpServer;
class QTcpSocket;

// The Model Context Protocol server (revision 2025-06-18) over the command
// registry: initialize, ping, tools/list and tools/call, with
// notifications/progress for long tools and notifications/cancelled to
// stop them. Every registry command that isn't Hidden is a tool, named
// with underscores ("clip_split"); its JSON Schema comes from the
// registry. The transports (stdio, the app's local socket, localhost HTTP)
// only move JSON-RPC messages in and out of handle().
class McpServer : public QObject {
    Q_OBJECT
public:
    using Send = std::function<void(const QJsonObject &)>;

    explicit McpServer(agent::Context *context, QObject *parent = nullptr);

    // One JSON-RPC message in; responses and notifications go to `send`.
    // A request that arrives while a long tool runs waits its turn.
    void handle(const QJsonObject &message, const Send &send);
    // A raw line or body: a message or a batch of them.
    void handleText(const QByteArray &text, const Send &send);

    // Called after a tool that changed the project (headless saves here).
    std::function<void()> afterEdit;
    QString instructions;

    static QStringList supportedVersions();
    static QJsonObject error(const QJsonValue &id, int code, const QString &message);

signals:
    void toolCalled(const QString &name, bool ok, const QString &undoText);

private:
    void dispatch(const QJsonObject &message, const Send &send);
    QJsonObject callTool(const QJsonObject &params, const QJsonValue &id, const Send &send);

    agent::Context *m_context;
    bool m_busy = false;
    QList<QPair<QJsonObject, Send>> m_waiting;
    QHash<QString, bool> m_cancelled; // request ids asked to stop
};

namespace mcp {

// Serves the protocol on stdin and stdout until stdin closes.
int serveStdio(McpServer *server);

// Serves streamable HTTP on 127.0.0.1:`port` at /mcp, every request
// carrying "Authorization: Bearer `token`". Returns false if it can't listen.
class HttpTransport : public QObject {
    Q_OBJECT
public:
    // `deliver` takes a request body and sends what comes back (the
    // response whose id matches, and notifications before it) to `send`:
    // a McpServer's handleText, or a relay to the running app.
    using Deliver = std::function<void(const QByteArray &body, const McpServer::Send &send)>;
    HttpTransport(const Deliver &deliver, const QString &token, QObject *parent = nullptr);
    bool listen(quint16 port);
    quint16 port() const;

private:
    void read(QTcpSocket *socket);
    void respond(QTcpSocket *socket, int status, const QByteArray &body, const QByteArray &type = "application/json",
                 const QList<QPair<QByteArray, QByteArray>> &headers = {});
    Deliver m_deliver;
    QString m_token;
    QString m_session;
    QTcpServer *m_tcp;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};

// The running app's end of attach mode: a local socket that speaks the same
// newline-delimited JSON-RPC, each connection served against the window's
// own timeline so I see every edit and can undo it.
class LocalTransport : public QObject {
    Q_OBJECT
public:
    LocalTransport(McpServer *server, QObject *parent = nullptr);
    bool listen(const QString &name);
    static QString defaultName();
    int connections() const { return int(m_sockets.size()); }

signals:
    void connectionsChanged();

private:
    McpServer *m_server;
    QLocalServer *m_local;
    QList<QPointer<QLocalSocket>> m_sockets;
};

// `a1edit mcp --attach`: relays stdio to the running app's socket.
int relayStdio(const QString &name);
// The same for HTTP: each body goes to the app, replies come back by id.
HttpTransport::Deliver relayTo(QLocalSocket *socket);

} // namespace mcp
