#include "agentcli.h"

#include "agentsession.h"
#include "commandregistry.h"
#include "mcpserver.h"
#include "project.h"
#include "timeline.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QTextStream>
#include <QUndoStack>
#include <cstdio>

namespace agentcli {

namespace {

int fail(const QString &message, bool json)
{
    QTextStream err(stderr);
    if (json)
        err << QJsonDocument(QJsonObject{{"ok", false}, {"error", message}}).toJson(QJsonDocument::Compact) << "\n";
    else
        err << "a1edit: " << message << "\n";
    return 1;
}

bool takeFlag(QStringList &args, const QString &flag)
{
    return args.removeAll(flag) > 0;
}

bool takeValue(QStringList &args, const QString &flag, QString *value)
{
    const int at = args.indexOf(flag);
    if (at < 0 || at + 1 >= args.size())
        return false;
    *value = args.takeAt(at + 1);
    args.removeAt(at);
    return true;
}

QString randomToken()
{
    QString token;
    for (int i = 0; i < 4; ++i)
        token += QString::number(QRandomGenerator::system()->generate64(), 36);
    return token;
}

void printUsage()
{
    QTextStream(stdout) << "Usage: a1edit mcp [PROJECT.a1edit] [--read-only] [--http PORT [--token TOKEN]]\n"
                           "       a1edit mcp --attach [--http PORT [--token TOKEN]] [--socket NAME]\n"
                           "       a1edit run list [--json]\n"
                           "       a1edit run COMMAND [PROJECT.a1edit | --attach] [--NAME VALUE]... [--args JSON]\n"
                           "                  [--dry-run] [--read-only] [--json]\n"
                           "       a1edit run COMMAND --help\n";
}

} // namespace

int mcp(QStringList args)
{
    if (takeFlag(args, "--help") || takeFlag(args, "-h")) {
        printUsage();
        return 0;
    }
    const bool attach = takeFlag(args, "--attach");
    const bool readOnly = takeFlag(args, "--read-only");
    QString port, token, socketName = mcp::LocalTransport::defaultName();
    const bool http = takeValue(args, "--http", &port);
    takeValue(args, "--token", &token);
    takeValue(args, "--socket", &socketName);
    if (token.isEmpty())
        token = qEnvironmentVariable("A1EDIT_MCP_TOKEN");

    if (attach) {
        if (!http)
            return mcp::relayStdio(socketName);
        auto *socket = new QLocalSocket(qApp);
        socket->connectToServer(socketName);
        if (!socket->waitForConnected(2000))
            return fail("no A1Edit window is listening; open A1Edit first", false);
        if (token.isEmpty())
            token = randomToken();
        auto *transport = new mcp::HttpTransport(mcp::relayTo(socket), token, qApp);
        if (!transport->listen(quint16(port.toUInt())))
            return fail("couldn't listen on port " + port, false);
        std::fprintf(stderr, "a1edit: MCP for the open window on http://127.0.0.1:%u/mcp (Authorization: Bearer %s)\n",
                     transport->port(), qPrintable(token));
        QObject::connect(socket, &QLocalSocket::disconnected, qApp, [] { QCoreApplication::exit(0); });
        return QCoreApplication::exec();
    }

    if (args.size() != 1)
        return fail("mcp takes a project (or --attach to drive the open window)", false);
    auto *session = new AgentSession({}, qApp);
    QString error;
    if (!session->open(args.first(), &error))
        return fail(error, false);
    session->context().readOnly = readOnly;
    auto *server = new McpServer(&session->context(), qApp);
    server->afterEdit = [session] {
        QString e;
        if (!session->saveIfChanged(&e))
            std::fprintf(stderr, "a1edit: %s\n", qPrintable(e));
    };
    if (http) {
        if (token.isEmpty())
            token = randomToken();
        auto *transport = new mcp::HttpTransport([server](const QByteArray &body, const McpServer::Send &send) {
            server->handleText(body, send);
        }, token, qApp);
        if (!transport->listen(quint16(port.toUInt())))
            return fail("couldn't listen on port " + port, false);
        std::fprintf(stderr, "a1edit: MCP on http://127.0.0.1:%u/mcp (Authorization: Bearer %s)\n", transport->port(),
                     qPrintable(token));
        return QCoreApplication::exec();
    }
    return mcp::serveStdio(server);
}

int run(QStringList args, bool json)
{
    if (args.isEmpty() || args.first() == "--help" || args.first() == "-h") {
        printUsage();
        return args.isEmpty() ? 1 : 0;
    }
    const QString name = args.takeFirst();
    const bool attach = takeFlag(args, "--attach");
    const bool dryRun = takeFlag(args, "--dry-run");
    const bool readOnly = takeFlag(args, "--read-only");
    const bool help = takeFlag(args, "--help");
    QString socketName = mcp::LocalTransport::defaultName(), argsJson, projectFlag;
    takeValue(args, "--socket", &socketName);
    takeValue(args, "--args", &argsJson);
    takeValue(args, "--project", &projectFlag);
    QJsonObject callArgs = QJsonDocument::fromJson(argsJson.toUtf8()).object();
    if (!argsJson.isEmpty() && callArgs.isEmpty() && argsJson.trimmed() != "{}")
        return fail("--args takes a JSON object", json);
    QString project = projectFlag;
    // The rest: the project file, then --name value pairs (a bare --name is true).
    for (int i = 0; i < args.size(); ++i) {
        const QString a = args[i];
        if (a.startsWith("--")) {
            const QString key = a.mid(2);
            if (i + 1 < args.size() && !args[i + 1].startsWith("--")) {
                const QString value = args[++i];
                // JSON values (arrays, numbers, true) pass as they are.
                const QJsonDocument parsed = QJsonDocument::fromJson(("[" + value + "]").toUtf8());
                callArgs.insert(key, parsed.isArray() && parsed.array().size() == 1 ? parsed.array().first() : QJsonValue(value));
            } else {
                callArgs.insert(key, true);
            }
        } else if (project.isEmpty()) {
            project = a;
        } else {
            return fail("unexpected argument " + a, json);
        }
    }
    if (dryRun)
        callArgs.insert("dryRun", true);

    QTextStream out(stdout);
    auto print = [&](const QJsonObject &result) {
        if (json)
            out << QJsonDocument(result).toJson(QJsonDocument::Compact) << "\n";
        else
            out << QJsonDocument(result).toJson(QJsonDocument::Indented);
    };

    if (attach) {
        // One tools/call to the open window.
        QLocalSocket socket;
        socket.connectToServer(socketName);
        if (!socket.waitForConnected(2000))
            return fail("no A1Edit window is listening; open A1Edit first", json);
        const QString tool = name == "list" ? QStringLiteral("commands_list") : name;
        const QJsonObject request{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
                                  {"params", QJsonObject{{"name", tool}, {"arguments", callArgs}}}};
        socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + "\n");
        socket.flush();
        for (;;) {
            if (!socket.canReadLine() && !socket.waitForReadyRead(600000))
                return fail("the app didn't answer", json);
            while (socket.canReadLine()) {
                const QJsonObject reply = QJsonDocument::fromJson(socket.readLine()).object();
                if (reply.value("id").toInt() != 1)
                    continue;
                if (reply.contains("error"))
                    return fail(reply.value("error").toObject().value("message").toString(), json);
                const QJsonObject result = reply.value("result").toObject();
                if (result.value("isError").toBool())
                    return fail(result.value("content").toArray().first().toObject().value("text").toString(), json);
                QJsonObject payload = result.value("structuredContent").toObject();
                payload.insert("ok", true);
                print(payload);
                return 0;
            }
        }
    }

