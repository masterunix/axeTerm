// axeTerm - what an AI agent in a pane is up to. GPL-3.0-or-later.
#pragma once
#include <QJsonObject>
#include <QString>
#include <QVariantMap>

// Claude Code tells us through hooks (see resources/claude). For the others,
// and without the hooks, the title and the flow of output have to do.
struct Agent {
    QString name;                     // empty: no agent here
    QString state;                    // idle | working | waiting | done | failed
    QString detail;                   // "Edits main.cpp"
    QString message;                  // what it said last, or what it asks
    QString prompt, title, given;     // where a name for the task may come from
    qint64 since = 0;                 // ms since the epoch: when this state began
    int helpers = 0;                  // subagents at work
    bool unseen = false;              // finished or asked while nobody looked
    bool hooked = false;              // it reports by itself

    QString task() const { return !given.isEmpty() ? given : !title.isEmpty() ? title : prompt; }
    QVariantMap map() const;
    void to(const QString &newState);
    // One event of Claude Code's hooks. True if anything changed.
    bool hook(const QJsonObject &event);
    // Codex: "⠋ Fix the tabs | folder", "[ ! ] Action Required | Fix the tabs | folder", and without a sign when it is done.
    static QString fromCodexTitle(const QString &raw, QString *task);
    // Titles like "⠂ Fix the tabs" and "✳ Fix the tabs": the state, and the rest without the sign.
    static QString fromTitle(const QString &raw, QString *rest);
};
