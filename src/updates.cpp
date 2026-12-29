// axeTerm - is there a newer one? It asks GitHub, and only when it is told to. GPL-3.0-or-later.
#include "app.h"
#include "built.h"
#include "config.h"
#include "platform.h"
#include "writer.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QVersionNumber>

QString App::version() { return QStringLiteral(AXETERM_VERSION) + (*AXETERM_COMMIT && !AXETERM_RELEASE ? " (" + QString(AXETERM_COMMIT).left(7) + (AXETERM_CHANGED ? "+)" : ")") : QString()); }

// What brings the newest version, for a tab. Nothing if the folder that this one was built from is gone.
QString App::updateCommand() const
{
    if (AXETERM_RELEASE || m_release) return {}; // it came as a package
    const QString source = m_source.isEmpty() ? QStringLiteral(AXETERM_SOURCE) : m_source, script = source + "/scripts/self-update.sh";
    if (!QFileInfo::exists(source + "/.git") || !QFileInfo::exists(script)) return {};
    return Platform::joinWords({"bash", script, QStringLiteral(AXETERM_BUILD)});
}

void App::checkForUpdates(const QJSValue &then)
{
    const auto tell = [this, then](const QVariantMap &m) {
        if (then.isCallable()) then.call({m_component.engine()->toScriptValue(m)});
    };
    askForUpdates(tell);
}

void App::askForUpdates(const std::function<void(const QVariantMap &)> &tell)
{
    const QString mine = QStringLiteral(AXETERM_COMMIT), page = QStringLiteral("https://github.com/masterunix/axeTerm/");
    const bool release = AXETERM_RELEASE || m_release;
    if (mine.isEmpty() && !release && m_updates.isEmpty()) { tell({{"wrong", tr("This axeTerm does not know which version it was built from.")}}); return; }
    if (!m_net) m_net = new QNetworkAccessManager(this);
    const QString api = QStringLiteral("https://api.github.com/repos/masterunix/axeTerm/");
    QNetworkRequest r(m_updates.isEmpty() ? QUrl(api + (release ? QStringLiteral("releases/latest") : "compare/" + mine + "...master")) : m_updates);
    r.setRawHeader("User-Agent", "axeTerm"); // GitHub wants one. Nothing about you
    r.setRawHeader("Accept", "application/vnd.github+json");
    r.setTransferTimeout(15000);
    QNetworkReply *a = m_net->get(r);
    connect(a, &QNetworkReply::finished, this, [a, tell, mine, release, page] {
        a->deleteLater();
        const int code = a->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (code == 404 && release) { tell({{"wrong", tr("There is no release on GitHub.")}}); return; }
        if (code == 404) { tell({{"wrong", tr("GitHub does not know the version that this one was built from (%1). It is only here.").arg(mine.left(7))}}); return; }
        if (code == 403 || code == 429) { tell({{"wrong", tr("GitHub answers no more questions from here for now. Try again in an hour.")}}); return; }
        if (a->error() != QNetworkReply::NoError) { tell({{"wrong", tr("GitHub could not be reached: %1").arg(a->errorString())}}); return; }
        const QJsonObject o = QJsonDocument::fromJson(a->read(32'000'000)).object();
        if (release) {
            static const QRegularExpression entry("^\\s*[-*] +(.+)$", QRegularExpression::MultilineOption), marks("[*`_]{1,2}");
            const QVersionNumber there = QVersionNumber::fromString(o.value("tag_name").toString().remove(QRegularExpression("^v")));
            if (there.isNull()) { tell({{"wrong", tr("GitHub's answer made no sense.")}}); return; }
            QStringList changes;
            for (auto i = entry.globalMatch(o.value("body").toString()); i.hasNext() && changes.size() < 50;) changes << i.next().captured(1).remove(marks).simplified().left(120);
            const QString at = o.value("html_url").toString();
            const bool newer = there > QVersionNumber::fromString(QStringLiteral(AXETERM_VERSION));
            tell({{"state", newer ? "newer" : "current"}, {"count", newer ? 1 : 0}, {"version", there.toString()}, {"changes", changes}, {"page", at.startsWith(page) ? at : page + "releases"}});
            return;
        }
        const QString status = o.value("status").toString();
        if (!QStringList{"ahead", "identical", "behind", "diverged"}.contains(status)) { tell({{"wrong", tr("GitHub's answer made no sense.")}}); return; }
        const int count = qBound(0, o.value("ahead_by").toInt(), 1'000'000); // what it has and this one has not
        QStringList changes; // the latest first
        const QJsonArray l = o.value("commits").toArray();
        for (qsizetype i = l.size(); i-- > 0 && changes.size() < 50;) changes << l[i].toObject().value("commit").toObject().value("message").toString().section('\n', 0, 0).simplified().left(120);
        tell({{"state", count ? "newer" : "current"}, {"count", count}, {"changes", changes}});
    });
}

// Once a day, if somebody wants that. Every window may be an axeTerm of its own, and one of them is enough.
void App::lookForUpdates()
{
    if (!Config::instance()->value("check-for-updates").toBool()) return;
    const QString file = QFileInfo(sessionFile()).absolutePath() + "/updates";
    const QDateTime last = QFileInfo(file).lastModified();
    if (last.isValid() && last.secsTo(QDateTime::currentDateTime()) < 24 * 3600 && last <= QDateTime::currentDateTime()) return;
    QFile f(file);
    if (!QDir().mkpath(QFileInfo(file).absolutePath()) || !f.open(QIODevice::WriteOnly)) return;
    f.write(QByteArray::number(QDateTime::currentSecsSinceEpoch()) + '\n');
    f.close();
    askForUpdates([](const QVariantMap &m) {
        if (const QString v = m["version"].toString(); !v.isEmpty() && m["count"].toInt()) emit Api::instance()->said(tr("axeTerm %1 is there. \"Check for updates\" shows what is new").arg(v));
        else if (const int n = m["count"].toInt()) emit Api::instance()->said(n == 1 ? tr("There is a newer axeTerm. \"Check for updates\" shows what is new") : tr("There is a newer axeTerm, with %1 changes. \"Check for updates\" shows them").arg(n));
    });
}
