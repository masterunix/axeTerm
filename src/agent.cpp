// axeTerm - what an AI agent in a pane is up to. GPL-3.0-or-later.
#include "agent.h"
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QUrl>

static QString oneLine(QString s, qsizetype most)
{
    s = s.remove("```").simplified();
    if (s.size() <= most) return s;
    qsizetype cut = s.lastIndexOf(' ', most);
    if (cut < most / 2) cut = most;
    return s.left(cut) + QStringLiteral("…");
}

QVariantMap Agent::map() const
{
    if (name.isEmpty()) return {};
    return {{"name", name}, {"state", state}, {"task", task()}, {"detail", detail}, {"message", message},
            {"since", since}, {"helpers", helpers}, {"unseen", unseen}, {"hooked", hooked || reported}};
}

QVariantMap Agent::keep(bool words) const
{
    if (name.isEmpty()) return {};
    QVariantMap m{{"name", name}, {"state", state}, {"since", since}, {"chat", chat}, {"helpers", helpers}, {"unseen", unseen}, {"hooked", hooked}};
    QVariantList open;
    for (const Question &q : asking) open << QVariantMap{{"who", q.who}, {"text", words ? q.text : QString()}};
    if (!open.isEmpty()) m["asking"] = open;
    if (words) m.insert({{"detail", detail}, {"message", message}, {"prompt", prompt}, {"title", title}, {"given", given}});
    return m;
}

// From a file, which may be damaged
Agent Agent::kept(const QVariantMap &m)
{
    static const QStringList states = {"idle", "working", "waiting", "done", "failed"};
    const auto text = [](const QVariant &v, qsizetype most = 300) { return v.typeId() == QMetaType::QString ? v.toString().left(most) : QString(); };
    Agent a;
    a.name = text(m["name"], 30);
    a.state = text(m["state"]);
    if (a.name.isEmpty() || !states.contains(a.state)) return {};
    a.detail = text(m["detail"]);
    a.message = text(m["message"]);
    a.prompt = text(m["prompt"]);
    a.title = text(m["title"]);
    a.given = text(m["given"]);
    a.chat = text(m["chat"], 100);
    a.since = qBound<qint64>(0, m["since"].toLongLong(), QDateTime::currentMSecsSinceEpoch());
    a.helpers = qBound(0, m["helpers"].toInt(), 1000);
    a.unseen = m["unseen"].toBool();
    a.hooked = m["hooked"].toBool();
    for (const QVariant &q : m["asking"].toList().first(qMin<qsizetype>(50, m["asking"].toList().size()))) a.asking.append({text(q.toMap()["who"], 100), text(q.toMap()["text"])});
    return a;
}

void Agent::to(const QString &newState)
{
    if (newState != "waiting") asking.clear();
    if (state == newState) return;
    state = newState;
    since = QDateTime::currentMSecsSinceEpoch();
    unseen = newState == "done" || newState == "waiting" || newState == "failed";
}

static QString doing(const QString &tool, const QJsonObject &in)
{
    auto file = [&] { return QFileInfo(in.value("file_path").toString(in.value("notebook_path").toString())).fileName(); };
    if (tool == "Bash") {
        const QString said = in.value("description").toString();
        return said.isEmpty() ? "Runs " + oneLine(in.value("command").toString(), 60) : oneLine(said, 70);
    }
    if (tool == "Edit" || tool == "Write" || tool == "NotebookEdit" || tool == "MultiEdit") return "Edits " + file();
    if (tool == "Read") return "Reads " + file();
    if (tool == "Grep" || tool == "Glob") return "Searches for " + oneLine(in.value("pattern").toString(), 50);
    if (tool == "WebSearch") return "Searches the web: " + oneLine(in.value("query").toString(), 50);
    if (tool == "WebFetch") return "Reads " + QUrl(in.value("url").toString()).host();
    if (tool == "Task" || tool == "Agent") return "Starts a helper: " + oneLine(in.value("description").toString(), 50);
    if (tool == "AskUserQuestion") return QStringLiteral("Has a question");
    if (tool.startsWith("mcp__")) return "Uses " + tool.section("__", 1, 1).replace('_', ' ');
    return "Uses " + tool;
}

