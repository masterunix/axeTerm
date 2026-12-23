// axeTerm - asks the AI program the user has chosen. GPL-3.0-or-later.
#include "ai.h"
#include "platform.h"
#include "config.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringDecoder>

Ai::~Ai()
{
    if (!m_process) return;
    m_process->disconnect(this);
    m_process->kill();
    m_process->waitForFinished(300);
}

// A bare name stands for the right way to call that program. It gets text and
// returns text: whatever is on the screen may have been written by somebody
// else, so the AI that reads it must not have any tools at hand.
QStringList Ai::commandFor(const QString &setting)
{
    const QStringList own = Platform::splitWords(setting);
    if (own.size() != 1) return own;
    if (own[0] == "claude")
        return {"claude", "-p", "--safe-mode", "--tools", "", "--no-session-persistence", "--output-format", "stream-json", "--include-partial-messages", "--verbose"};
    if (own[0] == "codex") return {"codex", "exec", "--sandbox", "read-only", "--skip-git-repo-check", "--ephemeral", "-"};
    return own;
}

QStringList Ai::installed() const
{
    QStringList l;
    for (const char *n : {"claude", "codex"})
        if (!QStandardPaths::findExecutable(n).isEmpty()) l << n;
    return l;
}

QString Ai::name() const
{
    const QStringList c = commandFor(Config::instance()->value("ai-command").toString());
    return c.isEmpty() ? QString() : QFileInfo(c[0]).fileName();
}

QString Ai::redact(QString t)
{
    static const QRegularExpression block("-----BEGIN [A-Z ]*PRIVATE KEY-----.*?(?:-----END [A-Z ]*PRIVATE KEY-----|$)", QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression known(
        "\\b(?:sk-[A-Za-z0-9_-]{16,}|gh[pousr]_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|glpat-[A-Za-z0-9_-]{16,}|xox[abprs]-[A-Za-z0-9-]{10,}"
        "|(?:AKIA|ASIA)[A-Z0-9]{16}|AIza[A-Za-z0-9_-]{30,}|npm_[A-Za-z0-9]{30,}|eyJ[A-Za-z0-9_-]{10,}\\.[A-Za-z0-9_-]{10,}\\.[A-Za-z0-9_-]+)");
    static const QRegularExpression named("((?:pass(?:word|wd|phrase)?|secret|token|api[_-]?key|access[_-]?key|authorization|credential)s?[\"']?\\s*[=:]\\s*(?:bearer\\s+|basic\\s+)?[\"']?)([^\\s\"',;]{4,})",
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression inUrl("(\\w+://[^\\s/:@]+:)[^\\s/@]+(@)");
    t.replace(block, "[private key removed]");
    t.replace(known, "[removed]");
    t.replace(inUrl, "\\1[removed]\\2");
    t.replace(named, "\\1[removed]");
    return t;
}

QString Ai::clean(const QString &text) const
{
    QString t = text;
    // The end of an output is where the errors are, but the start says what it was.
    if (constexpr qsizetype most = 16000; t.size() > most) t = t.left(3000) + "\n[...]\n" + t.right(most - 3000);
    return Config::instance()->value("ai-redact").toBool() ? redact(t) : t;
}

void Ai::ask(const QString &prompt)
{
    if (m_process) return;
    QStringList c = commandFor(Config::instance()->value("ai-command").toString());
    if (c.isEmpty()) { emit finished(tr("No AI chosen yet")); return; }
    m_rest.clear();
    m_error.clear();
    m_any = false;
    m_decode = QStringDecoder(QStringDecoder::Utf8);
    m_held.clear();
    m_json = c.contains("stream-json");
    m_process = new QProcess(this);
    auto env = QProcessEnvironment::systemEnvironment();
    for (const char *k : {"AXETERM_PANE", "AXETERM_SOCKET"}) env.remove(k); // it is no agent in a pane
    m_process->setProcessEnvironment(env);
    m_process->setWorkingDirectory(QDir::tempPath()); // nothing of a project to pick up
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] { read(false); });
    connect(m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus how) {
        read(true);
        const QString said = QString::fromUtf8(m_process->readAllStandardError()).trimmed();
        // Half an answer is still a failure.
        const bool bad = code != 0 || how == QProcess::CrashExit;
        end(!m_error.isEmpty() ? m_error : bad ? (said.isEmpty() ? tr("%1 ended with code %2").arg(name()).arg(code) : said.right(400)) : QString());
    });
    connect(m_process, &QProcess::errorOccurred, this, [this, c](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) end(tr("Could not start %1").arg(c[0]));
    });
    emit busyChanged();
    m_process->start(c.takeFirst(), c);
    if (!m_process) return;
    m_process->write(prompt.toUtf8());
    m_process->closeWriteChannel();
}

void Ai::read(bool last)
{
    m_rest += m_process->readAllStandardOutput();
    if (!m_json) {
        // Characters and codes may arrive in pieces: what is not complete waits for the rest.
        m_held += m_decode(m_rest);
        m_rest.clear();
        static const QRegularExpression codes("\x1b\\[[0-?]*[ -/]*[@-~]|\x1b\\][^\\x07\\x1b]*(?:\\x07|\x1b\\\\)|\x1b[ -/]*[0-Z\\\\^-~]|[\\x00-\\x08\\x0b-\\x1f]"),
            open("\x1b(?:\\[[0-?]*[ -/]*|\\][^\\x07\\x1b]*\x1b?|[ -/]*)?$");
        const auto rest = open.match(m_held);
        const qsizetype n = rest.hasMatch() && (last || m_held.size() - rest.capturedStart() < 4096) ? rest.capturedStart() : m_held.size();
        const QString t = m_held.first(n).remove(codes);
        m_held.remove(0, n);
        if (!t.isEmpty()) { m_any = true; emit text(t); }
        return;
    }
    if (last && !m_rest.endsWith('\n')) m_rest += '\n';
    for (qsizetype nl; (nl = m_rest.indexOf('\n')) >= 0; m_rest.remove(0, nl + 1)) {
        const QJsonObject o = QJsonDocument::fromJson(m_rest.first(nl)).object();
        const QString type = o.value("type").toString();
        if (type == "stream_event") {
            const QJsonObject d = o.value("event").toObject().value("delta").toObject();
            if (d.value("type").toString() == "text_delta") { m_any = true; emit text(d.value("text").toString()); }
        } else if (type == "result") {
            const QString all = o.value("result").toString();
            if (o.value("is_error").toBool()) m_error = all.isEmpty() ? tr("Something went wrong there") : all;
            else if (!m_any && !all.isEmpty()) { m_any = true; emit text(all); }
        }
    }
}

void Ai::end(const QString &error)
{
    if (!m_process) return;
    m_process->disconnect(this);
    m_process->deleteLater();
    m_process = nullptr;
    emit busyChanged();
    emit finished(error);
}

void Ai::stop()
{
    if (!m_process) return;
    m_process->disconnect(this);
    m_process->terminate();
    QProcess *p = m_process;
    if (!p->waitForFinished(300)) p->kill();
    end(tr("Stopped"));
}
