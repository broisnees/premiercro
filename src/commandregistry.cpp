#include "commandregistry.h"

#include "mediapool.h"
#include "project.h"
#include "timeline.h"

#include <QJsonDocument>
#include <QMetaMethod>
#include <QMetaProperty>
#include <QRegularExpression>
#include <QMetaType>
#include <QSet>
#include <QUndoStack>
#include <QUrl>
#include <algorithm>
#include <cmath>

namespace agent {

Arg arg(const QString &name, const QString &type, const QString &description, const QStringList &choices)
{
    Arg a;
    a.name = name;
    a.type = type;
    a.description = description;
    a.choices = choices;
    return a;
}

Arg opt(const QString &name, const QString &type, const QString &description, const QJsonValue &defaultValue,
        const QStringList &choices)
{
    Arg a = arg(name, type, description, choices);
    a.required = false;
    a.defaultValue = defaultValue;
    return a;
}

Arg list(const QString &name, const QString &items, const QString &description, bool required)
{
    Arg a = arg(name, "array", description);
    a.items = items;
    a.required = required;
    return a;
}

QVariantList Call::ids(const QString &name) const
{
    // One id or a list of them, whichever the caller sent.
    QVariantList out;
    const QJsonValue value = args.value(name);
    if (value.isArray()) {
        for (const QJsonValue v : value.toArray())
            out.append(v.toInt());
    } else if (value.isDouble()) {
        out.append(value.toInt());
    }
    return out;
}

Registry::Registry() = default;

Registry &Registry::instance()
{
    static Registry registry;
    if (!registry.m_builtIns) {
        registry.m_builtIns = true;
        registerBuiltIns(registry);
    }
    return registry;
}

QString Registry::toolName(const QString &id)
{
    // MCP clients (and the model APIs behind them) take [A-Za-z0-9_-] names.
    QString name = id;
    name.replace('.', '_');
    return name;
}

void Registry::add(const Command &command)
{
    Command c = command;
    if (c.category.isEmpty())
        c.category = c.id.section('.', 0, 0);
    if (auto it = m_index.constFind(c.id); it != m_index.constEnd()) {
        // A later registration of the same id replaces the earlier one, so a
        // feature can refine a built-in command.
        m_commands[*it] = c;
        return;
    }
    m_index.insert(c.id, int(m_commands.size()));
    m_index.insert(toolName(c.id), int(m_commands.size()));
    m_commands.append(c);
}

const Command *Registry::find(const QString &idOrName) const
{
    const auto it = m_index.constFind(idOrName);
    return it == m_index.constEnd() ? nullptr : &m_commands[*it];
}

QVector<const Command *> Registry::all() const
{
    QVector<const Command *> list;
    for (const Command &c : m_commands)
        list.append(&c);
    return list;
}

QVector<Command> Registry::commandsFor(const Context &context) const
{
    QVector<Command> list;
    for (const Command &c : m_commands)
        if (!(c.flags & NeedsWindow) || !context.headless)
            list.append(c);
    for (auto it = context.objects.constBegin(); it != context.objects.constEnd(); ++it)
        if (it.value())
            list += reflect(it.key(), it.value());
    return list;
}

const Command *Registry::findFor(const Context &context, const QString &idOrName, Command *storage) const
{
    if (const Command *c = find(idOrName))
        return (c->flags & NeedsWindow) && context.headless ? nullptr : c;
    // "timeline.splitClip" or "timeline_splitClip": a reflected invokable.
    QString object = idOrName.section(QRegularExpression("[._]"), 0, 0);
    if (!context.objects.contains(object) || !context.objects.value(object))
        return nullptr;
    const QString method = idOrName.mid(object.size() + 1);
    for (const Command &c : reflect(object, context.objects.value(object)))
        if (c.id == object + "." + method) {
            *storage = c;
            return storage;
        }
    return nullptr;
}

QJsonObject Registry::inputSchema(const Command &command)
{
    QJsonObject properties;
    QJsonArray required;
    for (const Arg &a : command.args) {
        QJsonObject p;
        if (a.type != "any")
            p.insert("type", a.type);
        if (!a.description.isEmpty())
            p.insert("description", a.description);
        if (!a.choices.isEmpty())
            p.insert("enum", QJsonArray::fromStringList(a.choices));
        if (a.type == "array") {
            QJsonObject items;
            if (!a.items.isEmpty() && a.items != "any")
                items.insert("type", a.items);
            p.insert("items", items);
        }
        if (!a.required && !a.defaultValue.isUndefined() && !a.defaultValue.isNull())
            p.insert("default", a.defaultValue);
        properties.insert(a.name, p);
        if (a.required)
            required.append(a.name);
    }
    if (command.flags & Edits)
        properties.insert("dryRun", QJsonObject{{"type", "boolean"},
                                                {"description", "Return the change this would make without applying it"}});
    if (command.flags & Destructive)
        properties.insert("confirm", QJsonObject{{"type", "boolean"},
                                                 {"description", "Must be true to run this destructive command headless"}});
    QJsonObject schema{{"type", "object"}, {"properties", properties}};
    if (!required.isEmpty())
        schema.insert("required", required);
    return schema;
}

QJsonObject Registry::toolEntry(const Command &command)
{
    QJsonObject annotations{{"title", command.title},
                            {"readOnlyHint", !(command.flags & Edits) && !(command.flags & Destructive)},
                            {"destructiveHint", bool(command.flags & Destructive)},
                            {"openWorldHint", false}};
    return {{"name", toolName(command.id)},
            {"title", command.title},
            {"description", command.description},
            {"inputSchema", inputSchema(command)},
            {"annotations", annotations}};
}

bool Registry::validate(const Command &command, QJsonObject *args, QString *error)
{
    for (const Arg &a : command.args) {
        QJsonValue v = args->value(a.name);
        if (v.isUndefined() || v.isNull()) {
            if (a.required) {
                *error = QStringLiteral("missing argument \"%1\"").arg(a.name);
                return false;
            }
            if (!a.defaultValue.isUndefined() && !a.defaultValue.isNull())
                args->insert(a.name, a.defaultValue);
            continue;
        }
        // Strings that hold numbers or booleans pass, so command-line flags
        // and loosely typed clients work.
        if ((a.type == "integer" || a.type == "number") && v.isString()) {
            bool ok = false;
            const double d = v.toString().toDouble(&ok);
            if (!ok) {
                *error = QStringLiteral("\"%1\" must be a number").arg(a.name);
                return false;
            }
            v = d;
        } else if (a.type == "boolean" && v.isString()) {
            const QString s = v.toString().toLower();
            if (s != "true" && s != "false" && s != "1" && s != "0") {
                *error = QStringLiteral("\"%1\" must be true or false").arg(a.name);
                return false;
            }
            v = s == "true" || s == "1";
        } else if (a.type == "array" && !v.isArray()) {
            if (v.isString() && v.toString().startsWith('[')) {
                v = QJsonDocument::fromJson(v.toString().toUtf8()).array();
            } else if (v.isString() && a.items != "string") {
                QJsonArray items;
                for (const QString &part : v.toString().split(',', Qt::SkipEmptyParts))
                    items.append(a.items == "integer" || a.items == "number" ? QJsonValue(part.toDouble()) : QJsonValue(part));
                v = items;
            } else {
                v = QJsonArray{v};
            }
        } else if (a.type == "object" && v.isString()) {
            v = QJsonDocument::fromJson(v.toString().toUtf8()).object();
        }
        const bool typeOk = a.type == "any" || (a.type == "integer" && v.isDouble() && v.toDouble() == std::floor(v.toDouble()))
                            || (a.type == "number" && v.isDouble()) || (a.type == "string" && v.isString())
                            || (a.type == "boolean" && v.isBool()) || (a.type == "array" && v.isArray())
                            || (a.type == "object" && v.isObject());
        if (!typeOk) {
            *error = QStringLiteral("\"%1\" must be %2").arg(a.name, a.type == "integer" ? QStringLiteral("an integer") : "a " + a.type);
            return false;
        }
        if (!a.choices.isEmpty() && !a.choices.contains(v.toString())) {
            *error = QStringLiteral("\"%1\" must be one of %2").arg(a.name, a.choices.join(", "));
            return false;
        }
        args->insert(a.name, v);
    }
    return true;
}

QJsonObject snapshot(const Context &context)
{
    QJsonObject root;
    if (context.timeline) {
        QJsonArray sequences;
        for (const SequenceEntry &entry : context.timeline->library())
            sequences.append(QJsonObject{{"id", entry.id}, {"name", entry.name}, {"state", entry.state.toJson()}});
        root.insert("sequences", sequences);
        root.insert("active", context.timeline->activeSequence());
    }
    if (context.pool)
        root.insert("media", QJsonArray::fromStringList(context.pool->paths()));
    return root;
}

namespace {

bool hasIds(const QJsonArray &array)
{
    if (array.isEmpty())
        return false;
    for (const QJsonValue v : array)
        if (!v.isObject() || !v.toObject().contains("id"))
            return false;
    return true;
}

} // namespace

QJsonArray diff(const QJsonValue &before, const QJsonValue &after, const QString &path)
{
    QJsonArray out;
    if (before == after)
        return out;
    if (before.isObject() && after.isObject()) {
        const QJsonObject a = before.toObject(), b = after.toObject();
        QStringList keys = a.keys();
        for (const QString &k : b.keys())
            if (!a.contains(k))
                keys.append(k);
        for (const QString &k : keys) {
            const QString sub = path.isEmpty() ? k : path + "." + k;
            if (!a.contains(k))
                out.append(QJsonObject{{"path", sub}, {"op", "add"}, {"after", b.value(k)}});
            else if (!b.contains(k))
                out.append(QJsonObject{{"path", sub}, {"op", "remove"}, {"before", a.value(k)}});
            else
                for (const QJsonValue d : diff(a.value(k), b.value(k), sub))
                    out.append(d);
        }
        return out;
    }
    if (before.isArray() && after.isArray()) {
        const QJsonArray a = before.toArray(), b = after.toArray();
        // Clips, captions and sequences carry ids: match them by id so an
        // insert reads as one added item, not every later one changed.
        if ((hasIds(a) || a.isEmpty()) && (hasIds(b) || b.isEmpty()) && !(a.isEmpty() && b.isEmpty())) {
            QHash<QString, QJsonObject> left, right;
            QStringList order;
            for (const QJsonValue v : a) {
                const QString id = v.toObject().value("id").toVariant().toString();
                left.insert(id, v.toObject());
                order.append(id);
            }
            for (const QJsonValue v : b) {
                const QString id = v.toObject().value("id").toVariant().toString();
                right.insert(id, v.toObject());
                if (!left.contains(id))
                    order.append(id);
            }
            for (const QString &id : order) {
                const QString sub = path + "[id=" + id + "]";
                if (!left.contains(id))
                    out.append(QJsonObject{{"path", sub}, {"op", "add"}, {"after", right.value(id)}});
                else if (!right.contains(id))
                    out.append(QJsonObject{{"path", sub}, {"op", "remove"}, {"before", left.value(id)}});
                else
                    for (const QJsonValue d : diff(left.value(id), right.value(id), sub))
                        out.append(d);
            }
            return out;
        }
        const qsizetype n = std::max(a.size(), b.size());
        for (qsizetype i = 0; i < n; ++i) {
            const QString sub = path + "[" + QString::number(i) + "]";
            if (i >= a.size())
                out.append(QJsonObject{{"path", sub}, {"op", "add"}, {"after", b.at(i)}});
            else if (i >= b.size())
                out.append(QJsonObject{{"path", sub}, {"op", "remove"}, {"before", a.at(i)}});
            else
                for (const QJsonValue d : diff(a.at(i), b.at(i), sub))
                    out.append(d);
        }
        return out;
    }
    out.append(QJsonObject{{"path", path}, {"op", "change"}, {"before", before}, {"after", after}});
    return out;
}

Outcome Registry::call(Context &context, const QString &idOrName, const QJsonObject &rawArgs, const Options &options,
                       const std::function<bool(double, const QString &)> &progress) const
{
    Outcome outcome;
    Command storage;
    const Command *command = findFor(context, idOrName, &storage);
    if (!command) {
        outcome.error = QStringLiteral("no command named \"%1\"").arg(idOrName);
        return outcome;
    }
    QJsonObject args = rawArgs;
    const bool dryRun = options.dryRun || args.take("dryRun").toBool();
    const bool confirmed = args.take("confirm").toBool();
    if (!validate(*command, &args, &outcome.error))
        return outcome;
    const bool edits = command->flags & (Edits | Destructive);
    if (edits && context.readOnly) {
        outcome.error = QStringLiteral("read-only mode: \"%1\" would change the project").arg(toolName(command->id));
        return outcome;
    }
    if ((command->flags & Destructive) && !dryRun) {
        const QString question = QStringLiteral("An agent wants to run \"%1\".").arg(command->title);
        const bool ok = context.confirm ? context.confirm(question) : confirmed;
        if (!ok) {
            outcome.error = context.confirm ? QStringLiteral("declined in the app")
                                             : QStringLiteral("destructive: call again with \"confirm\": true");
            return outcome;
        }
    }

    Call call{context, args, progress ? progress : [](double, const QString &) { return true; }};
    call.dryRun = dryRun;
    QUndoStack *stack = context.timeline ? context.timeline->undoStack() : nullptr;
    const QJsonObject before = edits ? snapshot(context) : QJsonObject();
    // Everything one request changes is one named step in Edit > Undo.
    const bool grouped = edits && stack;
    const int stepBefore = stack ? stack->index() : 0;
    if (grouped)
        stack->beginMacro(options.undoLabel.isEmpty() ? QStringLiteral("Agent: %1").arg(command->title) : options.undoLabel);
    QJsonValue value;
    try {
        value = command->run(call);
    } catch (const std::exception &e) {
        call.error = QString::fromLocal8Bit(e.what());
    }
    if (grouped) {
        stack->endMacro();
        const QJsonObject after = snapshot(context);
        outcome.diff = diff(before, after);
        outcome.changed = !outcome.diff.isEmpty();
        // An empty step, a failure or a dry run leaves no trace: marked
        // obsolete, undo takes the step back and drops it from the stack.
        if (stack->index() == stepBefore + 1 && (dryRun || !outcome.changed || !call.error.isEmpty())) {
            if (auto *macro = const_cast<QUndoCommand *>(stack->command(stack->index() - 1))) {
                // QUndoStack skips undo() on a command already obsolete and
                // only deletes it, so it is undone by hand first.
                macro->undo();
                macro->setObsolete(true);
                stack->undo();
            }
        }
    } else if (edits) {
        outcome.diff = diff(before, snapshot(context));
        outcome.changed = !outcome.diff.isEmpty();
    }
    if (!call.error.isEmpty()) {
        outcome.error = call.error;
        return outcome;
    }
    outcome.ok = true;
    outcome.value = value;
    outcome.content = call.content;
    return outcome;
}

// ---- Reflection ------------------------------------------------------------------

namespace {

QString jsonType(QMetaType type)
{
    switch (type.id()) {
    case QMetaType::Int:
    case QMetaType::LongLong:
    case QMetaType::UInt:
    case QMetaType::ULongLong:
    case QMetaType::Long:
        return "integer";
    case QMetaType::Double:
    case QMetaType::Float:
        return "number";
    case QMetaType::Bool:
        return "boolean";
    case QMetaType::QString:
    case QMetaType::QUrl:
    case QMetaType::QColor:
        return "string";
    case QMetaType::QStringList:
    case QMetaType::QVariantList:
    case QMetaType::QJsonArray:
        return "array";
    case QMetaType::QVariantMap:
    case QMetaType::QJsonObject:
        return "object";
    case QMetaType::QVariant:
    case QMetaType::QJsonValue:
        return "any";
    default:
        return {};
    }
}

bool returnable(QMetaType type)
{
    return type.id() == QMetaType::Void || !jsonType(type).isEmpty();
}

// The class's own methods start after the Qt base class's.
int firstOwnMethod(const QMetaObject *meta)
{
    const QMetaObject *base = meta;
    while (base) {
        const QString name = QString::fromLatin1(base->className());
        if (name.size() > 1 && name[0] == 'Q' && name[1].isUpper())
            return base->methodCount();
        base = base->superClass();
    }
    return 0;
}

QJsonValue invoke(QObject *object, const QString &name, const QJsonObject &args, const QVector<Arg> &declared, QString *error)
{
    // The overload with as many parameters as were given (trailing ones
    // left out take their C++ defaults).
    int given = 0;
    for (int i = 0; i < declared.size(); ++i)
        if (args.contains(declared[i].name))
            given = i + 1;
    const QMetaObject *meta = object->metaObject();
    QMetaMethod method;
    for (int i = firstOwnMethod(meta); i < meta->methodCount(); ++i) {
        const QMetaMethod m = meta->method(i);
        if (QString::fromLatin1(m.name()) == name && m.parameterCount() >= given
            && (!method.isValid() || m.parameterCount() < method.parameterCount()))
            method = m;
    }
    if (!method.isValid()) {
        *error = "no such method";
        return {};
    }
    QVariant values[10];
    QGenericArgument generic[10];
    for (int i = 0; i < method.parameterCount() && i < 10; ++i) {
        const QMetaType type = method.parameterMetaType(i);
        const QJsonValue json = args.value(declared.value(i).name);
        QVariant v = json.isUndefined() ? QVariant() : json.toVariant();
        if (type.id() == QMetaType::QJsonArray)
            v = QVariant::fromValue(json.toArray());
        else if (type.id() == QMetaType::QJsonObject)
            v = QVariant::fromValue(json.toObject());
        else if (type.id() == QMetaType::QJsonValue)
            v = QVariant::fromValue(json);
        else if (type.id() != QMetaType::QVariant && !v.convert(type))
            v = QVariant(type);
        values[i] = v;
        generic[i] = QGenericArgument(type.id() == QMetaType::QVariant ? "QVariant" : type.name(),
                                      type.id() == QMetaType::QVariant ? static_cast<const void *>(&values[i]) : values[i].constData());
    }
    QVariant result(method.returnMetaType());
    QGenericReturnArgument ret;
    if (method.returnMetaType().id() != QMetaType::Void)
        ret = QGenericReturnArgument(method.typeName(), result.data());
    QT_WARNING_PUSH
    QT_WARNING_DISABLE_DEPRECATED
    const bool ok = method.invoke(object, Qt::DirectConnection, ret, generic[0], generic[1], generic[2], generic[3],
                                  generic[4], generic[5], generic[6], generic[7], generic[8], generic[9]);
    QT_WARNING_POP
    if (!ok) {
        *error = "the call failed";
        return {};
    }
    if (method.returnMetaType().id() == QMetaType::Void)
        return QJsonValue(true);
    if (method.returnMetaType().id() == QMetaType::QJsonArray)
        return result.value<QJsonArray>();
    if (method.returnMetaType().id() == QMetaType::QJsonObject)
        return result.value<QJsonObject>();
    if (method.returnMetaType().id() == QMetaType::QJsonValue)
        return result.value<QJsonValue>();
    return QJsonValue::fromVariant(result);
}

// Names that read rather than change, so read-only mode lets them through.
bool looksReadOnly(const QString &name)
{
    static const QStringList prefixes{"get", "is", "has", "find", "list", "can", "next", "previous", "clip", "track", "sequence",
                                      "media", "caption", "effect", "marker", "snap", "timecode", "parse", "used", "selection",
                                      "audio", "master", "transcript", "filler", "pauses", "probe", "items", "bin", "label",
                                      "format", "info", "peak", "gap", "edit", "param", "key", "layer", "motion", "graphic",
                                      "text", "fonts", "obsolete", "multicam", "through", "smpte", "drag", "attributes", "shared",
                                      "transition", "path", "detected", "log", "raw", "offline", "color", "input", "scratch",
                                      "versions", "recordings", "free", "default", "recent", "templates", "presets", "builtIn",
                                      "looks", "custom", "folders"};
    static const QStringList verbs{"set", "add", "remove", "delete", "move", "apply", "create", "new", "import", "insert",
                                   "split", "trim", "paste", "cut", "clear", "toggle", "reset", "make", "rename", "nest",
                                   "replace", "duplicate", "join", "group", "write", "save", "open", "close", "relink", "flatten",
                                   "switch", "breakout", "separate", "duck", "follow", "match", "remix", "measure", "capture",
                                   "push", "sync", "pin", "arrange", "align", "upgrade", "restore", "scan", "consolidate",
                                   "collect", "transcribe", "cancel", "select", "undo", "redo", "jump", "nudge", "slide", "slip",
                                   "roll", "rate", "lift", "ripple", "fit", "export", "deselect", "edit"};
    for (const QString &verb : verbs)
        if (name.startsWith(verb) && (name.size() == verb.size() || name[verb.size()].isUpper()))
            return false;
    for (const QString &prefix : prefixes)
        if (name.startsWith(prefix))
            return true;
    return false;
}

} // namespace

QVector<Command> reflect(const QString &objectName, QObject *object)
{
    QVector<Command> out;
    if (!object)
        return out;
    const QMetaObject *meta = object->metaObject();
    struct Shape {
        QMetaMethod widest;
        int fewest = 99;
    };
    QHash<QString, Shape> shapes;
    QStringList order;
    for (int i = firstOwnMethod(meta); i < meta->methodCount(); ++i) {
        const QMetaMethod m = meta->method(i);
        if (m.access() != QMetaMethod::Public || m.methodType() == QMetaMethod::Signal || m.methodType() == QMetaMethod::Constructor)
            continue;
        bool usable = returnable(m.returnMetaType()) && m.parameterCount() <= 10;
        for (int p = 0; p < m.parameterCount() && usable; ++p)
            usable = !jsonType(m.parameterMetaType(p)).isEmpty();
        const QString name = QString::fromLatin1(m.name());
        if (!usable)
            continue;
        Shape &shape = shapes[name];
        if (!order.contains(name))
            order.append(name);
        if (!shape.widest.isValid() || m.parameterCount() > shape.widest.parameterCount())
            shape.widest = m;
        shape.fewest = std::min(shape.fewest, m.parameterCount());
    }
    for (const QString &name : order) {
        const Shape &shape = shapes[name];
        Command c;
        c.id = objectName + "." + name;
        c.title = objectName + "." + name;
        c.category = objectName;
        QStringList signature;
        const QList<QByteArray> names = shape.widest.parameterNames();
        for (int p = 0; p < shape.widest.parameterCount(); ++p) {
            const QMetaType type = shape.widest.parameterMetaType(p);
            QString argName = p < names.size() && !names[p].isEmpty() ? QString::fromLatin1(names[p]) : QStringLiteral("arg%1").arg(p);
            Arg a = arg(argName, jsonType(type), QString::fromLatin1(type.name()));
            a.required = p < shape.fewest;
            if (a.type == "array")
                a.items = type.id() == QMetaType::QStringList ? "string" : "any";
            c.args.append(a);
            signature.append(QString::fromLatin1(type.name()) + " " + argName);
        }
        c.description = QStringLiteral("%1 %2.%3(%4): the app's own method, called as is.")
                            .arg(QString::fromLatin1(shape.widest.typeName()), objectName, name, signature.join(", "));
        c.flags = Hidden | (looksReadOnly(name) ? Reads : Edits);
        QPointer<QObject> target(object);
        const QVector<Arg> declared = c.args;
        c.run = [target, name, declared](Call &call) -> QJsonValue {
            if (!target) {
                call.fail("the object is gone");
                return {};
            }
            QString error;
            const QJsonValue v = invoke(target, name, call.args, declared, &error);
            if (!error.isEmpty())
                call.fail(error);
            return v;
        };
        out.append(c);
    }
    // Properties read as commands too ("timeline.selection"), unless a
    // method already has the name.
    int firstProperty = 0;
    for (const QMetaObject *base = meta; base; base = base->superClass()) {
        const QString name = QString::fromLatin1(base->className());
        if (name.size() > 1 && name[0] == 'Q' && name[1].isUpper()) {
            firstProperty = base->propertyCount();
            break;
        }
    }
    for (int i = firstProperty; i < meta->propertyCount(); ++i) {
        const QMetaProperty property = meta->property(i);
        const QString name = QString::fromLatin1(property.name());
        if (!property.isReadable() || shapes.contains(name) || jsonType(property.metaType()).isEmpty())
            continue;
        Command c;
        c.id = objectName + "." + name;
        c.title = c.id;
        c.category = objectName;
        c.description = QStringLiteral("Reads the %1 property %2 (%3).")
                            .arg(objectName, name, QString::fromLatin1(property.typeName()));
        c.flags = Hidden | Reads;
        QPointer<QObject> target(object);
        c.run = [target, property](Call &call) -> QJsonValue {
            if (!target) {
                call.fail("the object is gone");
                return {};
            }
            const QVariant v = property.read(target);
            if (v.metaType().id() == QMetaType::QJsonArray)
                return v.value<QJsonArray>();
            if (v.metaType().id() == QMetaType::QJsonObject)
                return v.value<QJsonObject>();
            return QJsonValue::fromVariant(v);
        };
        out.append(c);
    }
    return out;
}

} // namespace agent