bool Agent::hook(const QJsonObject &e)
{
    const QString what = e.value("hook_event_name").toString();
    const bool helper = !e.value("agent_id").toString().isEmpty(); // from inside a subagent
    const QVariantMap before = map();
    const QString who = e.value("agent_id").toString();
    // Somebody does something: their own question is answered, those of others are not.
    auto goesOn = [&] {
        const bool answered = asking.removeIf([&](const Question &q) { return q.who == who || q.who == "?"; }) > 0;
        if (answered) message = asking.isEmpty() ? QString() : asking.last().text; // of those that are still open
        if (asking.isEmpty()) to("working");
    };
    auto asks = [&](const QString &one, const QString &text) {
        asking.removeIf([&](const Question &q) { return q.who == one; });
        asking.append({one, text});
        message = text;
        to("waiting");
    };
    hooked = true;
    if (name.isEmpty()) name = QStringLiteral("claude");
    if (state.isEmpty()) to("idle");
    if (const QString id = e.value("session_id").toString(); !id.isEmpty() && !helper) chat = id;
    if (const QString t = e.value("session_title").toString(); !t.isEmpty()) given = oneLine(t, 60);

    if (what == "SessionStart") {
        helpers = 0;
        detail.clear();
        if (e.value("source").toString() == "clear") { prompt.clear(); title.clear(); given.clear(); message.clear(); }
        if (e.value("source").toString() != "compact") to("idle"); // compacting happens in the middle of work
    } else if (what == "UserPromptSubmit") {
        const QString p = e.value("prompt").toString().trimmed();
        // Commands and notes from Claude Code itself are not what the work is about.
        if (!p.isEmpty() && !p.startsWith('/') && !p.startsWith('<')) prompt = oneLine(p, 60);
        detail.clear();
        message.clear();
        to("working");
    } else if (what == "PreToolUse") {
        const QString tool = e.value("tool_name").toString();
        if (!helper) detail = doing(tool, e.value("tool_input").toObject());
        if (tool == "AskUserQuestion" || tool == "ExitPlanMode")
            asks(who, oneLine(e.value("tool_input").toObject().value("questions").toArray().first().toObject().value("question").toString(), 200));
        else goesOn();
    } else if (what == "PostToolUse" || what == "PostToolUseFailure" || what == "PermissionDenied") {
        goesOn();
    } else if (what == "PermissionRequest") {
        asks(who, "May I? " + doing(e.value("tool_name").toString(), e.value("tool_input").toObject()));
    } else if (what == "Notification") {
        const QString type = e.value("notification_type").toString();
        if (type == "permission_prompt" || type == "elicitation_dialog" || type == "elicitation_url_dialog" || type == "agent_needs_input") {
            // It only repeats what somebody asked, without saying who.
            const QString text = oneLine(e.value("message").toString(), 200);
            if (asking.isEmpty()) asks("?", text);
            else if (asking.last().text.isEmpty()) message = asking.last().text = text;
        }
    } else if (what == "SubagentStart") {
        ++helpers;
    } else if (what == "SubagentStop") {
        helpers = qMax(0, helpers - 1);
        if (!who.isEmpty() && std::any_of(asking.cbegin(), asking.cend(), [&](const Question &q) { return q.who == who; })) goesOn();
    } else if (what == "PreCompact") {
        detail = QStringLiteral("Condenses the conversation");
        to("working");
    } else if (what == "Stop") {
        message = oneLine(e.value("last_assistant_message").toString(), 200);
        const auto left = e.value("background_tasks").toArray().size();
        detail = left ? QString("%1 in the background").arg(left) : QString();
        to(left ? "working" : "done");
    } else if (what == "StopFailure") {
        message = oneLine(e.value("last_assistant_message").toString(e.value("error").toString()), 200);
        detail = e.value("error").toString();
        to("failed");
    } else if (what == "Interrupt") {
        detail.clear();
        to("idle");
    } else if (what == "SessionEnd") {
        const QString why = e.value("reason").toString();
        if (why != "clear" && why != "resume") *this = Agent(); // the session goes on under a new number
    }
    return map() != before;
}

bool Agent::generic(const QString &title)
{
    static const QRegularExpression names("^(?:claude(?: code)?|codex)?$", QRegularExpression::CaseInsensitiveOption);
    return names.match(title.trimmed()).hasMatch();
}

QString Agent::fromTitle(const QString &raw, QString *rest)
{
    if (rest) *rest = raw;
    if (raw.size() < 2 || !raw.at(1).isSpace()) return {};
    const char16_t c = raw.at(0).unicode();
    const bool busy = (c >= 0x2800 && c <= 0x28FF) || (c >= 0x25D0 && c <= 0x25D3), calm = c == 0x2733 || c == 0x2736 || c == 0x273B || c == 0x273D || c == 0x2722;
    if (!busy && !calm) return {};
    if (rest) *rest = raw.mid(2).trimmed();
    return busy ? QStringLiteral("working") : QStringLiteral("idle");
}

QString Agent::fromCodexTitle(const QString &raw, QString *task)
{
    QStringList parts = raw.split(QStringLiteral(" | "));
    QString state = QStringLiteral("idle");
    static const QRegularExpression asks("^\\[ . \\] Action Required$");
    if (asks.match(parts.first()).hasMatch()) {
        parts.removeFirst();
        state = QStringLiteral("waiting");
    } else if (const QString s = fromTitle(parts.first(), &parts.first()); s == "working") state = s;
    if (!parts.isEmpty()) parts.removeLast(); // the folder
    if (task) *task = oneLine(parts.join(QStringLiteral(" | ")), 60);
    return state;
}