    agent::Context bare;
    if (name == "list") {
        QJsonArray list;
        QString text;
        for (const agent::Command *c : agent::Registry::instance().all()) {
            if (c->flags & agent::Hidden)
                continue;
            list.append(QJsonObject{{"id", c->id}, {"name", agent::Registry::toolName(c->id)}, {"title", c->title},
                                    {"description", c->description}});
            text += QString("%1\t%2\n").arg(agent::Registry::toolName(c->id), -28).arg(c->title);
        }
        if (json)
            print({{"ok", true}, {"commands", list}});
        else
            out << text;
        return 0;
    }
    const agent::Command *command = agent::Registry::instance().find(name);
    if (help) {
        if (!command)
            return fail("no command named " + name + " (a1edit run list)", json);
        print(agent::Registry::toolEntry(*command));
        return 0;
    }
    if (project.isEmpty())
        return fail(name + " needs a project file (or --attach for the open window)", json);
    AgentSession session;
    QString error;
    if (!QFileInfo::exists(project) && !(command && (command->flags & agent::Edits)))
        return fail("no such project: " + project, json);
    if (!session.open(project, &error))
        return fail(error, json);
    session.context().readOnly = readOnly;
    agent::Command storage;
    if (!agent::Registry::instance().findFor(session.context(), name, &storage))
        return fail("no command named " + name + " (a1edit run list, or commands_list for the app's own methods)", json);
    const agent::Outcome o = agent::Registry::instance().call(session.context(), name, callArgs, {}, [&](double p, const QString &) {
        if (!json)
            std::fprintf(stderr, "\r%3d%%", int(p * 100));
        return true;
    });
    if (!o.ok)
        return fail(o.error, json);
    if (o.changed && !dryRun && !session.saveIfChanged(&error))
        return fail(error, json);
    QJsonObject result{{"ok", true}, {"result", o.value}};
    if (!o.diff.isEmpty() || o.changed) {
        result.insert("changed", o.changed);
        result.insert("diff", o.diff);
    }
    if (dryRun)
        result.insert("dryRun", true);
    if (o.changed && !dryRun)
        result.insert("undo", session.timeline()->undoStack()->undoText());
    print(result);
    return 0;
}

} // namespace agentcli
