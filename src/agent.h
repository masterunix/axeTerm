// axeTerm - what an AI agent in a pane is up to. GPL-3.0-or-later.
#pragma once
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// Claude Code tells us through hooks (see resources/claude). For the others,
// and without the hooks, the title and the flow of output have to do.
// Better than both is the program status protocol (OSC 7501), which Claude Code
// speaks by itself to terminals that say they understand it.
struct Report {
    QString state, kind, app, title, message; // state as below, or empty to clear
    int progress = -1;
};

struct Agent {
    QString name;                     // empty: no agent here
    QString state;                    // idle | working | waiting | done | failed
    QString detail;                   // "Edits main.cpp"
    QString message;                  // what it said last, or what it asks
    QString prompt, title, given;     // where a name for the task may come from
    qint64 since = 0;                 // ms since the epoch: when this state began
    QString chat;                     // the number of the conversation, if the hooks told
    int helpers = 0;                  // subagents at work
    struct Question { QString who, text; };
    QList<Question> asking;           // open ones, the latest last: "" is the agent itself, otherwise a helper; "?" is not known
    bool unseen = false;              // finished or asked while nobody looked
    bool hooked = false;              // it reports by itself
    bool reported = false;            // through OSC 7501, which then has the last word about the state

    QString task() const { return !given.isEmpty() ? given : !title.isEmpty() ? title : prompt; }
    QVariantMap map() const;
    QVariantMap keep(bool words) const; // all of it, for the next axeTerm; words: what was said, too
    static Agent kept(const QVariantMap &m);
    void to(const QString &newState);
    // One event of Claude Code's hooks. True if anything changed.
    bool hook(const QJsonObject &event);
    static bool generic(const QString &title); // "Claude Code" says nothing about the task
    // Codex: "⠋ Fix the tabs | folder", "[ ! ] Action Required | Fix the tabs | folder", and without a sign when it is done.
    static QString fromCodexTitle(const QString &raw, QString *task);
    // Titles like "⠂ Fix the tabs", "◐ Fix the tabs" and "✳ Fix the tabs": the state, and the rest without the sign.
    static QString fromTitle(const QString &raw, QString *rest);
};
