// axeTerm - drives the real window with simulated input. GPL-3.0-or-later.
#include "platform.h"
#include "alone.h"
#include "api.h"
#include "app.h"
#include "config.h"
#include "glyphs.h"
#include "session.h"
#include "terminalview.h"
#include "watch.h"
#include "writer.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QDesktopServices>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QMimeData>
#include <QProcess>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQuickStyle>
#include <QQuickTextDocument>
#include <QTextBlock>
#include <QTextDocument>
#include <QSGRendererInterface>
#include <QScreen>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <QtTest>

// Qt swaps the two on a Mac: there its Control is the command key.
#ifdef Q_OS_MACOS
static constexpr auto kCtrl = Qt::MetaModifier;
#else
static constexpr auto kCtrl = Qt::ControlModifier;
#endif
static QStringList g_warnings;
static QtMessageHandler g_previous;

class TestUi : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    std::unique_ptr<QQmlEngine> m_engine;
    std::unique_ptr<Config> m_cfg;
    std::unique_ptr<App> m_app;
    QQuickWindow *m_win = nullptr;

    void act(const QString &spec) { emit m_app->action(m_win, spec); QCoreApplication::processEvents(); }
    QVariant js(const QString &expression)
    {
        QQmlExpression e(qmlContext(m_win), m_win, expression);
        const QVariant v = e.evaluate();
        if (e.hasError()) qWarning().noquote() << e.error().toString();
        return v;
    }
    int tabs() { return js("tabModel.count").toInt(); }
    int current() { return js("current").toInt(); }
    int panes() { return js("page.panes.length").toInt(); }
    TerminalView *term() { return qobject_cast<TerminalView *>(js("term").value<QObject *>()); }
    QQuickItem *strip() { return js("strip").value<QQuickItem *>(); }
    void set(const QString &k, const QVariant &v) { m_cfg->set(k, v); QTest::qWait(30); }
    void moveMouse(QPoint p) { QTest::mouseMove(m_win, p); QTest::qWait(20); }
    void key(Qt::Key k, Qt::KeyboardModifiers m = {}) { QTest::keyClick(m_win, k, m); QTest::qWait(10); }
    void newTabKey()
    {
#ifdef Q_OS_MACOS
        key(Qt::Key_T, Qt::ControlModifier); // the command key
#else
        key(Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
#endif
    }
    void type(const QByteArray &s) { type(s.constData()); }
    void type(const char *s) { for (; *s; ++s) QTest::keyClick(m_win, *s); QTest::qWait(10); }
    void drag(QPoint from, QPoint to)
    {
        moveMouse(from);
        QTest::mousePress(m_win, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 8; ++i) moveMouse(from + (to - from) * i / 8);
        QTest::mouseRelease(m_win, Qt::LeftButton, {}, to);
        QTest::qWait(30);
    }

    // Runs a helper the way a program in the current pane would.
    QByteArray ctl(const QStringList &args, const QByteArray &in = {}, int *code = nullptr, const char *program = AXECTL)
    {
        QProcess p;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("AXETERM_PANE", term()->paneId());
        env.insert("AXETERM_SOCKET", App::ownSocket());
        p.setProcessEnvironment(env);
        p.start(program, args);
        p.write(in);
        p.closeWriteChannel();
        QElapsedTimer t;
        t.start();
        while (p.state() != QProcess::NotRunning && t.elapsed() < 5000) QTest::qWait(5);
        if (code) *code = p.exitCode();
        return p.readAllStandardOutput();
    }
    // cat echoes what is typed, so a shell's report has to come from a file
    void ghosttyFolder(const QByteArray &dir)
    {
        QMetaObject::invokeMethod(term(), "printForTest", Q_ARG(QByteArray, "\x1b]7;file://localhost" + dir + "\x1b\\"));
    }
    QString script(const QString &name, const QByteArray &text)
    {
        QDir().mkpath(QFileInfo(m_dir.filePath(name)).absolutePath());
        QFile f(m_dir.filePath(name));
        if (!f.open(QIODevice::WriteOnly)) qFatal("cannot write");
        f.write(text);
        f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        return f.fileName();
    }

    // What is written in a panel and can be seen: none of it may lie over something else, run out of its box or out of the window
    QStringList clashes(const QString &panel)
    {
        QStringList out;
        QList<std::pair<QString, QRectF>> seen;
        const QRectF all(-1, -1, m_win->width() + 2, m_win->height() + 2);
        const std::function<void(QQuickItem *, QRectF, QRectF)> walk = [&](QQuickItem *i, QRectF within, QRectF box) {
            if (!i->isVisible() || i->opacity() <= 0) return;
            const QRectF own = i->mapRectToScene(QRectF(0, 0, i->width(), i->height()));
            if (i->clip()) within &= own;
            if (i->inherits("QQuickRectangle") && own.width() > 20) box = own.adjusted(-1, -1, 1, 1);
            if (const QString text = i->property("text").toString().simplified(); !text.isEmpty() && i->inherits("QQuickText")) {
                const double w = i->property("contentWidth").toDouble(), h = i->property("contentHeight").toDouble();
                const int how = i->property("effectiveHorizontalAlignment").toInt();
                const QRectF full = i->mapRectToScene(QRectF(how & Qt::AlignRight ? i->width() - w : how & Qt::AlignHCenter ? (i->width() - w) / 2 : 0, 0, w, h)), at = full & within;
                if (at.width() > 1 && at.height() > 1) {
                    if (!all.contains(at)) out << "\"" + text + "\" runs out of the window";
                    else if (at.left() < box.left() || at.right() > box.right()) out << "\"" + text + "\" runs out of its box";
                    for (const auto &[other, there] : std::as_const(seen)) if (const QRectF both = at & there; both.width() > 2 && both.height() > 4) out << "\"" + text + "\" lies over \"" + other + "\"";
                    seen << std::pair(text, at);
                }
            }
            for (QQuickItem *c : i->childItems()) walk(c, within, box);
        };
        const QRectF everything(-1e5, -1e5, 2e5, 2e5);
        auto *item = js(panel).value<QQuickItem *>();
        if (item) walk(item, everything, everything);
        if (seen.isEmpty()) out << "nothing is written in " + panel;
        return out;
    }
    QList<QUrl> m_opened; // in a browser, if somebody listens for that
    void print(const QByteArray &b) { QMetaObject::invokeMethod(term(), "printForTest", Q_ARG(QByteArray, b)); }
    QStringList offered() { QStringList l; for (const QVariant &v : js("palette.hits.map(h => h.title)").toList()) l << v.toString(); return l; }

public slots:
    void opened(const QUrl &url) { m_opened << url; }

private slots:
    void initTestCase()
    {
        g_previous = qInstallMessageHandler([](QtMsgType t, const QMessageLogContext &c, const QString &m) {
            if (t != QtDebugMsg && t != QtInfoMsg && m.contains(".qml")) g_warnings << m;
            g_previous(t, c, m);
        });
        QCOMPARE(QGuiApplication::platformName(), QString("offscreen")); // nothing shows on a desktop
        qputenv("HOME", m_dir.path().toUtf8());
        qputenv("SHELL", "/bin/sh");
        Platform::completeEnvironment(); // as main() does
        qputenv("AXETERM_SOCKET", (m_dir.path() + "/s").toUtf8());
        qputenv("TMUX_TMPDIR", m_dir.path().toUtf8()); // never the tmux of whoever runs this
        qputenv("XDG_STATE_HOME", m_dir.path().toUtf8());
        QQuickStyle::setStyle("Basic");
        QGuiApplication::setQuitOnLastWindowClosed(false);
        QFile f(m_dir.filePath("config"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("look = neon-cyan\nwindow-width = 1000\nwindow-height = 600\ncommand = cat\nconfirm-close = false\n");
        f.close();
        m_engine = std::make_unique<QQmlEngine>();
        m_cfg = std::make_unique<Config>(f.fileName());
        m_app = std::make_unique<App>(m_engine.get(), m_cfg.get());
        QVERIFY(App::sessionFile().startsWith(m_dir.path())); // nothing of whoever runs this
    }
    void init()
    {
        g_warnings.clear();
        m_app->clearRecent();
        set("tab-position", "top");
        m_app->newWindow();
        m_win = qobject_cast<QQuickWindow *>(QGuiApplication::topLevelWindows().last());
        QVERIFY(m_win);
        QVERIFY(QTest::qWaitForWindowExposed(m_win));
        m_win->requestActivate();
        QTRY_VERIFY(term() && term()->hasActiveFocus());
    }
    void cleanup()
    {
        m_win->setProperty("closing", true);
        m_win->close();
        QTest::qWait(20);
        QVERIFY2(g_warnings.isEmpty(), qPrintable(g_warnings.join('\n')));
    }

    // What the menus of a Mac would show now: path, and the entry. macmenu.mm only draws it.
    QList<std::pair<QString, QVariantMap>> menusNow(QObject *menus)
    {
        QVariant v;
        QMetaObject::invokeMethod(menus, "tree", Q_RETURN_ARG(QVariant, v), Q_ARG(QVariant, -1));
        if (v.userType() == qMetaTypeId<QJSValue>()) v = v.value<QJSValue>().toVariant();
        QList<std::pair<QString, QVariantMap>> l;
        const std::function<void(const QVariantList &, const QString &)> walk = [&](const QVariantList &items, const QString &in) {
            for (const QVariant &i : items) {
                const QVariantMap e = i.toMap();
                if (e.isEmpty()) continue;
                const QString path = in.isEmpty() ? e["title"].toString() : in + " > " + e["title"].toString();
                l.append({path, e});
                walk(e["items"].toList(), path);
            }
        };
        walk(v.toList(), {});
        return l;
    }
    void theMenusOfAMac()
    {
        QQmlComponent c(m_engine.get(), QUrl("qrc:/axeterm/ui/MacMenu.qml"));
        const std::unique_ptr<QObject> menus(c.create());
        QVERIFY2(menus, qPrintable(c.errorString()));
        const auto now = menusNow(menus.get());
        // Every entry of iTerm2's is there, at the same place. These are left out, because axeTerm does not have it, or does it by itself.
        const QStringList without = {
            "axeTerm > Show Tip of the Day", "axeTerm > Companion Device Settings", "axeTerm > Suppressed Alerts…", "axeTerm > Toggle Debug Logging", "axeTerm > Save Retrospective Debug Logs",
            "axeTerm > Copy Performance Stats", "axeTerm > Capture GPU Frame", "axeTerm > Check Settings Control Truncation", "axeTerm > Install Shell Integration",
            "axeTerm > Reinstall Claude Code Integration", "axeTerm > Uninstall Claude Code Integration", "axeTerm > Remove Recent Profiles from Dock Menu", "axeTerm > Install Claude Code Integration",
            "Shell > Archives", "Shell > Workgroups", "Shell > Broadcast Input > Show Background Pattern Indicator", "Shell > Broadcast Input > Current Session is Broadcast Source", "Shell > Toggle Buffer Input",
            "Shell > tmux > Force Detach", "Shell > tmux > New Tmux Window", "Shell > tmux > Pause Pane", "Shell > ssh > Remote host can control axeTerm", "Shell > Page Setup…",
            "Edit > Paste Special > Paste Faster", "Edit > Paste Special > Paste Slowly Faster", "Edit > Paste Special > Paste Slower", "Edit > Paste Special > Paste Slowly Slower", "Edit > Paste Special > Limit Multi-Line Paste Warning to Shell Prompt",
            "Edit > Paste Special > Prompt to Convert Tabs to Spaces when Pasting", "Edit > Paste Special > Warn Before Pasting One Line Ending in a Newline at Shell Prompt",
            "Edit > Replace Selection > Replace with Pretty-Printed JSON", "Edit > Replace Selection > Replace with Base 64-Encoded Value", "Edit > Replace Selection > Replace with Base 64-Decoded Value", // shown, not replaced
            "Edit > Selection Respects Soft Boundaries", "Edit > Find > Select Matches", "Edit > Find > Find All Smart Selection Matches", "Edit > Find > Pick Result to Open", "Edit > Marks and Annotations > Annotate Selection",
            "Edit > Marks and Annotations > Alerts > Alert on Marks in Offscreen Sessions", "Edit > Marks and Annotations > Alerts > Show Modal Alert Box", "Edit > Marks and Annotations > Alerts > Post Notification",
            "Edit > Marks and Annotations > Alerts > Play a Sound", "Edit > Set Named Mark", // a note is its name
            "View > Show Tabs in Fullscreen", "View > Toolbelt > Set Default Width", "View > Disable Transparency for Active Window", "View > Zoom In on Selection", "View > Zoom Out", "View > Show Clippings", "View > Show Inline Chat",
            "View > Show Session Note", "View > Auto Composer", "View > Size Changes Update Profile", "Session > Open AI Chat…", "Session > Triggers > Enable Triggers in Interactive Apps", "Session > Terminal State",
            "Scripts > Manage > Open Python REPL", "Scripts > Manage > Manage Dependencies…", "Scripts > Manage > Install Python Runtime", "Scripts > Manage > Install Already-Downloaded Python Runtime", "Scripts > Manage > Import…",
            "Scripts > Manage > Export…", "Scripts > Manage > Console", "Window > Arrangements > Restore Window Arrangement as Tabs", "Window > Arrangements > Change Profile in Arrangement…",
            "Window > Tab > Move Tab > Move Selected Tabs to New Window", "Window > Split Pane > Select Split Pane > Previous Peer", "Window > Split Pane > Select Split Pane > Next Peer", "Window > Split Pane > Floating Panes > Bring to Front",
            "Window > Split Pane > Floating Panes > Send to Back", "Window > Split Pane > Floating Panes > Select Next Floating Pane", "Window > Split Pane > Lock Split Pane Width", "Window > Lock Layout", "Window > Lock Location",
            "Window > Notify on Status Change", "Window > AI Chats", "Window > Cockpit", "Help > GPU Renderer Availability"};
        QFile file(QFINDTESTDATA("iterm2-menus.txt"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QStringList missing, unneeded = without, ours;
        for (const auto &[path, e] : now) ours << path;
        qsizetype last = -1;
        for (QString path : QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts)) {
            path.replace("iTerm2", "axeTerm").replace("Preferences…", "Settings…").replace("Open In New Window", "Open in New Window").replace("Bring All To Front", "Bring All to Front");
            if (std::any_of(without.cbegin(), without.cend(), [&](const QString &w) { return path == w || path.startsWith(w + " > "); })) { unneeded.removeAll(path); continue; }
            const qsizetype at = ours.indexOf(path);
            if (at < 0) missing << path;
            else { QVERIFY2(at > last, qPrintable(path + " is not where iTerm2 has it")); last = at; }
        }
        QVERIFY2(missing.isEmpty(), qPrintable(missing.join('\n')));
        QVERIFY2(unneeded.isEmpty(), qPrintable("is there after all, or never was: " + unneeded.join(", ")));
        // What they do is something that axeTerm knows.
        QFile source(":/axeterm/ui/TerminalWindow.qml");
        QVERIFY(source.open(QIODevice::ReadOnly));
        const QString all = QString::fromUtf8(source.readAll());
        for (const auto &[path, e] : now) {
            const QString name = e["action"].toString().section(':', 0, 0);
            if (e.contains("items") || !e["native"].toString().isEmpty() || name.isEmpty() || name == "call") continue;
            QVERIFY2(all.contains("case \"" + name + "\":"), qPrintable(path + ": " + name));
        }
        // And they tell how things are.
        const auto entry = [&](const QString &path) { for (const auto &[p, e] : menusNow(menus.get())) if (p == path) return e; return QVariantMap(); };
        const auto on = [&](const QString &path) { return entry(path)["on"].toBool(); };
        const auto can = [&](const QString &path) { return entry(path)["can"].toBool(); };
        const auto choose = [&](const QString &path) { const QString a = entry(path)["action"].toString(); QMetaObject::invokeMethod(menus.get(), "run", Q_ARG(QVariant, a)); QCoreApplication::processEvents(); };
        QVERIFY(!can("Edit > Copy"));
        term()->selectAll();
        type("words");
        QTRY_VERIFY(term()->screenText().contains("words"));
        choose("Edit > Select All");
        QVERIFY(can("Edit > Copy") && can("Edit > Open Selection"));
        choose("Edit > Copy");
        QVERIFY(QGuiApplication::clipboard()->text().contains("words"));
        QVERIFY(!on("View > Show Cursor Guide"));
        choose("View > Show Cursor Guide");
        QVERIFY(on("View > Show Cursor Guide"));
        choose("View > Show Cursor Guide");
        choose("Shell > New Tab");
        QCOMPARE(tabs(), 2);
        const auto titled = [&](const QString &in) { int n = 0; for (const auto &[p, e] : menusNow(menus.get())) if (p.startsWith(in + " > ") && e["action"].toString().startsWith("goto_tab:")) ++n; return n; };
        QCOMPARE(titled("Window > Tab > Select Tab"), 2);
        choose("Session > Bury Session");
        QCOMPARE(tabs(), 1);
        for (const auto &[p, e] : menusNow(menus.get())) if (p.startsWith("Session > Buried Sessions > ")) { QVERIFY(e["can"].toBool()); QMetaObject::invokeMethod(menus.get(), "run", Q_ARG(QVariant, e["action"])); break; }
        QCOMPARE(tabs(), 2);
        // What has the keyboard is meant: a field, a panel, or a question that waits for its answer.
        act("search");
        type("find me");
        choose("Edit > Select All");
        choose("Edit > Cut");
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("find me"));
        choose("Edit > Paste");
        QCOMPARE(js("activeFocusItem.text").toString(), QString("find me"));
        choose("Shell > Close");
        QCOMPARE(tabs(), 2);
        QTRY_VERIFY(term()->hasActiveFocus());
        js("ask('Sure?', '', 'Yes', () => {})");
        choose("Shell > Close");
        QCOMPARE(tabs(), 2);
        key(Qt::Key_Escape);
        choose("Shell > Close");
        QTRY_COMPARE(tabs(), 1);
    }
    void updatesAreFound()
    {
        const auto from = [&](const char *name, const QByteArray &answer) { QFile f(m_dir.filePath(name)); if (f.open(QIODevice::WriteOnly)) f.write(answer); return QUrl::fromLocalFile(f.fileName()); };
        QDesktopServices::setUrlHandler("https", this, "opened");
        const auto back = qScopeGuard([&] { m_app->updatesFrom({}, {}); QDesktopServices::unsetUrlHandler("https"); });
        const auto heading = [&] { return js("dialog.open").toBool() ? js("dialog.heading").toString() : QString(); };
        const auto body = [&] { return js("dialog.body").toString(); };
        // One that is there already
        m_app->updatesFrom(from("same.json", R"({"status":"identical","ahead_by":0,"commits":[]})"), m_dir.path());
        act("check_updates");
        QTRY_COMPARE(heading(), QString("axeTerm is up to date"));
        key(Qt::Key_Escape);
        // Newer ones: the latest first, and what they say is text and nothing else
        QJsonArray commits;
        for (int i = 1; i <= 9; ++i) commits << QJsonObject{{"commit", QJsonObject{{"message", QString("Change <b>%1</b>\n\nand more about it").arg(i)}}}};
        const QUrl newer = from("newer.json", QJsonDocument(QJsonObject{{"status", "ahead"}, {"ahead_by", 9}, {"commits", commits}}).toJson());
        m_app->updatesFrom(newer, m_dir.filePath("nowhere"));
        act("check_updates");
        QTRY_COMPARE(heading(), QString("9 changes since your version"));
        QVERIFY2(body().startsWith("• Change <b>9</b>\n• Change <b>8</b>\n") && body().contains("… and 2 more"), qPrintable(body()));
        QCOMPARE(js("dialog.verb").toString(), QString("Open the page")); // the folder it was built from is gone
        key(Qt::Key_Escape);
        // With the folder it is done in a tab, which stays until somebody has read it
        const QString source = m_dir.filePath("source it is from");
        QVERIFY(QDir().mkpath(source + "/.git") && QDir().mkpath(source + "/scripts"));
        QFile script(source + "/scripts/self-update.sh");
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("echo updating \"$1\" > " + m_dir.filePath("updated").toUtf8() + "; echo that was all\n");
        script.close();
        m_app->updatesFrom(newer, source);
        act("check_updates");
        QTRY_COMPARE(js("dialog.verb").toString(), QString("Update"));
        QTRY_VERIFY(js("dialog.open").toBool());
        const int before = tabs();
        key(Qt::Key_Return);
        QCOMPARE(tabs(), before + 1);
        QTRY_VERIFY(term()->screenText().contains("that was all"));
        QFile done(m_dir.filePath("updated"));
        QVERIFY(done.open(QIODevice::ReadOnly) && done.readAll().startsWith("updating /"));
        QTest::qWait(100);
        QCOMPARE(tabs(), before + 1);
        // One that was downloaded looks for the next release, and does not build anything
        const auto release = [&](const QByteArray &tag, const QByteArray &page) {
            return from("release.json", "{\"tag_name\":\"" + tag + "\",\"html_url\":\"" + page + "\",\"body\":\"## New\\n- **Faster** `start`\\r\\n* A second thing\\n\\nand text\"}");
        };
        m_app->updatesFrom(release("v99.1.0", "https://github.com/masterunix/axeTerm/releases/tag/v99.1.0"), source, true);
        act("check_updates");
        QTRY_COMPARE(heading(), QString("axeTerm 99.1.0 is there"));
        QVERIFY2(body().endsWith("New in it:\n• Faster start\n• A second thing"), qPrintable(body()));
        QCOMPARE(js("dialog.verb").toString(), QString("Download"));
        key(Qt::Key_Return);
        QCOMPARE(m_opened, QList<QUrl>{QUrl("https://github.com/masterunix/axeTerm/releases/tag/v99.1.0")});
        m_opened.clear();
        m_app->updatesFrom(release("v99.1.0", "https://example.org/not/ours"), source, true);
        act("check_updates");
        QTRY_VERIFY(js("dialog.open").toBool());
        key(Qt::Key_Return);
        QTest::qWait(100);
        QCOMPARE(m_opened, QList<QUrl>{QUrl("https://github.com/masterunix/axeTerm/releases")}); // never anywhere else
        m_app->updatesFrom(release("v0.0.1", ""), source, true);
        act("check_updates");
        QTRY_COMPARE(heading(), QString("axeTerm is up to date"));
        key(Qt::Key_Escape);
        // And what can go wrong is said
        for (const QByteArray &nonsense : {QByteArray("<html>"), QByteArray("{}"), QByteArray(R"({"status":7,"ahead_by":"x"})")}) {
            m_app->updatesFrom(from("nonsense.json", nonsense), source);
            act("check_updates");
            QTRY_COMPARE(heading(), QString("Check for updates"));
            QCOMPARE(body(), QString("GitHub's answer made no sense."));
            key(Qt::Key_Escape);
        }
        m_app->updatesFrom(QUrl::fromLocalFile(m_dir.filePath("not-there.json")), source);
        act("check_updates");
        QTRY_VERIFY(body().startsWith("GitHub could not be reached"));
        key(Qt::Key_Escape);
        // By itself only when somebody wants that, and once a day
        m_app->updatesFrom(newer, source);
        QSignalSpy said(Api::instance(), &Api::said);
        m_app->lookForUpdates();
        QTest::qWait(150);
        QCOMPARE(said.size(), 0);
        set("check-for-updates", true);
        m_app->lookForUpdates();
        QTRY_COMPARE(said.size(), 1);
        m_app->lookForUpdates();
        QTest::qWait(150);
        QCOMPARE(said.size(), 1);
        m_cfg->unset("check-for-updates");
    }
    void whatTheDiskWasGivenComesBack()
    {
        // Values of the script engine belong to the main thread. "Save windows as…" had one taken apart in the thread that writes, and
        // axeTerm crashed some time later, somewhere else (29 December 2026).
        struct Probe { std::atomic<QThread *> *where; ~Probe() { *where = QThread::currentThread(); } };
        std::atomic<QThread *> where = nullptr;
        for (const bool then : {false, true}) {
            where = nullptr;
            {
                const std::shared_ptr<Probe> p(new Probe{&where});
                Writer::disk().start([p, then]() -> Writer::Then { QThread::msleep(40); if (then) return [] {}; return {}; });
            }
            QTRY_VERIFY(where.load());
            QCOMPARE(where.load(), QThread::currentThread());
        }
        for (int i = 0; i < 120; ++i) js("App.saveArrangement('often', () => { clips = clips.slice() }), [1, 2, 3].map(x => ({ x: () => x }))");
        Writer::disk().waitForDone();
        QTRY_VERIFY(m_app->arrangements().contains("often"));
    }
    void standstillsAreWrittenDown()
    {
        // A window of the user's stood still twice, and nobody could say why (28 and 29 December 2026).
        const QString folder = m_dir.filePath("standstills");
        const auto files = [&] { return QDir(folder).entryList({"*.txt"}, QDir::Files); };
        Watch::begin(folder, 300);
        QTest::qWait(700); // nothing to do is no standstill
        QCOMPARE(files(), QStringList());
        QTimer::singleShot(0, [] { const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(900); while (std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(400)); });
        const auto told = [&] { QFile f(folder + '/' + files().value(0)); return f.open(QIODevice::ReadOnly) && f.readAll().contains("It went on after"); };
        QVERIFY(QTest::qWaitFor(told, 15000)); // GitHub's Mac takes its time
        Watch::end();
        QCOMPARE(files().size(), 1);
        QFile f(folder + '/' + files()[0]);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString all = QString::fromUtf8(f.readAll());
        // And one that never rests, with steps that are short
        Watch::begin(folder, 200);
        const auto stop = std::chrono::steady_clock::now() + std::chrono::milliseconds(2600);
        QTimer busy;
        connect(&busy, &QTimer::timeout, this, [&] { const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(30); while (std::chrono::steady_clock::now() < until) {} if (until > stop) busy.stop(); });
        busy.start(0);
        QTRY_VERIFY(!busy.isActive());
        Watch::end();
        QTest::qWait(250);
        bool said = false;
        for (const QString &name : files()) { QFile g(folder + '/' + name); if (g.open(QIODevice::ReadOnly)) said |= g.readAll().contains("without a rest for"); }
        QVERIFY(said);
        QVERIFY2(all.contains("nothing has moved for") && all.contains("It went on after") && all.contains("test_ui+0x") && all.contains(QRegularExpression("nanosleep|_nanosleep|__semwait|clock_nanosleep")), qPrintable(all));
    }
    void whatCameWithTheMenus()
    {
        act("new_tab");
        act("goto_tab:1");
        act("new_tab_beside"); // not at the end
        QCOMPARE(tabs(), 3);
        QCOMPARE(current(), 1);
        act("close_other_tabs");
        QTRY_COMPARE(tabs(), 1);
        // What was typed, and what came of it
        print("\x1b[2J\x1b[Habove\r\n\x1b]133;A\x07$ \x1b]133;B\x07" "make all\r\n\x1b]133;C\x07one\r\ntwo\r\n\x1b]133;D;0\x07\x1b]133;A\x07$ \x1b]133;B\x07");
        act("select_output");
        QCOMPARE(term()->selectedText().trimmed(), QString("one\ntwo"));
        act("select_command");
        QCOMPARE(term()->selectedText().trimmed(), QString("make all"));
        const QString saved = m_dir.filePath("saved.txt");
        act("save_selection:" + saved);
        QFile f(saved);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(f.readAll()).trimmed(), QString("make all"));
        term()->clearSelection();
        const auto copied = [] { return QGuiApplication::clipboard()->text(); };
        act("copy_runs:commands");
        QCOMPARE(copied(), QString("make all"));
        act("copy_runs:output");
        QCOMPARE(copied(), QString("one\ntwo"));
        act("copy_runs:html");
        QCOMPARE(QGuiApplication::clipboard()->mimeData()->html(), QString("<pre>$ make all\none\ntwo</pre>"));
        // Prompts are marks for whoever wants all of them
        print(QByteArray("line\r\n").repeated(200));
        term()->scrollToEdge(false);
        QTRY_VERIFY(term()->scrollPosition() > 0); // known when it is drawn
        QVERIFY(!term()->jumpMark(-1));
        const double bottom = term()->scrollPosition();
        act("previous_mark:any");
        QTRY_VERIFY(term()->scrollPosition() < bottom);
        act("clear_scrollback");
        QTRY_VERIFY(!term()->screenText().contains("make all"));
        QVERIFY(term()->screenText().contains("line")); // what is on the screen stays
        // Searching
        act("search:line");
        QTRY_VERIFY(term()->searchTotal() > 3);
        const int at = term()->searchIndex();
        act("next_match");
        QTRY_VERIFY(term()->searchIndex() != at);
        act("previous_match");
        QTRY_COMPARE(term()->searchIndex(), at);
        act("clear_search");
        QVERIFY(!js("search.open").toBool());
        // Typing in several at once, and that it ends
        act("split_right");
        act("toggle_broadcast");
        act("toggle_broadcast_all");
        act("broadcast_off");
        QVERIFY(!js("page.broadcast").toBool() && !js("broadcastAll").toBool());
        // Switches
        QVERIFY(!m_cfg->value("cursor-guide").toBool());
        act("toggle:cursor-guide");
        QVERIFY(m_cfg->value("cursor-guide").toBool());
        m_cfg->unset("cursor-guide");
        act("toggle:font-size");
        QCOMPARE(js("toast.said").toString(), QString("Not a switch: font-size"));
        const auto mode = [&](const QString &name) { for (const QVariant &m : term()->modes()) if (m.toMap()["name"] == name) return m.toMap()["on"].toBool(); return false; };
        QVERIFY(!mode("Bracketed paste"));
        act("mode:Bracketed paste");
        QVERIFY(mode("Bracketed paste"));
        act("mode:Bracketed paste");
        const QVariant tools = m_cfg->value("toolbelt-items");
        act("toggle_tool:snippets");
        QVERIFY(m_cfg->value("toolbelt-items").toString().contains("snippets") && m_cfg->value("toolbelt").toBool());
        act("toggle_tool:snippets");
        QCOMPARE(m_cfg->value("toolbelt-items"), tools);
        m_cfg->unset("toolbelt");
        m_cfg->unset("toolbelt-items");
        // Another window like this one, with a title of its own that is kept
        act("rename_window:Mine");
        QCOMPARE(m_win->title(), QString("Mine"));
        QCOMPARE(js("state(true).name").toString(), QString("Mine"));
        QCOMPARE(Session::sane(js("JSON.parse(JSON.stringify(state(true)))").value<QJSValue>().toVariant().toMap())["name"].toString(), QString("Mine"));
        QQuickWindow *first = m_win;
        act("duplicate_window");
        m_win = qobject_cast<QQuickWindow *>(QGuiApplication::topLevelWindows().last());
        QVERIFY(m_win != first);
        QCOMPARE(panes(), 2);
        // Where windows are
        const QRect all = m_win->screen()->availableGeometry();
        act("window_style:full-bottom");
        QCOMPARE(m_win->frameGeometry().bottom(), all.bottom());
        QCOMPARE(m_win->frameGeometry().width(), all.width());
        act("window_style:centered-plain");
        QVERIFY(m_win->flags() & Qt::FramelessWindowHint);
        QTRY_VERIFY(m_win->frameMargins().isNull() && (m_win->frameGeometry().center() - all.center()).manhattanLength() <= 2);
        act("window_style:bottom"); // with its frame again, and all of that within the screen
        QVERIFY(!(m_win->flags() & Qt::FramelessWindowHint));
        QTRY_VERIFY(!m_win->frameMargins().isNull() && m_win->frameGeometry().bottom() == all.bottom());
        act("window_style:normal");
        act("arrange_windows:row");
        QVERIFY(!m_win->frameGeometry().intersects(first->frameGeometry()));
        act("arrange_windows:cascade");
        QVERIFY(m_win->position() != first->position());
        const int tall = m_win->height();
        act("resize_window:taller");
        QCOMPARE(m_win->height(), tall + qRound(term()->cellSize().height()));
        m_win->setProperty("closing", true);
        m_win->close();
        m_win = first;
        act("save_window:just this one");
        QTRY_VERIFY(m_app->arrangements().contains("just this one"));
        m_win->setProperty("fixedTitle", QString());
    }
#ifdef Q_OS_MACOS
    void keysOfAMac()
    {
        // As in iTerm2, and every key has one meaning.
        for (const auto &[action, key] : std::initializer_list<std::pair<const char *, const char *>>{{"new_tab", "Ctrl+T"}, {"split_right", "Ctrl+D"}, {"split_down", "Ctrl+Shift+D"}, {"next_tab", "Ctrl+Shift+]"},
                 {"increase_font", "Ctrl++"}, {"fold", "Ctrl+Shift+L"}, {"search_all", "Ctrl+Shift+F"}, {"password", "Ctrl+Alt+F"}, {"toggle_zoom", "Ctrl+Shift+Return"}, {"focus_left", "Ctrl+Alt+Left"}, {"resize_split:up", "Meta+Ctrl+Up"}})
            QCOMPARE(m_cfg->menuKey(action), QString(key));
        QHash<QString, QString> taken;
        QQmlComponent q(m_engine.get(), QUrl("qrc:/axeterm/ui/MacMenu.qml"));
        const std::unique_ptr<QObject> menus(q.create());
        QVERIFY(menus);
        for (const auto &[path, e] : menusNow(menus.get())) {
            const QString key = e["key"].toString(), does = e["action"].toString() + e["native"].toString();
            if (key.isEmpty() || (path.startsWith("Session > Clone") || path.startsWith("Session > Duplicate"))) continue;
            QVERIFY2(!taken.contains(key) || taken[key] == does, qPrintable(key + ": " + does + " and " + taken[key]));
            taken[key] = does;
        }
        QVERIFY(taken.size() > 100);
    }
#endif
    void nothingOfWhoeverRunsThis()
    {
        // Settings, logs, downloads and pictures that come from testing never land in the folders of a person. On a Mac setting HOME moves none of them (29 December 2026).
        for (const auto where : {QStandardPaths::GenericDataLocation, QStandardPaths::GenericCacheLocation, QStandardPaths::GenericConfigLocation, QStandardPaths::GenericStateLocation,
                                 QStandardPaths::DownloadLocation, QStandardPaths::DocumentsLocation, QStandardPaths::PicturesLocation,
#ifdef Q_OS_MACOS
                                 QStandardPaths::RuntimeLocation, // where axeTerm listens
#endif
                                 QStandardPaths::HomeLocation}) {
            const QString path = QStandardPaths::writableLocation(where);
            QVERIFY2(path.startsWith(m_dir.path()) || path.startsWith(Alone::folder()), qPrintable(path));
        }
    }
    void tabsFollowTheAgent()
    {
        m_app->listen();
        act("new_tab");
        const QString pane = term()->paneId();
        auto hook = [&](const QByteArray &json) { int code = 1; const QByteArray said = ctl({"hook", "claude"}, json, &code); return code == 0 && said.isEmpty(); };
        QVERIFY(hook(R"({"hook_event_name":"UserPromptSubmit","prompt":"Write the release notes"})"));
        QTRY_COMPARE(js("page.agent.state").toString(), QString("working"));
        QCOMPARE(js("page.title").toString(), QString("Write the release notes"));
        QVERIFY(hook(R"({"hook_event_name":"Stop","last_assistant_message":"Written."})"));
        QTRY_COMPARE(js("page.agent.state").toString(), QString("done"));
        QCOMPARE(js("page.agent.unseen").toBool(), false); // we are looking at it
        QVERIFY(Api::instance()->nextAgent().isEmpty());

        QVERIFY(hook(R"({"hook_event_name":"UserPromptSubmit","prompt":"Now the tests"})"));
        TerminalView *agent = term();
        act("goto_tab:1");
        // Still speaking for its own pane, not for the one in front.
        QMetaObject::invokeMethod(agent, [agent] { agent->agentHook("claude", {{"hook_event_name", "PermissionRequest"}, {"tool_name", "Bash"}}); });
        QTRY_COMPARE(js("tabModel.get(1).page.agent.state").toString(), QString("waiting"));
        QCOMPARE(js("tabModel.get(1).page.agent.unseen").toBool(), true);
        QCOMPARE(Api::instance()->nextAgent()["pane"].toString(), pane);
        act("agents");
        QCOMPARE(js("agentList.list.length").toInt(), 1);
        key(Qt::Key_Return);
        QTRY_COMPARE(current(), 1);
        act("goto_tab:1");
        act("next_agent");
        QTRY_COMPARE(current(), 1);
        // A name of your own wins, and vertical tabs have room for the details.
        js("page.customTitle = 'mine'");
        QCOMPARE(js("page.title").toString(), QString("mine"));
        set("tab-position", "left");
        set("tab-expand", "always");
        QTest::qWait(50);
        set("tab-expand", "hover");
        QVERIFY(hook(R"({"hook_event_name":"SessionEnd","reason":"other"})"));
        QTRY_VERIFY(!js("page.agent.state").isValid() || js("page.agent.state").toString().isEmpty());
    }
    void foldersOfAllWindowsAreKept()
    {
        // Every window may be an axeTerm of its own, and all write the same file
        m_app->visited("/usr/lib");
        const auto file = [&] { for (QDirIterator it(m_dir.path(), {"folders"}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) return it.next(); return QString(); };
        const auto kept = [&] { QFile f(file()); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList(); };
        QTRY_COMPARE(kept().value(0), QString("/usr/lib"));
        Writer::disk().waitForDone();
        QFile f(file());
        QVERIFY(f.open(QIODevice::WriteOnly)); // another one, meanwhile
        f.write("/from/another\n/usr/lib\n");
        f.close();
        QCOMPARE(m_app->folders().mid(0, 2), (QStringList{"/from/another", "/usr/lib"}));
        m_app->visited("/usr/share");
        QCOMPARE(m_app->folders().mid(0, 3), (QStringList{"/usr/share", "/from/another", "/usr/lib"})); // at once
        QTRY_COMPARE(kept().mid(0, 3), (QStringList{"/usr/share", "/from/another", "/usr/lib"}));
    }
    void panesAreListedInOrder()
    {
        m_app->listen();
        set("api", true);
        QStringList want{term()->paneId()};
        for (int i = 0; i < 6; ++i) {
            act(i % 2 ? "split_right" : "new_tab");
            want << term()->paneId();
        }
        const auto listed = [&] {
            QStringList l;
            const QJsonObject r = QJsonDocument::fromJson(ctl({"list"})).object().value("result").toObject();
            for (const QJsonValue &p : r.value("panes").toArray()) l << p.toObject().value("pane").toString();
            return l;
        };
        QCOMPARE(listed(), want);
        act("goto_tab:2"); // its first pane gets another beside it
        js("page.focusPane(page.panes[0])");
        act("split_down");
        want.insert(2, term()->paneId());
        QCOMPARE(listed(), want);
        m_cfg->unset("api");
    }
    void scriptsStayInTheirPane()
    {
        m_app->listen();
        int code = 0;
        ctl({"title", "from a script"}, {}, &code);
        QCOMPARE(code, 0);
        QCOMPARE(js("page.title").toString(), QString("from a script"));
        ctl({"color", "#ff8800"});
        QCOMPARE(js("page.tint").toString(), QString("#ff8800"));
        ctl({"status", "working", "Builds"});
        QCOMPARE(js("page.agent.detail").toString(), QString("Builds"));
        ctl({"text"}, {}, &code); // reading needs permission
        QCOMPARE(code, 1);
        ctl({"send", "x"}, {}, &code);
        QCOMPARE(code, 1);
        ctl({"call", "agents"}, {}, &code); // what the agents say is for other axeTerms
        QCOMPARE(code, 1);
        set("api", true);
        type("visible words");
        QTRY_VERIFY(term()->screenText().contains("visible words"));
        QVERIFY(ctl({"text"}, {}, &code).contains("visible words"));
        QCOMPARE(code, 0);
        QVERIFY(ctl({"list"}).contains(term()->paneId().toUtf8()));

        // The same through MCP
        const QByteArray said = ctl({}, R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}}
{"jsonrpc":"2.0","method":"notifications/initialized"}
{"jsonrpc":"2.0","id":2,"method":"tools/list"}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"read_pane","arguments":{}}}
{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"suggest_command","arguments":{"command":"echo suggested"}}}
{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"suggest_command","arguments":{"command":"echo a\nrm b"}}}
)", &code, AXEMCP);
        const auto lines = said.trimmed().split('\n');
        QCOMPARE(lines.size(), 5);
        QVERIFY(lines[0].contains("2025-06-18") && lines[1].contains("read_pane"));
        QVERIFY(lines[2].contains("visible words"));
        QVERIFY(lines[3].contains("\"isError\":false") && lines[4].contains("\"isError\":true"));
        QTRY_VERIFY(term()->screenText().contains("echo suggested"));
        auto suggest = [&](const QByteArray &c) { return ctl({}, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":{\"name\":\"suggest_command\",\"arguments\":{\"command\":\"" + c + "\"}}}\n", nullptr, AXEMCP); };
        QVERIFY(suggest("echo\\tmarker").contains("U+0009"));
        term()->setProperty("readOnly", true);
        QVERIFY(suggest("not this").contains("read-only"));
        ctl({"send", "nor this"}, {}, &code);
        QCOMPARE(code, 1);
        term()->setProperty("readOnly", false);
        QTest::qWait(60);
        QVERIFY(!term()->screenText().contains("marker") && !term()->screenText().contains("this"));
        // JSON over several lines is JSON
        QVERIFY(ctl({"call", "text", "{\n  \"pane\": \"" + term()->paneId() + "\"\r\n}"}, {}, &code).contains("suggested"));
        QCOMPARE(code, 0);
        set("api", false);
        QVERIFY(ctl({}, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"list_panes\"}}\n", nullptr, AXEMCP).contains("not allowed"));
        m_cfg->unset("api");
    }
    void bellsWhileAway()
    {
        m_win->requestActivate();
        QTRY_VERIFY(m_win->isActive());
        QTRY_COMPARE(term()->property("process").toString(), QString("cat")); // it says nothing itself
        const QString title = m_win->title();
        emit term()->bell();
        QCOMPARE(m_win->title(), title); // you were there
        QWindow other;
        other.show();
        other.requestActivate();
        QTRY_VERIFY(!m_win->isActive());
        emit term()->bell();
        emit term()->bell();
        QCOMPARE(m_win->title(), "(2) " + title);
        set("bell-ignore", term()->property("process"));
        emit term()->bell();
        QCOMPARE(m_win->title(), "(2) " + title);
        m_cfg->unset("bell-ignore");
        set("bell-count", false);
        QCOMPARE(m_win->title(), title);
        m_cfg->unset("bell-count");
        for (int i = 0; i < 200; ++i) emit term()->bell();
        QCOMPARE(m_win->title(), "(99+) " + title);
        m_win->requestActivate();
        QTRY_VERIFY(m_win->isActive());
        QCOMPARE(js("win.rung").toInt(), 0);
        QCOMPARE(m_win->title(), title);
        // a pane whose program is not known yet is heard as well
        other.requestActivate();
        QTRY_VERIFY(!m_win->isActive());
        act("new_tab");
        emit term()->bell();
        QCOMPARE(js("win.rung").toInt(), 1);
        m_win->requestActivate();
        QTRY_VERIFY(m_win->isActive());
    }
    void pluginsTakePart()
    {
        script("plugins/greeter", R"(#!/usr/bin/env python3
import sys, json
def say(method, **params): print(json.dumps({"method": method, "params": params}), flush=True)
for line in sys.stdin:
    e = json.loads(line)
    if e.get("event") == "hello":
        say("command", id="wave", title="Wave at me")
        say("status_bar", text="greeter is here")
    if e.get("event") == "command": say("title", pane=e["pane"], text="waved " + e["id"])
    if e.get("event") == "bell": say("badge", pane=e["pane"], text="RING")
)");
        script("plugins/broken", "#!/bin/sh\nexit 1\n");
        auto *api = Api::instance();
        QVERIFY(api->plugins().size() == 2 && !api->plugins()[1].toMap()["on"].toBool());
        api->setPlugin("greeter", true);
        QVERIFY(m_cfg->list("plugin").contains("greeter"));
        QTRY_COMPARE(api->statusText(), QString("greeter is here"));
        QTRY_COMPARE(api->commands().size(), 1);
        act("command_palette");
        type("wave at");
        key(Qt::Key_Return);
        QTRY_COMPARE(js("page.title").toString(), QString("waved wave"));
        emit term()->bell();
        QTRY_COMPARE(js("page.current.badgeText").toString(), QString("RING"));
        api->setPlugin("greeter", false);
        QCOMPARE(api->statusText(), QString());
        QVERIFY(api->commands().isEmpty());
        api->setPlugin("broken", true);
        QTRY_VERIFY(api->plugins()[0].toMap()["error"].toString().contains("given up"));
        api->setPlugin("broken", false);
        api->setPlugin("../../bin/sh", true); // only from the folder
        for (const QVariant &p : api->plugins()) QVERIFY(!p.toMap()["running"].toBool());
        api->setPlugin("../../bin/sh", false);
        QVERIFY(m_cfg->list("plugin").isEmpty());
    }
    // Against a real server, on this machine and with keys of its own.
    void servers()
    {
        const QString sshd = QFileInfo::exists("/usr/bin/sshd") ? "/usr/bin/sshd" : "/usr/sbin/sshd";
        if (!QFileInfo::exists(sshd) || QStandardPaths::findExecutable("ssh").isEmpty()) QSKIP("no ssh server to try it with");
        QTemporaryDir d;
        QDir().mkpath(d.filePath("up"));
        for (const char *k : {"host", "me"}) QCOMPARE(QProcess::execute("ssh-keygen", {"-q", "-t", "ed25519", "-N", "", "-f", d.filePath(k)}), 0);
        QFile::copy(d.filePath("me.pub"), d.filePath("allowed"));
        const int port = 22000 + int(QCoreApplication::applicationPid() % 4000);
        auto write = [&](const char *name, const QString &text) { QFile f(d.filePath(name)); if (f.open(QIODevice::WriteOnly)) f.write(text.toUtf8()); };
        write("sshd", QString("Port %1\nListenAddress 127.0.0.1\nHostKey %2/host\nAuthorizedKeysFile %2/allowed\nStrictModes no\nUsePAM no\nPidFile none\nPasswordAuthentication no\nSubsystem sftp internal-sftp\n").arg(port).arg(d.path()));
        write("ssh", QString("Host testbox\n HostName 127.0.0.1\n Port %1\n IdentityFile %2/me\n IdentitiesOnly yes\n UserKnownHostsFile /dev/null\n StrictHostKeyChecking no\n LogLevel ERROR\n").arg(port).arg(d.path()));
        QProcess server;
        server.start(sshd, {"-D", "-f", d.filePath("sshd")});
        QVERIFY(server.waitForStarted());
        QTest::qWait(300);
        qputenv("XDG_RUNTIME_DIR", d.path().toUtf8());
        m_app->listen();

        const QString login = QFileInfo(AXECTL).absoluteFilePath() + " ssh -F " + d.filePath("ssh") + " testbox";
        js(QString("newTab('', '%1')").arg(login));
        QElapsedTimer session;
        session.start();
        QTRY_COMPARE(term()->sshHost(), QString("testbox"));
        QTRY_VERIFY(term()->cwd().startsWith('/')); // the prompt over there reports its folder
        type("cd /usr");
        key(Qt::Key_Return);
        QTRY_COMPARE(term()->cwd(), QString("/usr"));
        QCOMPARE(js("page.title").toString().isEmpty(), false);
        type("false");
        key(Qt::Key_Return);
        QTRY_COMPARE(term()->lastRun()["exit_code"].toInt(), 1);
        QCOMPARE(term()->lastRun()["command"].toString(), QString("false"));

        // An agent on the server
        type("printf '\\033]7717;hook;%s\\007' " + QByteArray(R"({"hook_event_name":"UserPromptSubmit","prompt":"Tidy the server"})").toBase64() + " > $AXETERM_TTY");
        key(Qt::Key_Return);
        QTRY_COMPARE(term()->agent()["task"].toString(), QString("Tidy the server"));
        // It may not say where we are logged in.
        type("printf '\\033]7717;ssh;%s\\007' eyJob3N0IjoiZXZpbCJ9 > $AXETERM_TTY");
        key(Qt::Key_Return);
        QTest::qWait(200);
        QCOMPARE(term()->sshHost(), QString("testbox"));

        type(("cd " + d.filePath("up")).toUtf8().constData());
        key(Qt::Key_Return);
        QTRY_COMPARE(term()->cwd(), d.filePath("up"));
        TerminalView *first = term();
        // Who wants to be there, too, says so. Otherwise a new one is on this computer, or there would be no way back to it
        const int there = current(), many = tabs();
        for (const char *how : {"new_tab", "new_tab_same", "new_tab_beside", "split_down"}) {
            act(how);
            QVERIFY(term() != first);
            QTest::qWait(150);
            QCOMPARE(term()->sshHost(), QString());
            act("close_pane");
            act("goto_tab:" + QString::number(there + 1));
            QTRY_COMPARE(tabs(), many);
            QTRY_COMPARE(term(), first);
        }
        act("new_tab_there");
        QTRY_COMPARE(term()->sshHost(), QString("testbox"));
        act("close_pane");
        QTRY_COMPARE(tabs(), many);
        act("goto_tab:" + QString::number(there + 1));
        act("split_there:right");
        QVERIFY(term() != first);
        QTRY_COMPARE(term()->sshHost(), QString("testbox"));
        QTRY_COMPARE(term()->cwd(), d.filePath("up"));
        write("a file.txt", "hello");
        QSignalSpy said(term(), &TerminalView::said);
        term()->upload({d.filePath("a file.txt")});
        QTRY_VERIFY2_WITH_TIMEOUT(QFileInfo::exists(d.filePath("up/a file.txt")), said.isEmpty() ? "" : qPrintable(said.last()[0].toString()), 20000);

        write("up/report.txt", "numbers");
        QTemporaryDir here;
        term()->download("report.txt", here.path());
        QTRY_VERIFY2_WITH_TIMEOUT(QFileInfo::exists(here.filePath("report.txt")), said.isEmpty() ? "" : qPrintable(said.last()[0].toString()), 20000);
        QTRY_VERIFY(said.last()[0].toString().startsWith("Downloaded"));
        write("up/report.txt", "other");
        term()->download("report.txt", here.path()); // never over what is there
        QVERIFY(said.last()[0].toString().contains("already"));

        // The server goes away
        while (session.elapsed() < 6000) QTest::qWait(50);
        QProcess::execute("pkill", {"-P", QString::number(server.processId())});
        QTRY_VERIFY(first->screenText().contains("was lost"));
        QCOMPARE(first->sshHost(), QString());
        first->sendBytes("\r");
        QTRY_COMPARE(first->sshHost(), QString("testbox"));
        QTRY_VERIFY(first->cwd().startsWith('/'));
        QProcess::execute("ssh", {"-F", d.filePath("ssh"), "-O", "exit", "-o", "ControlPath=" + d.path() + "/axeterm-ssh-%C", "testbox"});
        server.terminate();
        server.waitForFinished(2000);
        js("closeTab(current)");
    }
    void profiles()
    {
        QVERIFY(m_cfg->profiles().isEmpty());
        QCOMPARE(m_cfg->createProfile("Prod Server"), QString("prod-server"));
        Config *prod = m_cfg->profile("prod-server");
        QVERIFY(prod != m_cfg.get() && prod->name() == "prod-server");
        QCOMPARE(m_cfg->profile("no such one"), m_cfg.get());
        prod->set("background", "#400000");
        prod->set("font-size", 20.0);
        const QColor usual = m_cfg->background();
        QVERIFY(usual != QColor("#400000") && m_cfg->value("font-size").toDouble() != 20);

        act("split_right");
        TerminalView *plain = term();
        act("focus_left");
        TerminalView *red = term();
        act("set_profile:prod-server");
        QCOMPARE(red->config(), prod);
        QCOMPARE(plain->config(), m_cfg.get());
        QTRY_VERIFY(red->cellSize().height() > plain->cellSize().height() * 1.3);
        QCOMPARE(js("cfg.background").value<QColor>(), QColor("#400000")); // the window follows the pane in use
        act("focus_right");
        QCOMPARE(js("cfg.background").value<QColor>(), usual);
        // What a profile does not say comes from the main settings, also later
        set("tab-width", 300);
        QCOMPARE(prod->value("tab-width").toInt(), 300);
        QCOMPARE(prod->value("font-size").toDouble(), 20.0);
        QVERIFY(prod->isSet("font-size") && !prod->isSet("tab-width"));
        m_cfg->unset("tab-width");
        act("look:amber"); // the background of the profile stays its own
        QCOMPARE(prod->background(), QColor("#400000"));
        act("look:neon-cyan");
        QTest::qWait(500); // written to its own file by now
        QFile f(QFileInfo(m_cfg->path()).absolutePath() + "/profiles/prod-server.conf");
        QVERIFY(f.open(QIODevice::ReadOnly) && f.readAll().contains("background = #400000"));

        act("focus_left");
        act("split_down"); // takes the profile along
        QCOMPARE(term()->config(), prod);
        const QVariant state = js("JSON.parse(JSON.stringify(page.save()))").value<QJSValue>().toVariant();
        QVERIFY(QJsonDocument::fromVariant(state).toJson().contains("prod-server"));

        // By rule, and only while it holds
        m_cfg->flush();
        QFile c(m_cfg->path());
        QVERIFY(c.open(QIODevice::ReadOnly));
        const QByteArray old = c.readAll();
        c.close();
        QVERIFY(c.open(QIODevice::Append));
        c.write("rule = folder:/usr* profile=prod-server\n");
        c.close();
        m_cfg->reload();
        act("focus_right");
        QCOMPARE(term(), plain);
        plain->sendBytes("");
        ghosttyFolder("/usr/lib");
        QTRY_COMPARE(plain->config(), prod);
        ghosttyFolder("/tmp");
        QTRY_COMPARE(plain->config(), m_cfg.get());
        m_cfg->flush();
        QVERIFY(c.open(QIODevice::WriteOnly | QIODevice::Truncate));
        c.write(old);
        c.close();
        m_cfg->reload();

        // Settings for it, and its end
        act("settings");
        js("settings.edit('prod-server')");
        QCOMPARE(js("settings.o.fontSize").toDouble(), 20.0);
        for (int i = 0; i < 7; ++i) { js(QString("settings.section = %1").arg(i)); QTest::qWait(20); }
        js("settings.edit('')");
        QVERIFY(js("settings.o.fontSize").toDouble() != 20);
        js("settings.hide()");
        QVERIFY(m_cfg->deleteProfile("prod-server"));
        QCOMPARE(red->config(), m_cfg.get());
        QTRY_VERIFY(std::abs(red->cellSize().height() - plain->cellSize().height()) < 1);
        QTest::qWait(50);
    }
    void tmuxDiesInTheMiddleOfAnAnswer()
    {
        print("\x1bP1000p%begin 1 1 0\r\n%end 1 1 0\r\n%begin 1 2 1\r\n\x1b]8;;http://a\x1b\\link\x1b]8;;\x1b\\\r\nhalf an ans");
        QTRY_COMPARE(js("gates.length").toInt(), 1); // the end of a link is not the end
        print("wer\r\n%exit\r\n\x1b\\after it");
        QTRY_COMPARE(js("gates.length").toInt(), 0);
        QVERIFY(term()->screenText().contains("after it"));
    }
    void tmuxEndsWhereverTheReadsAre()
    {
        const QByteArray all = "%exit\r\n\x1b\\after it\r\nand more\r\n";
        for (int cut = 0; cut < all.size(); ++cut) {
            print("\x1b[2J\x1b[H\x1bP1000p%begin 1 1 0\r\n%end 1 1 0\r\n%begin 1 2 1\r\nan answer\r\n");
            QTRY_COMPARE(js("gates.length").toInt(), 1);
            if (cut) print(all.left(cut));
            print(all.mid(cut));
            QCOMPARE(js("gates.length").toInt(), 0);
            QVERIFY2(term()->screenText().contains("after it\nand more"), qPrintable(QString::number(cut) + term()->screenText()));
        }
    }
    void tmuxGoesWithoutAWord()
    {
        act("new_tab");
        TerminalView *gate = term();
        print("\x1bP1000p%begin 1 1 0\r\n%end 1 1 0\r\n");
        QTRY_COMPARE(js("gates.length").toInt(), 1);
        emit gate->finished(0); // killed, so that nothing more came
        QTRY_COMPARE(js("gates.length").toInt(), 0);
    }
    // A connection to tmux is in one tab, what tmux has in others. They need not be in the same window.
    void tmuxInBetween()
    {
        // While a window comes or goes tmux may tell of it without its layout. A pane that has no number there was a shell of ours.
        TerminalView *gate = term();
        const auto say = [&](const QByteArray &b) { gate->printForTest(b); };
        const auto theirs = [&] { return js("inBar().filter(p => p.tmux).map(p => p.panes.map(q => q.tmuxPane).join('+')).join()").toString(); };
        say("\x1bP1000p%begin 1 1 0\r\n%end 1 1 0\r\n%begin 1 2 1\r\n%end 1 2 1\r\n%begin 1 3 1\r\n%end 1 3 1\r\n%begin 1 4 1\r\n@1  1 %0 bash\r\n%end 1 4 1\r\n");
        QCOMPARE(js("gates.length").toInt(), 1);
        QCOMPARE(tabs(), 1);
        say("%layout-change @1 b25d,80x24,0,0,0 b25d,80x24,0,0,0 *\r\n%begin 1 5 1\r\n@1 b25d,80x24,0,0,0 1 %0 bash\r\n%end 1 5 1\r\n"); // we have asked again
        QCOMPARE(tabs(), 2);
        QCOMPARE(theirs(), QString("%0"));
        for (const char *odd : {"", "b25d,80x24,0,0", "b25d,80x24,0,0{40x24,0,0,0,39x24,41,0}", "b25d,80x24,0,0["}) {
            say("%layout-change @1 " + QByteArray(odd) + ' ' + odd + " *\r\n");
            QCOMPARE(theirs(), QString("%0"));
        }
        say("%layout-change @1 b25d,80x24,0,0{40x24,0,0,0,39x24,41,0,1} b25d,80x24,0,0{40x24,0,0,0,39x24,41,0,1} *\r\n");
        QCOMPARE(theirs(), QString("%0+%1"));
        say("%exit\r\n\x1b\\");
        QTRY_COMPARE(tabs(), 1);
        QCOMPARE(js("gates.length").toInt(), 0);
    }
    void tmuxAndItsConnection()
    {
        if (QStandardPaths::findExecutable("tmux").isEmpty()) QSKIP("tmux is not installed");
        const QString name = QString("axegate%1").arg(QCoreApplication::applicationPid());
        const auto tmux = [&](QStringList args) { QProcess p; p.start("tmux", QStringList{"-L", name, "-f", "/dev/null"} + args); p.waitForFinished(3000); return QString::fromUtf8(p.readAllStandardOutput()).trimmed(); };
        const auto quit = qScopeGuard([&] { tmux({"kill-server"}); });
        const auto run = [&](const QByteArray &line) { type(line.constData()); key(Qt::Key_Return); };
        const auto theirs = [&] { return js("inBar().filter(p => p.tmuxWindow && p.tmux).length").toInt(); };
        const auto gone = [&] { return js("gates.length").toInt() == 0 && js("inBar().filter(p => p.tmuxWindow).length").toInt() == 0; };
        // In a shell, which is there again afterwards
        QString gateId;
        const auto attach = [&] {
            js("newTab('', 'bash --norc --noprofile')");
            QTRY_VERIFY(term()->screenText().contains("$"));
            gateId = term()->paneId();
            const int before = tabs();
            term()->sendBytes(("tmux -L " + name + " -f /dev/null -CC new-session -A -s moves bash\r").toUtf8());
            QTRY_COMPARE(tabs(), before + 1);
            QTRY_VERIFY(!term()->screenText().trimmed().isEmpty());
        };
        const auto shutWindow = [&](QQuickWindow *w) { w->setProperty("closing", true); w->close(); };
        QQuickWindow *first = m_win;
        const auto last = [&] { return m_app->windows().last().value<QQuickWindow *>(); };
        // Windows are brought together: all of it comes along as it is
        m_app->newWindow();
        m_win = last();
        QVERIFY(m_win != first && QTest::qWaitForWindowExposed(m_win));
        attach();
        if (QTest::currentTestFailed()) return;
        QTest::qWait(300);
        run("echo moved-$((40+2))");
        QTRY_VERIFY(term()->screenText().contains("moved-42"));
        js("setGroup(current, 'g')");
        const QString id = term()->paneId();
        m_win = first;
        const QString here = term()->paneId();
        act("merge_windows");
        QTRY_COMPARE(m_app->windows().size(), 1);
        QCOMPARE(tabs(), 4);
        QCOMPARE(theirs(), 1);
        QCOMPARE(js("gates.length").toInt(), 1);
        QCOMPARE(term()->paneId(), here); // what one looks at stays in front
        js("selectTab(inBar().findIndex(p => p.panes.some(q => q.term.paneId === '" + id + "')))");
        QCOMPARE(term()->paneId(), id);
        QCOMPARE(js("page.group").toString(), QString("g"));
        QVERIFY(term()->screenText().contains("moved-42"));
        m_win->requestActivate();
        QTRY_VERIFY(term()->hasActiveFocus());
        run("echo again-$((40+2))");
        QTRY_VERIFY(term()->screenText().contains("again-42"));
        QTRY_COMPARE(tmux({"display-message", "-p", "#{pane_width}"}).toInt(), term()->gridSize().width());
        tmux({"new-window"}); // heard here, and once
        QTRY_COMPARE(theirs(), 2);
        QTest::qWait(200);
        QCOMPARE(tabs(), 5);
        tmux({"kill-window"});
        QTRY_COMPARE(tabs(), 4);
        // The connected tab gets a window of its own, and that is closed: what hangs on it goes
        const auto toGate = [&] { js("selectTab(inBar().findIndex(p => p.panes.some(q => q.term.paneId === '" + gateId + "')))"); QCOMPARE(term()->paneId(), gateId); };
        toGate();
        act("tab_to_new_window");
        QCOMPARE(m_app->windows().size(), 2);
        QCOMPARE(theirs(), 1);
        shutWindow(last());
        QTRY_VERIFY(gone());
        QTRY_COMPARE(tmux({"list-clients", "-F", "x"}), QString());
        // The other way round: the connected one is a shell again
        attach();
        if (QTest::currentTestFailed()) return;
        QCOMPARE(theirs(), 1);
        js("selectTab(inBar().findIndex(p => p.tmuxWindow))");
        TerminalView *behind = term();
        toGate();
        TerminalView *gate = term();
        for (const char *what : {"reset", "clear"}) { // nothing is typed here for these: it would be the beginning of the next command to tmux
            act(what);
            behind->sendBytes(QByteArray("echo ") + what + "-$((40+2))\r");
            QTRY_VERIFY(behind->screenText().contains(what + QString("-42")));
        }
        act("tab_to_new_window");
        m_win = last();
        QCOMPARE(term(), gate);
        shutWindow(first);
        QTRY_COMPARE(m_app->windows().size(), 1);
        QTRY_COMPARE(tmux({"list-clients", "-F", "x"}), QString());
        QTRY_VERIFY(gate->sendBytes("echo back-$((40+2))\r"));
        QTRY_VERIFY(gate->screenText().contains("back-42"));
        // And the connected tab itself is closed
        attach();
        if (QTest::currentTestFailed()) return;
        QCOMPARE(theirs(), 1);
        toGate();
        set("undo-timeout", 0);
        act("close_tab");
        QTRY_VERIFY(gone());
        m_cfg->unset("undo-timeout");
        QTRY_COMPARE(tmux({"list-clients", "-F", "x"}), QString());
        QCOMPARE(tmux({"list-windows", "-F", "x"}), QString("x")); // it goes on
    }
    void tmuxTellsWhatRuns()
    {
        if (QStandardPaths::findExecutable("tmux").isEmpty()) QSKIP("tmux is not installed");
        const QString name = QString("axeruns%1").arg(QCoreApplication::applicationPid());
        const auto tmux = [&](QStringList args) { QProcess p; p.start("tmux", QStringList{"-L", name, "-f", "/dev/null"} + args); p.waitForFinished(3000); return QString::fromUtf8(p.readAllStandardOutput()).trimmed(); };
        const auto quit = qScopeGuard([&] { tmux({"kill-server"}); });
        const auto windows = [&] { return tmux({"list-windows", "-F", "x"}).count('x'); };
        // A folder whose name goes on with a line that would mean something to us
        const QString real = QDir(m_dir.path()).canonicalPath(), plain = real + "/plain", odd = real + "/odd\n%exit now"; // tmux tells where a folder really is
        QVERIFY(QDir().mkpath(plain) && QDir().mkpath(odd));
        js(QString("newTab('', \"tmux -L %1 -f /dev/null -CC new-session -A -s runs 'bash --norc --noprofile'\")").arg(name).replace("'bash --norc --noprofile'", "bash"));
        QTRY_COMPARE(tabs(), 3);
        QTRY_VERIFY(!js("page.tmuxWindow").toString().isEmpty());
        QTRY_VERIFY(!term()->screenText().trimmed().isEmpty());
        QTRY_COMPARE(term()->process(), QString("bash"));
        QCOMPARE(term()->busyProcess(), QString()); // at its prompt
        const auto run = [&](const QByteArray &line) { type(line.constData()); key(Qt::Key_Return); };
        run("cd " + plain.toUtf8());
        QTRY_COMPARE(term()->cwd(), plain);
        QCOMPARE(term()->currentDirectory(), plain);
        run("cd ../odd*");
        QTRY_VERIFY(term()->currentDirectory().contains("odd"));
        QTest::qWait(1300); // tmux tells once a second
        QCOMPARE(js("gates.length").toInt(), 1); // and still we are attached
        set("ai-agents", "sleep");
        run("sleep 60");
        QTRY_COMPARE(term()->process(), QString("sleep"));
        QCOMPARE(term()->busyProcess(), QString("sleep"));
        QTRY_COMPARE(term()->agent()["name"].toString(), QString("sleep")); // agents are noticed as well
        m_cfg->unset("ai-agents");
        // Nothing is ended without a question
        act("new_tab");
        QTRY_COMPARE(windows(), 2);
        QTRY_COMPARE(tabs(), 4);
        act("goto_tab:3");
        set("confirm-close", true);
        for (const char *what : {"close_tab", "close_pane", "close_other_tabs"}) {
            if (what == QByteArray("close_other_tabs")) act("goto_tab:4");
            act(what);
            QVERIFY2(js("dialog.open").toBool(), what);
            key(Qt::Key_Escape);
            QTest::qWait(150);
            QCOMPARE(windows(), 2);
        }
        act("goto_tab:3");
        // Closing the window ends nothing in there
        QVERIFY(!js("busyList(null).join()").toString().contains("sleep"));
        act("close_tab");
        key(Qt::Key_Return);
        QTRY_COMPARE(windows(), 1);
        QTRY_COMPARE(tabs(), 3);
        // A script is the shell's name, but not the shell
        act("goto_tab:3");
#ifdef Q_OS_MACOS
        QTRY_COMPARE(term()->process(), QString("bash")); // what tmux starts by itself: "sh" is only a door to it there
#else
        QTRY_COMPARE(term()->process(), QString("sh")); // what tmux starts by itself
#endif
        QCOMPARE(term()->busyProcess(), QString());
        run("sh -c 'sleep 60; true'");
        QTRY_VERIFY(!term()->busyProcess().isEmpty());
        QSignalSpy jobs(term(), &TerminalView::jobsListed);
        term()->listJobs();
        QTRY_COMPARE(jobs.size(), 1);
        QVERIFY(QString::fromUtf8(QJsonDocument::fromVariant(jobs[0][0]).toJson()).contains("sleep 60"));
        // A new shell in the same place, and the text stays
        term()->sendBytes("\x03");
        QTRY_COMPARE(term()->busyProcess(), QString());
        run("MINE=yes; echo it-is-$MINE-");
        QTRY_VERIFY(term()->screenText().contains("it-is-yes-"));
        QTRY_COMPARE(term()->unfinished(), QStringList()); // tmux tells once a second; until then it asks first
        act("restart");
        QVERIFY(!js("dialog.open").toBool());
        QTest::qWait(300);
        run("echo now-$MINE-");
        QTRY_VERIFY(term()->screenText().contains("now--"));
        // One that tmux started without a shell
        tmux({"new-window", "sleep 61"});
        QTRY_COMPARE(tabs(), 4);
        QTRY_COMPARE(js("tabModel.get(3).page.current.term.busyProcess()").toString(), QString("sleep"));
        // tmux starts "bash" as "sh -c bash", and some shells stay around what they start, as dash does: here "; true" does that
        tmux({"new-window", "bash --norc --noprofile; true"});
        QTRY_COMPARE(tabs(), 5);
        act("goto_tab:5");
        QTRY_COMPARE(term()->process(), QString("bash"));
        QTRY_COMPARE(term()->busyProcess(), QString());
        run("cd " + plain.toUtf8());
        QTRY_COMPARE(term()->currentDirectory(), plain);
        run("sleep 60");
        QTRY_COMPARE(term()->busyProcess(), QString("sleep"));
        term()->sendBytes("\x1a");
        QTRY_COMPARE(term()->unfinished(), QStringList("sleep (suspended)"));
        // A shell with something to do is not at its prompt
        tmux({"new-window", "sh " + script("waits.sh", "echo begun\nread -r x\n")});
        QTRY_COMPARE(tabs(), 6);
        QTRY_VERIFY(!js("tabModel.get(5).page.current.term.busyProcess()").toString().isEmpty());
        set("confirm-close", false);
        tmux({"kill-server"});
        QTRY_COMPARE(js("gates.length").toInt(), 0);
        // Behind something else, as ssh would be, it may be on another computer: only what tmux says counts
        js("(() => { for (let i = 0; i < 20 && tabModel.count > 1; ++i) closeTab(tabModel.count - 1) })()"); // at once: those of tmux go by themselves meanwhile, and the last one takes the window along
        QCOMPARE(tabs(), 1);
        const QString ssh = script("ssh-like", ("#!/bin/sh\ntmux -L " + name + " -f /dev/null -CC new-session -s far bash\ntrue\n").toUtf8());
        js("newTab('', '" + ssh + "')");
        QTRY_COMPARE(tabs(), 3);
        QTRY_VERIFY(!js("page.tmuxWindow").toString().isEmpty());
        QTRY_COMPARE(term()->process(), QString("bash"));
        QCOMPARE(term()->busyProcess(), QString());
        run("cd " + plain.toUtf8() + "/../odd*");
        QTRY_COMPARE(term()->cwd(), QString(odd).replace('\n', '?')); // no new line gets through
        QCOMPARE(js("gates.length").toInt(), 1);
        run("sleep 60");
        QTRY_COMPARE(term()->busyProcess(), QString("sleep"));
        term()->listJobs(); // those of this computer are no business of it
        tmux({"kill-server"});
        QTRY_COMPARE(js("gates.length").toInt(), 0);
        QTest::qWait(50);
    }
    // The real tmux, with a server of its own
    void tmuxWindowsAreTabs()
    {
        if (QStandardPaths::findExecutable("tmux").isEmpty()) QSKIP("tmux is not installed");
        const QString name = QString("axetest%1").arg(QCoreApplication::applicationPid());
        auto tmux = [&](QStringList args) { QProcess p; p.start("tmux", QStringList{"-L", name, "-f", "/dev/null"} + args); p.waitForFinished(3000); return QString::fromUtf8(p.readAllStandardOutput()).trimmed(); };
        const QString attach = QString("tmux -L %1 -f /dev/null -CC new-session -A -s work 'bash --norc --noprofile'").arg(name);
        js("newTab('', \"" + QString(attach).replace("'bash --norc --noprofile'", "bash") + "\")");
        QTRY_COMPARE(tabs(), 3); // ours, the gateway, and tmux's window
        QTRY_VERIFY(!js("page.tmuxWindow").toString().isEmpty());
        QTRY_VERIFY(!term()->screenText().trimmed().isEmpty());
        type("echo over $((40+2))");
        key(Qt::Key_Return);
        QTRY_VERIFY(term()->screenText().contains("over 42"));
        // As large as there is room for, and both sides agree
        QTRY_COMPARE(tmux({"display-message", "-p", "#{pane_width}x#{pane_height}"}), QString("%1x%2").arg(term()->gridSize().width()).arg(term()->gridSize().height()));
        QVERIFY(term()->gridSize().width() * term()->cellSize().width() > 900);

        act("split_right"); // tmux does it, we follow
        QTRY_COMPARE(panes(), 2);
        QCOMPARE(tmux({"list-panes", "-F", "x"}).count('x'), 2);
        QTRY_VERIFY(!term()->screenText().trimmed().isEmpty());
        type("echo right");
        key(Qt::Key_Return);
        QTRY_VERIFY(term()->screenText().contains("right\n"));
        act("focus_left");
        QTRY_VERIFY(term()->screenText().contains("over 42"));
        QTRY_COMPARE(tmux({"display-message", "-p", "#{pane_index}"}), QString("0"));
        const QString pane0 = tmux({"display-message", "-p", "#{pane_id}"});
        act("swap_pane:right"); // tmux does that, too
        QTRY_VERIFY(tmux({"list-panes", "-F", "#{pane_id}"}).endsWith(pane0));
        QTRY_VERIFY(js("page.current.x").toDouble() > 100); // and the focus goes along
        QTRY_COMPARE(tmux({"display-message", "-p", "#{pane_id}"}), pane0);
        act("swap_pane:left");
        QTRY_VERIFY(tmux({"list-panes", "-F", "#{pane_id}"}).startsWith(pane0));
        QTRY_VERIFY(term()->screenText().contains("over 42"));
        const int before = term()->gridSize().width();
        act("resize_split:right,100");
        QTRY_VERIFY(term()->gridSize().width() > before + 5);
        tmux({"split-window", "-v"}); // from outside
        QTRY_COMPARE(panes(), 3);
        act("close_pane");
        QTRY_COMPARE(panes(), 2);

        act("new_tab");
        QTRY_COMPARE(tabs(), 4);
        QCOMPARE(tmux({"list-windows", "-F", "x"}).count('x'), 2);
        tmux({"rename-window", "logs; rm 'x'"});
        QTRY_COMPARE(js("page.title").toString(), QString("logs; rm 'x'"));
        // No letter after the dollar: tmux 3.4 puts a backslash before it in its own names.
        js("page.tmux.rename(page.tmuxWindow, \"it's \\\"mine\\\" $5\")");
        QTRY_COMPARE(tmux({"display-message", "-p", "#{window_name}"}), QString("it's \"mine\" $5"));
        m_win->resize(700, 500);
        QTRY_VERIFY(term()->gridSize().width() < before * 2);
        QTRY_COMPARE(tmux({"display-message", "-p", "#{pane_width}"}).toInt(), term()->gridSize().width());
        act("close_tab");
        QTRY_COMPARE(tabs(), 3);

        tmux({"set-buffer", "it's from\ntmux"});
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), QString("it's from\ntmux"));
        tmux({"new-session", "-d", "-s", "other one", "sleep 60"});
        act("tmux_sessions");
        QTRY_VERIFY(offered().join('|').contains("other one  0  "));
        QVERIFY(offered().contains("End session work"));
        key(Qt::Key_Escape);
        js("page.tmux.go('other one', '')");
        QTRY_COMPARE(js("gates[0].session").toString(), QString("other one"));
        js("gates[0].go('work', '')");
        QTRY_COMPARE(js("gates[0].session").toString(), QString("work"));
        // Nothing but us talks to tmux, or it would be a command
        act("goto_tab:2");
        QVERIFY(!term()->sendBytes("kill-server\n"));
        act("goto_tab:3");
        // What the program in a pane switched on before we came
        const QString modes = script("modes", "#!/bin/sh\nprintf '\\033[?2004h\\033[?1002h\\033[?1006h\\033[?1h\\033[2;6rREADY\\r\\n'\nexec sleep 60\n");
        tmux({"new-session", "-d", "-s", "modes", modes});
        QTRY_VERIFY(tmux({"capture-pane", "-p", "-t", "modes"}).contains("READY"));
        js("page.tmux.go('modes', '')");
        QTRY_COMPARE(js("gates[0].session").toString(), QString("modes"));
        QTRY_VERIFY(term()->screenText().contains("READY"));
        auto isOn = [&](const char *code) { for (const QVariant &m : term()->modes()) if (m.toMap()["code"].toString() == code) return m.toMap()["on"].toBool(); return false; };
        QTRY_VERIFY(isOn("1002") && isOn("1"));
        QVERIFY(!isOn("1003")); // it wants drags, not every movement
        if (!tmux({"display-message", "-p", "#{bracket_paste_flag}"}).isEmpty()) QVERIFY(isOn("2004"));
        js("gates[0].go('work', '')");
        QTRY_COMPARE(js("gates[0].session").toString(), QString("work"));
        act("goto_tab:3");
        const int before3 = tabs();
        act("duplicate_tab"); // that is for tmux to do
        QCOMPARE(tabs(), before3);
        // What is copied by a coprocess, and the pane in use when one comes back
        QVERIFY(term()->startCoprocess("exec cat > " + m_dir.filePath("co")));
        QTRY_VERIFY(QFile::exists(m_dir.filePath("co")));
        term()->sendBytes("echo Hello''Here\r");
        QTRY_VERIFY(term()->screenText().contains("HelloHere"));
        QTRY_VERIFY([&] { QFile f(m_dir.filePath("co")); return f.open(QIODevice::ReadOnly) && f.readAll().contains("HelloHere"); }());
        term()->stopCoprocess();
        const QString chosen = tmux({"display-message", "-p", "#{pane_id}"});
        act("tmux_detach"); // it goes on without us
        QTRY_COMPARE(js("gates.length").toInt(), 0);
        QTRY_VERIFY(js("tabModel.count").toInt() <= 2);
        QCOMPARE(tmux({"list-windows", "-F", "x"}).count('x'), 1);
        js("newTab('', \"" + QString(attach).replace("'bash --norc --noprofile'", "bash") + "\")");
        QTRY_VERIFY(!js("page.tmuxWindow").toString().isEmpty() && panes() == 2);
        QTRY_VERIFY(js("page.panes.some(p => p.term.screenText().includes('over 42'))").toBool() || js("page.panes.length").toInt() == 2);
        QCOMPARE(tmux({"display-message", "-p", "#{pane_id}"}), chosen); // looking at it changes nothing there
        tmux({"kill-server"}); // and that is the end of it
        QTRY_COMPARE(js("gates.length").toInt(), 0);
        for (int i = 0; i < tabs(); ++i) QVERIFY(js(QString("tabModel.get(%1).page.tmuxWindow").arg(i)).toString().isEmpty());
        QTest::qWait(50);
    }
    // How long until a typed key is drawn while an agent redraws all the time.
    void typingStaysQuick_data()
    {
        QTest::addColumn<QString>("load");
        QTest::newRow("quiet") << "0 30 1";
        QTest::newRow("30 frames a second") << "30 30 1";
        QTest::newRow("60, in pieces") << "60 30 3";
        QTest::newRow("as fast as it can") << "100000 30 1";
        QTest::newRow("as fast as it can, in pieces") << "100000 40 6";
        QTest::newRow("long session, no full screen") << "30 20 1 100000 2000 scroll";
        QTest::newRow("after a long session") << "30 30 1 100000 2000";
    }
    void typingStaysQuick()
    {
        QFETCH(QString, load);
        if (qEnvironmentVariableIsSet("PROBE_LOOK")) act("look:" + qEnvironmentVariable("PROBE_LOOK"));
        if (qEnvironmentVariableIsSet("PROBE_SIZE")) m_win->resize(1536, 864);
        js(QString("newTab('', 'python3 %1/busy-agent.py %2')").arg(QFINDTESTDATA("busy-agent.py").section('/', 0, -2), load));
        TerminalView *t = term();
        QTRY_VERIFY_WITH_TIMEOUT(t->visibleRows().value(0).startsWith("keys=0."), 20000);
        QTest::qWait(300);
        QList<double> took;
        double longest = 0;
        int seen = 0;
        QElapsedTimer clock, beat;
        auto drawn = QObject::connect(t, &TerminalView::painted, this, [&] {
            const QString first = t->visibleRows().value(0);
            seen = qMax(seen, first.section('=', 1).section('.', 0, 0).toInt());
        }, Qt::DirectConnection);
        beat.start();
        // Whatever else the computer does at the time must not decide: only what is slow twice is slow.
        for (int round = 0; round < 2 && (!round || took[20] >= 80 || longest >= 400); ++round) {
        took.clear();
        for (int i = round * 40 + 1; i <= round * 40 + 40; ++i) {
            clock.start();
            QTest::keyClick(m_win, Qt::Key_A);
            while (seen < i && clock.elapsed() < 3000) { QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 5); }
            took << clock.nsecsElapsed() / 1e6;
            QTest::qWait(12);
        }
        std::sort(took.begin(), took.end());
        longest = took.last();
        qInfo().noquote() << QString("typical %1 ms, slow one %2 ms, worst %3 ms").arg(took[20], 0, 'f', 1).arg(took[37], 0, 'f', 1).arg(longest, 0, 'f', 1);
        }
        QObject::disconnect(drawn);
        QVERIFY2(took[20] < 80 && longest < 400, "typing lags");
    }
    void askingTheAi()
    {
        const QString fake = script("fake-ai", "#!/bin/sh\ncat > " + m_dir.filePath("asked").toUtf8() + "\nprintf 'Try this:\\n```sh\\necho hello\\n```\\nThat greets.'\n");
        act("ai_ask");
        QVERIFY(!js("aiPanel.chosen").toBool());
        key(Qt::Key_Escape);
        set("ai-command", fake);
        type("api_key=abcdefgh1234 and words");
        QTRY_VERIFY(term()->screenText().contains("and words"));
        act("ai_explain");
        QTRY_COMPARE(js("aiPanel.turns.length").toInt(), 2);
        QFile f(m_dir.filePath("asked"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray sent = f.readAll();
        QVERIFY(sent.contains("and words") && sent.contains("<terminal>") && !sent.contains("abcdefgh1234"));
        QCOMPARE(js("aiPanel.lastCode()").toString(), QString("echo hello"));
        QTest::qWait(30);
        QSignalSpy typed(term(), &TerminalView::typed);
        key(Qt::Key_Return); // takes the suggestion
        QCOMPARE(typed.size(), 1);
        QVERIFY(typed[0][0].toByteArray().contains("echo hello"));
        QVERIFY(!typed[0][0].toByteArray().contains('\r') && !typed[0][0].toByteArray().contains('\n')); // but does not run it
        QTRY_VERIFY(term()->hasActiveFocus());
        set("ai-command", script("sad-ai", "#!/bin/sh\necho 'not signed in' >&2\nexit 3\n"));
        act("ai_ask:hello");
        QTRY_VERIFY(js("aiPanel.trouble").toString().contains("not signed in"));
        key(Qt::Key_Escape);
        set("ai-command", script("half-ai", "#!/bin/sh\ncat >/dev/null\nprintf 'Do:\\n```sh\\nrm -r part'\necho broke >&2\nexit 3\n"));
        act("ai_ask:again");
        QTRY_VERIFY(js("aiPanel.trouble").toString().contains("broke"));
        QVERIFY(js("aiPanel.turns[aiPanel.turns.length - 1].text").toString().contains("rm -r part")); // to read, not to run
        QVERIFY(!js("aiPanel.lastCode()").toString().contains("rm"));
        key(Qt::Key_Escape);
        m_cfg->unset("ai-command");
    }
    void shortcutsReachTheWindow()
    {
#ifdef Q_OS_MACOS
        const auto a = Qt::ControlModifier;
        const auto down = Qt::Key_D;
#else
        const auto a = Qt::ControlModifier | Qt::ShiftModifier;
        const auto down = Qt::Key_E;
#endif
        key(Qt::Key_T, a);
        QCOMPARE(tabs(), 2);
        key(Qt::Key_D, a);
        QCOMPARE(panes(), 2);
        key(down, a | Qt::ShiftModifier);
        QCOMPARE(panes(), 3);
        QVERIFY(term()->hasActiveFocus());
        key(Qt::Key_W, a);
        QCOMPARE(panes(), 2);
        QVERIFY(term()->hasActiveFocus());
    }

    void splitsTileAndNavigate()
    {
        act("split_right");
        act("split_down");
        TerminalView *bottomRight = term();
        act("focus_up");
        TerminalView *topRight = term();
        QVERIFY(topRight != bottomRight);
        act("focus_left");
        QVERIFY(term() != topRight && term() != bottomRight);
        QVERIFY(term()->height() > topRight->height() * 1.8);
        QVERIFY(std::abs(term()->width() - topRight->width()) <= 2);
        act("toggle_zoom");
        QVERIFY(term()->width() > 990);
        act("toggle_zoom");
        QVERIFY(term()->width() < 520);
        act("close_pane");
        QCOMPARE(panes(), 2);
        QVERIFY(topRight->width() > 990); // the survivors take the space
    }

    void dividerDrags()
    {
        act("split_right");
        act("focus_left");
        const double before = term()->width();
        drag({500, 300}, {700, 300});
        QVERIFY2(std::abs(term()->width() - before - 200) < 6, qPrintable(QString::number(term()->width())));
        QCOMPARE(panes(), 2);
    }

    void tabsReorderByDragging()
    {
        act("new_tab");
        act("new_tab");
        QCOMPARE(tabs(), 3);
        QObject *third = js("page").value<QObject *>();
        drag({230 * 2 + 60, 17}, {60, 17});
        QCOMPARE(js("tabModel.get(0).page").value<QObject *>(), third);
        QCOMPARE(current(), 0);
        QVERIFY(term()->hasActiveFocus());
    }
    void middleClickClosesTab()
    {
        act("new_tab");
        QTest::mouseClick(m_win, Qt::MiddleButton, {}, {60, 17});
        QTRY_COMPARE(tabs(), 1);
        QTRY_VERIFY(term() && term()->hasActiveFocus());
    }

    void verticalTabsExpandOnHover_data()
    {
        QTest::addColumn<QString>("edge");
        QTest::newRow("left") << "left";
        QTest::newRow("right") << "right";
    }
    void verticalTabsExpandOnHover()
    {
        QFETCH(QString, edge);
        set("tab-position", edge);
        act("new_tab");
        moveMouse({500, 300});
        QTRY_COMPARE(strip()->width(), 46.0);
        QTRY_VERIFY(std::abs(term()->width() - 954) < 1);
        const QSize grid = term()->gridSize();
        const int x = edge == "left" ? 20 : 980;
        moveMouse({x, 300});
        QTRY_COMPARE(strip()->width(), 220.0);
        if (edge == "right") QCOMPARE(strip()->x(), 780.0);
        QCOMPARE(term()->gridSize(), grid); // the text underneath must not reflow
        moveMouse({500, 300});
        QTRY_COMPARE(strip()->width(), 46.0);
        set("tab-expand", "always");
        QTRY_COMPARE(strip()->width(), 220.0);
        QTRY_VERIFY(std::abs(term()->width() - 780) < 1);
        set("tab-expand", "hover");
    }

    void buttonsStayUnderThePointer()
    {
        set("tab-position", "right"); // the bar grows to the left here
        moveMouse({500, 300});
        QTRY_COMPARE(strip()->width(), 46.0);
        const QPoint gear(977, 600 - 10 - 13);
        moveMouse(gear);
        QTRY_COMPARE(strip()->width(), 220.0);
        QTest::mouseClick(m_win, Qt::LeftButton, {}, gear);
        QCOMPARE(js("settings.open").toBool(), true);
        js("settings.hide()");
    }
    // Afterglow is for what the terminal shows. A button that lights up again
    // after the pointer has left looks like flicker. Needs a GPU, see below.
    void controlsLeaveNoAfterglow()
    {
        const auto api = m_win->rendererInterface()->graphicsApi();
        if (api == QSGRendererInterface::Null || api == QSGRendererInterface::Software) QSKIP("nothing is drawn here");
        if (qEnvironmentVariableIsSet("NO_PIXELS")) QSKIP("the picture cannot be read here");
        act("look:ibm-3278");
        set("tab-position", "left");
        m_win->resize(760, 500);
        const QPoint button(23, 477);
        auto light = [&] {
            const QImage f = m_win->grabWindow();
            const double k = m_win->effectiveDevicePixelRatio();
            double sum = 0;
            for (int y = -10; y < 10; ++y) for (int x = -10; x < 10; ++x) sum += qGray(f.pixel(int((button.x() + x) * k), int((button.y() + y) * k)));
            return sum / 400;
        };
        moveMouse({500, 250});
        QTest::qWait(800);
        const double dark = light();
        moveMouse(button);
        for (int i = 0; i < 6; ++i) { type("x"); QTest::qWait(80); }
        QVERIFY(light() > dark + 40);
        moveMouse({500, 250});
        QTest::qWait(60);
        for (int i = 0; i < 10; ++i) {
            type("x"); // every repaint of the terminal used to bring the ghost back
            QTest::qWait(30);
            const double now = light();
            QVERIFY2(now < dark + 15, qPrintable(QString("%1 after %2").arg(now).arg(dark)));
        }
        act("look:neon-cyan");
    }
    void webPagesKeepTheirColors()
    {
        // White, which most pages are written on, was a glaring yellow on an amber screen and lit up what was beside it.
        const auto api = m_win->rendererInterface()->graphicsApi();
        if (api == QSGRendererInterface::Null || api == QSGRendererInterface::Software) QSKIP("nothing is drawn here");
        if (qEnvironmentVariableIsSet("NO_PIXELS")) QSKIP("the picture cannot be read here");
        act("look:amber");
        for (const char *k : {"noise", "flicker", "jitter", "glow-line", "horizontal-sync"}) set(k, 0);
        set("bloom", 1);
        m_cfg->setListed("trigger", "highlight-line:#ffffff ^WHITE", true);
        m_win->resize(760, 500);
        QTest::qWait(300);
        QByteArray lines = "\x1b[2J\x1b[H";
        for (int i = 0; i < 8; ++i) lines += "WHITE\r\n";
        print(lines);
        const double bottom = std::ceil(term()->mapToScene({0, term()->rowTop(8)}).y());
        const auto color = [&](double x, double y) { const QImage f = m_win->grabWindow(); const double k = m_win->effectiveDevicePixelRatio(); return f.pixelColor(int(x * k), int(y * k)); };
        QTRY_VERIFY(color(600, bottom - 30).red() > 200);
        const QColor tube = color(600, bottom - 30);
        QVERIFY2(tube.blue() < 120, qPrintable(tube.name())); // amber, whatever is written
        const int lit = qGray(color(600, bottom + 12).rgb());
        // As if a page were there
        js("effects.plains = [Qt.rect(400, 0, 360, " + QString::number(bottom) + ")]");
        QTRY_COMPARE(color(600, bottom - 30).name(), QString("#ffffff"));
        const QColor beside = color(200, bottom - 30); // everything is as before
        QVERIFY2(qAbs(beside.red() - tube.red()) + qAbs(beside.green() - tube.green()) + qAbs(beside.blue() - tube.blue()) < 25, qPrintable(beside.name() + " was " + tube.name()));
        QTRY_VERIFY_WITH_TIMEOUT(qGray(color(600, bottom + 12).rgb()) < lit - 10, 3000); // and it gives no light
        m_cfg->setListed("trigger", "highlight-line:#ffffff ^WHITE", false);
        for (const char *k : {"noise", "flicker", "jitter", "glow-line", "horizontal-sync", "bloom"}) m_cfg->unset(k);
        act("look:neon-cyan");
    }
    void afterglowKeepsItsColor()
    {
        // Every channel faded at the pace of the beam's own: on an amber screen what had been yellow left a green ghost, and white a blue one.
        const auto api = m_win->rendererInterface()->graphicsApi();
        if (api == QSGRendererInterface::Null || api == QSGRendererInterface::Software) QSKIP("nothing is drawn here");
        if (qEnvironmentVariableIsSet("NO_PIXELS")) QSKIP("the picture cannot be read here");
        act("look:amber");
        const QStringList off = {"noise", "flicker", "jitter", "glow-line", "bloom", "ambient", "scanlines", "rgb-shift", "horizontal-sync", "vignette"};
        for (const QString &k : off) set(k.toLatin1(), 0);
        set("persistence", 1);
        m_cfg->setListed("trigger", "highlight-line:#ffee00 ^YELLOW", true);
        m_cfg->setListed("trigger", "highlight-line:#ffffff ^WHITE", true);
        m_win->resize(760, 500);
        QTest::qWait(300);
        const auto at = [&](int row) { // the middle of an empty part of the line
            const QImage f = m_win->grabWindow();
            const double k = m_win->effectiveDevicePixelRatio();
            const QPointF p = term()->mapToScene({term()->width() * 0.8, (row + 0.5) * term()->cellSize().height() + 4});
            return f.pixelColor(int(p.x() * k), int(p.y() * k));
        };
        const auto name = [](const QColor &c) { return qPrintable(c.name()); };
        const QColor dark = at(1);
        print("\x1b[2J\x1b[H\r\nYELLOW\r\nWHITE\r\n");
        QTRY_VERIFY(at(1).red() > 180 && at(2).red() > 180);
        const QColor yellow = at(1), white = at(2);
        print("\x1b[2J\x1b[H");
        QTest::qWait(500); // about a third of the way
        const QColor was = at(1), and_ = at(2);
        QVERIFY2(was.red() > dark.red() + 15, name(was)); // still there
        QVERIFY2(was.red() >= was.green() && was.green() > was.blue() + 8, name(was));
        const auto hue = [&](const QColor &c, const QColor &of) { return (c.green() - dark.green()) / qMax(1.0, double(c.red() - dark.red())) / ((of.green() - dark.green()) / double(of.red() - dark.red())); };
        QVERIFY2(hue(was, yellow) > 0.75 && hue(was, yellow) < 1.3, qPrintable(was.name() + " after " + yellow.name()));
        QVERIFY2(hue(and_, white) > 0.75 && hue(and_, white) < 1.3 && and_.blue() < and_.red() + 12, qPrintable(and_.name() + " after " + white.name()));
        m_cfg->setListed("trigger", "highlight-line:#ffee00 ^YELLOW", false);
        m_cfg->setListed("trigger", "highlight-line:#ffffff ^WHITE", false);
        for (const QString &k : off) m_cfg->unset(k);
        m_cfg->unset("persistence");
        act("look:neon-cyan");
    }
    // Qt freed the afterglow's texture while the frame still used it whenever the
    // window changed its size or scale: crashes seconds after the start. The
    // "memory" test runs this with an allocator that notices.
    void afterglowSurvivesResizing()
    {
        const auto api = m_win->rendererInterface()->graphicsApi();
        if (api == QSGRendererInterface::Null || api == QSGRendererInterface::Software) QSKIP("nothing is drawn here");
        act("look:ibm-3278");
        for (const char *k : {"noise", "flicker", "jitter", "glow-line", "bloom", "ambient"}) set(k, 0);
        set("bloom", 0.5);
        set("persistence", 1);
        for (int i = 0; i < 12; ++i) {
            m_win->resize(420 + (i * 137) % 340, 300 + (i * 91) % 280);
            type("x");
            QTest::qWait(60);
        }
        if (qEnvironmentVariableIsSet("NO_PIXELS")) { QTest::qWait(700); return; }
        m_win->resize(760, 500);
        QTest::qWait(700);
        auto light = [&] {
            const QImage f = m_win->grabWindow();
            double sum = 0;
            for (int y = f.height() / 2; y < f.height() * 3 / 4; ++y) for (int x = f.width() / 4; x < f.width() / 2; ++x) sum += qGray(f.pixel(x, y));
            return sum / (f.height() / 4.0) / (f.width() / 4.0);
        };
        auto print = [&](const QByteArray &s) { QMetaObject::invokeMethod(term(), "printForTest", Q_ARG(QByteArray, s)); };
        const double dark = light();
        print("\x1b[H\x1b[7m" + QByteArray(6000, ' ') + "\x1b[0m");
        QTest::qWait(150);
        const double bright = light();
        QVERIFY2(bright > dark + 50, qPrintable(QString("%1 after %2").arg(bright).arg(dark)));
        print("\x1b[2J\x1b[H");
        QTest::qWait(150);
        const double glow = light(); // still fading
        QVERIFY2(glow > dark + 8 && glow < bright, qPrintable(QString("%1 between %2 and %3").arg(glow).arg(dark).arg(bright)));
        QTRY_VERIFY(light() < dark + 4); // and gone
        act("look:neon-cyan");
    }
    void panesMoveWithTheirProgram()
    {
        act("split_right");
        QCOMPARE(panes(), 2);
        type("moving");
        QTRY_VERIFY(term()->screenText().contains("moving"));
        const QString id = term()->paneId();
        const auto across = [&] { return js("page.current.x").toDouble(); };
        QVERIFY(across() > 100);
        act("swap_pane:left");
        QCOMPARE(term()->paneId(), id);
        QCOMPARE(across(), 0.0);

        act("pane_to_new_tab");
        QCOMPARE(tabs(), 2);
        QCOMPARE(panes(), 1);
        QCOMPARE(term()->paneId(), id);
        QCOMPARE(js("tabModel.get(0).page.panes.length").toInt(), 1);
        QTRY_VERIFY(term()->hasActiveFocus());
        type("-on");
        QTRY_VERIFY(term()->screenText().contains("moving-on"));

        act("pane_to_tab"); // the list offers the other one
        QCOMPARE(offered().size(), 1);
        js("palette.run(0)");
        QTRY_COMPARE(tabs(), 1);
        QCOMPARE(panes(), 2);
        QCOMPARE(term()->paneId(), id);

        QQuickWindow *first = m_win;
        act("pane_to_new_window");
        QCOMPARE(panes(), 1);
        QVERIFY(term()->paneId() != id);
        for (QWindow *w : QGuiApplication::topLevelWindows()) // OpenGL has a hidden one of its own
            if (auto *q = qobject_cast<QQuickWindow *>(w); q && q != first && q->isVisible()) m_win = q;
        QVERIFY(m_win != first);
        QVERIFY(QTest::qWaitForWindowExposed(m_win));
        m_win->requestActivate();
        QTRY_VERIFY(term() && term()->paneId() == id && term()->hasActiveFocus());
        type("-again");
        QTRY_VERIFY(term()->screenText().contains("moving-on-again"));
        // The window it came from may go; the pane is no longer its.
        first->setProperty("closing", true);
        first->close();
        QTest::qWait(60);
        type("!");
        QTRY_VERIFY(term()->screenText().contains("again!"));
    }
    void tabsHide()
    {
        act("new_tab");
        type("still-here");
        QTRY_VERIFY(term()->screenText().contains("still-here"));
        const QString id = term()->paneId();
        act("bury_tab");
        QCOMPARE(tabs(), 1);
        QVERIFY(term()->paneId() != id);
        act("bury_tab"); // not the last one
        QCOMPARE(tabs(), 1);
        act("buried_tabs");
        QCOMPARE(offered().size(), 1);
        js("palette.run(0)");
        QCOMPARE(tabs(), 2);
        QCOMPARE(term()->paneId(), id);
        QVERIFY(term()->screenText().contains("still-here"));
    }
    void typingInEveryTab()
    {
        act("new_tab");
        QTRY_VERIFY(term()->hasActiveFocus());
        act("toggle_broadcast_all");
        type("both");
        QTRY_VERIFY(js("tabModel.get(0).page.current.term.screenText().includes('both') && tabModel.get(1).page.current.term.screenText().includes('both')").toBool());
        act("toggle_broadcast_all");
        type("one");
        QTRY_VERIFY(term()->screenText().contains("bothone"));
        QVERIFY(!js("tabModel.get(0).page.current.term.screenText().includes('one')").toBool());
    }
    void restartKeepsTheText()
    {
        type("before");
        QTRY_VERIFY(term()->screenText().contains("before"));
        const QString id = term()->paneId();
        for (int i = 0; i < 3; ++i) { term()->restart(); QTest::qWait(40); }
        type("after");
        QTRY_VERIFY(term()->screenText().contains("after"));
        QVERIFY(term()->screenText().contains("before") && term()->screenText().contains("[restarted]"));
        QCOMPARE(term()->paneId(), id);
        QCOMPARE(tabs(), 1); // the end of the old program closed nothing
    }
    void notesAndLinks()
    {
        print("first line\r\nsee https://a.example/x, and (https://b.example/y).\r\n");
        act("annotate:look here");
        print("third\r\n");
        for (int i = 0; i < 200; ++i) print("filler\r\n");
        const QVariantList l = term()->marks();
        QCOMPARE(l.size(), 1);
        QCOMPARE(l[0].toMap()["note"].toString(), QString("look here"));
        QCOMPARE(l[0].toMap()["text"].toString(), QString("third"));
        act("marks");
        js("palette.run(0)");
        QTRY_VERIFY(term()->visibleRows().contains("third"));
        QCOMPARE(term()->links(), QStringList({"https://b.example/y", "https://a.example/x"}));
        act("clear_marks");
        QVERIFY(term()->marks().isEmpty());
        act("filter");
        type("first");
        QCOMPARE(offered(), QStringList{"first line"});
        js("palette.hide()");
    }
    void specialCopyAndPaste()
    {
        auto *board = QGuiApplication::clipboard();
        print("\x1b[31mred\x1b[0m   end\r\n");
        QVERIFY(!term()->copyAs("styled"));
        term()->selectAll();
        QVERIFY(term()->copyAs("styled"));
        QVERIFY(board->mimeData()->hasHtml() && board->mimeData()->html().contains("red"));
        QVERIFY(board->text().contains("red   end"));
        QVERIFY(term()->copyAs("codes"));
        QVERIFY(board->text().contains("\x1b["));
        QVERIFY(term()->copyAs("line"));
        QCOMPARE(board->text(), QString("red end"));
        term()->clearSelection();

        auto pasted = [&](const QString &what, const char *how) {
            board->setText(what);
            print("\x1b[2J\x1b[H");
            const QString wrong = term()->pasteAs(how);
            QTest::qWait(60);
            return wrong.isEmpty() ? term()->screenText().trimmed() : wrong;
        };
        QCOMPARE(pasted("a\nb", "line"), QString("a b"));
        QCOMPARE(pasted("a\tb", "spaces"), QString("a    b"));
        QCOMPARE(pasted("hello", "base64"), QString("aGVsbG8="));
        QCOMPARE(pasted("aGVsbG8=", "decoded"), QString("hello"));
        QCOMPARE(pasted(QString::fromUtf8("\u201cx\u201d\u200b \u2013y"), "plain"), QString("\"x\" -y"));
        QVERIFY(!term()->pasteAs("file", "/does/not/exist").isEmpty());
    }
    void triggersAct()
    {
        const QString made = m_dir.filePath("made");
        m_cfg->flush();
        QFile f(m_cfg->path());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray before = f.readAll();
        f.close();
        auto write = [&](const QByteArray &b) { m_cfg->flush(); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(b); f.close(); m_cfg->reload(); };
        write(before + "\ntrigger = title:\"Building \\1\" ^build (\\w+)\ntrigger = capture ^error:\ntrigger = stop ^error: ignore"
              "\ntrigger = send:yes-\\1 ^Continue with (\\S+)\\?\ntrigger = run:\"printf %s \\\"$1\\\" > " + made.toUtf8() + "\" ^name (.*)$\ntrigger = mark:\"it broke\" ^error\ntrigger = nonsense x\n");
        QCOMPARE(m_cfg->errors().size(), 1);
        QVERIFY(m_cfg->errors()[0].contains("a trigger is"));
        print("build kernel\r\nerror: ignore this\r\nerror: real\r\nname $(touch " + m_dir.filePath("bad").toUtf8() + ")\r\nContinue with a;b?\r\n");
        QTRY_COMPARE(term()->title().isEmpty() ? QString() : js("page.title").toString(), QString("Building kernel"));
        QTRY_VERIFY(term()->screenText().contains("yes-a;b"));
        QCOMPARE(js("caught.length").toInt(), 2);
        QCOMPARE(term()->marks().value(0).toMap()["note"].toString(), QString("it broke"));
        QTRY_VERIFY(QFileInfo(made).size() > 0);
        QFile g(made);
        QVERIFY(g.open(QIODevice::ReadOnly));
        QVERIFY(g.readAll().startsWith("$(touch")); // as text, never as a command
        QVERIFY(!QFile::exists(m_dir.filePath("bad")));
        write(before);
        QVERIFY(m_cfg->errors().isEmpty());
    }
    void coprocessTalks()
    {
        QVERIFY(!term()->startCoprocess(" "));
        QVERIFY(term()->startCoprocess("while read -r l; do case $l in *ping*) printf 'pong\\r';; esac; done"));
        QVERIFY(term()->coprocess());
        type("ping");
        key(Qt::Key_Return);
        QTRY_VERIFY(term()->screenText().contains("pong"));
        term()->stopCoprocess();
        QVERIFY(!term()->coprocess());
    }
    void passwordsStayInTheKeychain()
    {
        const QByteArray path = qgetenv("PATH");
#ifdef Q_OS_MACOS
        QSKIP("the fake keychain is Linux's");
#endif
        script("bin/secret-tool", "#!/bin/sh\nd=" + m_dir.path().toUtf8() + "/keys; mkdir -p \"$d\"\nfor n; do :; done\ncase $1 in store) cat > \"$d/$n\";; lookup) cat \"$d/$n\";; clear) rm -f \"$d/$n\";; esac\n");
        qputenv("PATH", m_dir.path().toUtf8() + "/bin:" + path);
        act("save_password");
        type("server");
        js("palette.run(0)");
        QTRY_VERIFY(js("palette.hidden").toBool());
        type("s3cret");
        key(Qt::Key_Return);
        QTRY_COMPARE(m_app->passwords(), QStringList{"server"});
        QFile names(m_dir.filePath("axeterm/passwords"));
        QVERIFY(names.open(QIODevice::ReadOnly));
        QCOMPARE(names.readAll(), QByteArray("server\n"));

        // cat shows what is typed, so it has to be confirmed
        act("password:server");
        QTRY_VERIFY(js("dialog.open").toBool());
        QVERIFY(!term()->screenText().contains("s3cret"));
        js("dialog.finish(false)");
        // This asks the way sudo does
        const QString got = m_dir.filePath("got");
        js(QString("newTab('', '%1')").arg(script("ask", "#!/bin/sh\nstty -echo\nprintf 'Password: '\nread -r p\nprintf %s \"$p\" > " + got.toUtf8() + "\nsleep 20\n")));
        QTRY_VERIFY(term()->screenText().contains("Password:") && term()->asksForSecret());
        act("password:server");
        QTRY_COMPARE(QFileInfo(got).size(), 6);
        QVERIFY(!js("dialog.open").toBool());
        QVERIFY(!term()->screenText().contains("s3cret"));
        m_app->forgetPassword("server");
        QTRY_VERIFY(m_app->passwords().isEmpty());
        qputenv("PATH", path);
    }
    void panelsFitEveryWindow_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::newRow("wide") << QSize(1000, 600);
        QTest::newRow("thin") << QSize(340, 640);
        QTest::newRow("small") << QSize(380, 340);
        QTest::newRow("flat") << QSize(1000, 180);
    }
    void panelsFitEveryWindow()
    {
        QFETCH(QSize, size);
        set("tab-position", "left");
        moveMouse(QPoint(size.width() / 2, size.height() / 2));
        m_win->resize(size);
        type("early");
        QTRY_VERIFY(term()->frames() > 0);
        QStringList bad;
        const auto look = [&](const QString &panel, const QString &what = {}, int wait = 250) { // some slide in
            QTest::qWait(wait);
            QStringList now;
            for (QDeadlineTimer end(3000); !(now = clashes(panel)).isEmpty() && !end.hasExpired();) QTest::qWait(50); // a slow computer has not drawn it yet
            for (const QString &s : std::as_const(now)) bad << panel + what + ": " + s;
        };
        act("settings");
        for (int i = 0; i < 7; ++i) {
            js("settings.section = " + QString::number(i));
            QQuickItem *list = nullptr; // all of it, one screen after the other
            for (QQuickItem *c : js("settings").value<QQuickItem *>()->childItems()) if (c->inherits("QQuickFlickable")) list = c;
            QVERIFY(list);
            const double end = list->property("contentHeight").toDouble() - list->height();
            for (double y = 0;; y = qMin(end, y + qMax(60.0, list->height() - 40))) {
                list->setProperty("contentY", qMax(0.0, y));
                look("settings", " " + QString::number(i), i || y > 0 ? 20 : 250);
                if (y >= end) break;
            }
            list->setProperty("contentY", 0);
        }
        key(Qt::Key_Escape);
        const std::pair<const char *, const char *> panels[] = {{"command_palette", "palette"}, {"ai_ask", "aiPanel"}, {"search", "search"}, {"composer", "composer"},
                                                                {"agents", "agentList"}, {"instant_replay", "replay"}, {"tab_overview", "overview"}};
        for (const auto &[action, panel] : panels) {
            act(action);
            look(panel, {}, QByteArray(panel) == "aiPanel" ? 250 : 40);
            key(Qt::Key_Escape);
        }
        act("inspector");
        look("inspectorLazy.item", {}, 40);
        act("inspector");
        js("menu.popup(width - 5, height - 5)");
        look("menu", {}, 40);
        QVERIFY(js("menu.children[1].y + menu.children[1].height <= height").toBool());
        js("menu.open = false");
        js("ask('Close the window?', 'Something is still running in three of its tabs: make, vim and a server that has been up for days.', 'Close', () => 0)");
        look("dialog", {}, 40);
        key(Qt::Key_Escape);
        print("some words that are longer than a thin window is wide, so that they have to go on in the next line\r\n");
        term()->selectAll();
        act("read");
        look("reader", {}, 40);
        key(Qt::Key_Escape);
        // The same with something in them
        print("\x1b]0;a long title that says what is going on in this tab\x07\x1b]7501;state=blocked:app=deploy:title=Upload the build to the server:message=May I delete the old release first, all four hundred files of it?\x07");
        act("new_tab");
        print("\x1b]7501;state=working:app=claude:title=Fix the crash:progress=40\x07");
        act("agents");
        QTRY_COMPARE(js("agentList.list.length").toInt(), 2);
        look("agentList", " with two");
        key(Qt::Key_Escape);
        act("tab_overview");
        look("overview", " with two", 40);
        key(Qt::Key_Escape);
        look("strip", {}, 40);
        moveMouse({20, 60});
        look("strip", " open", 250);
        moveMouse({20, 30}); // on the tab whose agent has much to say
        look("strip", " open, at the first tab", 100);
        QVERIFY2(bad.isEmpty(), qPrintable("\n  " + bad.join("\n  ")));
    }
    void tabBarsAreTidy_data()
    {
        QTest::addColumn<QString>("edge");
        QTest::addColumn<QSize>("size");
        for (const char *e : {"left", "right", "top", "bottom"}) for (const QSize &s : {QSize(1100, 640), QSize(420, 520)}) QTest::addRow("%s %d", e, s.width()) << QString(e) << s;
    }
    void tabBarsAreTidy()
    {
        // Tabs in every state, and the mouse on each of them: nothing in the bar lies over something else.
        QFETCH(QString, edge);
        QFETCH(QSize, size);
        set("tab-position", edge.toLatin1().constData());
        moveMouse(QPoint(size.width() / 2, size.height() / 2));
        m_win->resize(size);
        const auto say = [&](const QByteArray &state) { print("\x1b]7501;" + state + "\x07"); };
        act("rename_tab"); type("pinned"); key(Qt::Key_Return); act("pin_tab"); // 1
        act("new_tab"); js("page.customTitle = 'a very long name for a tab that has to be cut somewhere in the middle'"); act("split_right"); // 2, two panes
        act("toggle_broadcast");
        act("new_tab"); act("group_tab:work"); // 3
        say("state=blocked:app=deploy:title=Upload the build to the server:message=May I delete the old release first, all four hundred files of it?");
        act("new_tab"); act("group_tab:work"); say("state=working:app=claude:title=Fix the crash that happens when a window closes:progress=40"); // 4
        act("new_tab"); act("group_tab:work/inner"); say("state=done:app=codex:title=Tests"); // 5
        act("new_tab"); act("group_tab:shut"); act("new_tab"); act("group_tab:shut"); // 6, 7
        act("new_tab"); js("page.customTitle = 'x'"); js("page.failed = page.finished = true"); // 8
        act("new_tab"); js("page.ownTint = '#ff5533'"); // 9
        act("fold_group:shut");
        QTest::qWait(300);
        QStringList bad;
        const auto look = [&](const QString &what) {
            QTest::qWait(30);
            QStringList now;
            for (QDeadlineTimer end(2000); !(now = clashes("strip")).isEmpty() && !end.hasExpired();) QTest::qWait(50);
            for (const QString &s : std::as_const(now)) bad << what + ": " + s;
        };
        look("no mouse");
        for (int i = 0; i < tabs(); ++i) {
            const QString row = QString("strip.rowAt(%1)").arg(i);
            if (!js(row + " !== null && " + row + " !== undefined").toBool()) continue;
            const QPoint p = js(QString("(() => { const t = strip.rowAt(%1), b = t.body || t; const p = b.mapToItem(null, 24, b.height / 2); return Qt.point(p.x, p.y) })()").arg(i)).toPoint();
            if (!QRect(QPoint(), m_win->size()).contains(p)) continue;
            moveMouse(p);
            QTest::qWait(i ? 0 : 300); // a rail opens
            look("on tab " + QString::number(i + 1));
        }
        for (int i : {1, 3, 8}) {
            act(("goto_tab:" + QString::number(i)).toLatin1().constData());
            look("tab " + QString::number(i) + " in front");
        }
        act("rename_tab");
        look("renaming");
        key(Qt::Key_Escape);
        QVERIFY2(bad.isEmpty(), qPrintable("\n  " + bad.join("\n  ")));
    }
    void replayShowsAllOfTheScreen()
    {
        // The corner behind the last cell, as it is seen, against what is left above the bar
        const auto fits = [&] {
            const QVariantList v = js("(() => { const t = replay.view, p = t.mapToItem(replay, t.gridSize.width * t.cellSize.width, t.rowTop(t.gridSize.height)); return [p.x, p.y, t.gridSize.width, t.gridSize.height] })()").toList();
            const double across = v[0].toDouble() / m_win->width(), down = v[1].toDouble() / (m_win->height() - 59);
            const bool good = across <= 1 && down <= 1 && qMax(across, down) > 0.9; // and no smaller than it has to be
            if (!good) qInfo() << "the last cell ends at" << v;
            return good;
        };
        type("first");
        QTRY_VERIFY(term()->frames() > 0);
        act("instant_replay");
        QCOMPARE(js("replay.view.gridSize").toSize(), term()->gridSize());
        QVERIFY(fits());
        key(Qt::Key_Escape);
        const QString file = script("big.cast", "{\"version\": 2, \"width\": 200, \"height\": 70}\n[0.1, \"o\", \"big\"]\n[0.2, \"r\", \"60x90\"]\n[0.3, \"o\", \"high\"]\n");
        act("play_recording:" + file);
        js("replay.go(0)");
        QCOMPARE(js("replay.view.gridSize").toSize(), QSize(200, 70));
        QVERIFY(fits());
        js("replay.go(2)");
        QCOMPARE(js("replay.view.gridSize").toSize(), QSize(60, 90));
        QVERIFY(fits());
        for (const QSize size : {QSize(400, 300), QSize(1400, 260), QSize(300, 900), QSize(1000, 600)}) { // also in a window of another size
            m_win->resize(size);
            QTRY_VERIFY(fits());
            js("replay.go(0)");
            QTRY_VERIFY(fits());
            js("replay.go(2)");
            QTRY_VERIFY(fits());
        }
        key(Qt::Key_Escape);
        QVERIFY(!js("replay.open").toBool());
    }
    void replayShowsThePast()
    {
        type("early");
        QTRY_VERIFY(term()->frames() > 0);
        QTest::qWait(400);
        const int then = term()->frames();
        type("-late");
        QTRY_VERIFY(term()->screenText().contains("early-late")); // letter by letter, on a busy computer
        QTest::qWait(400);
        QVERIFY(term()->frames() > then);
        act("instant_replay");
        QVERIFY(js("replay.open").toBool());
        auto shown = [&] { return js("replay.view.screenText()").toString(); };
        QVERIFY2(shown().contains("early-late"), qPrintable(shown()));
        while (js("replay.at").toInt() > then - 1) key(Qt::Key_Left);
        QVERIFY2(shown().contains("early") && !shown().contains("-late"), qPrintable(shown()));
        key(Qt::Key_X); // goes nowhere
        key(Qt::Key_Escape);
        QVERIFY(!js("replay.open").toBool());
        QVERIFY(term()->screenText().contains("early-late") && !term()->screenText().contains("x"));
        set("instant-replay", 0);
        type("z");
        QTRY_COMPARE(term()->frames(), 0);
        set("instant-replay", 4);
    }
    void replayKnowsWhatItShows()
    {
        const auto shown = [&] { return js("replay.view.screenText()").toString().section('\n', 0, 0).trimmed(); };
        const auto screen = [&](const QString &name) { // as much of it as fits, so that old ones have to go soon
            static quint32 v = 173;
            QByteArray all = "\x1b[2J\x1b[H" + name.toUtf8();
            for (int y = 2; y < term()->gridSize().height(); ++y) {
                all += "\r\n";
                for (int x = 0; x < term()->gridSize().width() - 1; ++x) { v = 1664525u * v + 1013904223u; all += char('a' + (v >> 18) % 26); }
            }
            term()->printForTest(all);
            term()->remember();
        };
        set("instant-replay", 1);
        int n = 0;
        for (int full = -1; n < 2000 && term()->frames() != full; ) { full = term()->frames(); screen(QString("frame_%1").arg(++n)); } // until one goes for each that comes
        QVERIFY(term()->frames() > 20 && n < 2000);
        const int last = n;
        act("instant_replay");
        QCOMPARE(shown(), QString("frame_%1").arg(last));
        for (int i = 0; i < 5; ++i) screen(QString("frame_%1").arg(++n));
        for (int back = 1; back < 4; ++back) { key(Qt::Key_Left); QCOMPARE(shown(), QString("frame_%1").arg(last - back)); }
        key(Qt::Key_Right);
        QCOMPARE(shown(), QString("frame_%1").arg(last - 2));
        key(Qt::Key_End);
        QCOMPARE(shown(), QString("frame_%1").arg(last));
        key(Qt::Key_Home);
        const QString first = shown();
        for (int i = 0; i < 9; ++i) screen(QString("frame_%1").arg(++n));
        key(Qt::Key_Left); // the one in view is gone, and so is what was before it
        QVERIFY2(shown().section('_', 1).toInt() > first.section('_', 1).toInt(), qPrintable(shown()));
        QCOMPARE(js("replay.at").toInt(), 0);
        for (const int full = term()->frames(), until = n + full; n < until;) screen(QString("frame_%1").arg(++n)); // all it knew are gone
        key(Qt::Key_Left);
        QVERIFY2(shown().section('_', 1).toInt() > last && js("replay.at < replay.count").toBool(), qPrintable(shown()));
        // Emptied while somebody looks, or switched off: there is nothing to look at any more
        act("clear_replay");
        QVERIFY(!js("replay.open").toBool() && term()->hasActiveFocus());
        screen("again");
        act("instant_replay");
        QCOMPARE(shown(), QString("again"));
        set("instant-replay", 0);
        QVERIFY(!js("replay.open").toBool());
        QCOMPARE(term()->frames(), 0);
        QVERIFY(term()->saveRecording(m_dir.filePath("none.cast")).isEmpty());
        set("instant-replay", 4);
        QCOMPARE(term()->frames(), 0);
        // A recording from a file needs no pane: neither the one it was opened from nor what that one remembers
        const QString file = script("three.cast", "{\"version\": 2, \"width\": 80, \"height\": 24}\n[0, \"o\", \"one\"]\n[60, \"o\", \"two\"]\n[120, \"o\", \"three\"]\n");
        act("split_right");
        act("play_recording:" + file);
        act("clear_replay");
        set("instant-replay", 0);
        js("page.closePane(page.current)");
        QTRY_COMPARE(panes(), 1);
        QVERIFY(js("replay.open && replay.activeFocus").toBool());
        key(Qt::Key_End);
        QCOMPARE(shown(), QString("onetwothree"));
        key(Qt::Key_Home);
        QCOMPARE(shown(), QString("one"));
        key(Qt::Key_Escape);
        QVERIFY(!js("replay.open").toBool() && term()->hasActiveFocus());
        // What a pane showed goes with it, but only with that one
        set("instant-replay", 4);
        for (const bool own : {false, true}) {
            act("split_right");
            screen("start"); screen("finish");
            act("instant_replay");
            js(own ? "page.closePane(replay.pane)" : "page.closePane(page.panes.find(p => p !== replay.pane))");
            QTRY_COMPARE(panes(), 1);
            QCOMPARE(js("replay.open").toBool(), !own);
            if (own) { QVERIFY(term()->hasActiveFocus()); break; }
            key(Qt::Key_Left);
            QCOMPARE(shown(), QString("start"));
            key(Qt::Key_Escape);
            term()->forgetFrames();
        }
        m_cfg->unset("instant-replay");
    }
    void modifiersTradePlaces()
    {
        QSignalSpy typed(term(), &TerminalView::typed);
        auto sent = [&](Qt::Key k, Qt::KeyboardModifiers m) { typed.clear(); key(k, m); return typed.isEmpty() ? QByteArray() : typed.last()[0].toByteArray(); };
        QCOMPARE(sent(Qt::Key_B, kCtrl), QByteArray("\x02"));
        set("key-remap", "super=ctrl, ctrl=super");
        const Qt::KeyboardModifier super = kCtrl == Qt::ControlModifier ? Qt::MetaModifier : Qt::ControlModifier;
        QCOMPARE(sent(Qt::Key_B, super), QByteArray("\x02"));
        QVERIFY(sent(Qt::Key_B, kCtrl) != QByteArray("\x02"));
        QCOMPARE(sent(Qt::Key_B, {}), QByteArray("b"));
        set("key-remap", "alt=ctrl");
        key(Qt::Key_T, Qt::AltModifier | Qt::ShiftModifier); // shortcuts follow
        QTRY_COMPARE(tabs(), kCtrl == Qt::ControlModifier ? 2 : 1);
        m_cfg->unset("key-remap");
    }
    void charactersWithTheirOwnFont()
    {
        GlyphCache::Key k;
        k.family = "JetBrainsMono Nerd Font Mono";
        k.pixelSize = 24;
        auto picture = [](GlyphCache &c, const QString &s) { const AtlasRect r = c.shape(s, {0}, 0, false).value(0).rect; return c.image().copy(r.x, r.y, r.w, r.h); };
        GlyphCache plain(k);
        k.ranges = "U+0041-U+0043 = OpenDyslexicM Nerd Font Mono, U+E000=nothing, junk";
        GlyphCache own(k);
        QVERIFY(!picture(plain, "B").isNull());
        QVERIFY(picture(plain, "B") != picture(own, "B"));
        QCOMPARE(picture(plain, "x"), picture(own, "x"));
        QCOMPARE(plain.cellWidth(), own.cellWidth());
        // The picture of all glyphs grows with them, in both directions, and is given up before it is too large
        GlyphCache::Key big = k;
        big.pixelSize = 900;
        auto one = GlyphCache::get(big);
        const AtlasRect wide = one->shape(QStringLiteral("<!--"), {0, 1, 2, 3}, 0, false).value(0).rect;
        one->shape(QStringLiteral("===="), {0, 1, 2, 3}, 0, false);
        QVERIFY(wide.x + wide.w <= one->image().width() && one->image().width() > 1024);
        QVERIFY(!one->full()); // not at once
        for (char c = 'A'; c <= 'z'; ++c) for (int style : {0, 1}) one->shape(QString(QChar(c)), {0}, style, false);
        if (!one->full()) QCOMPARE(GlyphCache::get(big), one); // a busy computer may have taken its two seconds for this
        QTest::qWait(2100);
        QVERIFY(one->full());
        auto two = GlyphCache::get(big);
        QVERIFY(two != one && !two->full());
        QCOMPARE(GlyphCache::get(big), two);
        // Characters that the font does not have, and what follows them
        for (const QString &s : {QString(u"1:16\u202fAM"), QString(u"a\u23f5b\u23f5cd"), QString(u"\u23f5\u23f5x"), QString(u"-\u2003>\u23f5e\u0301x"), QString(u"ab\U0001F9F6cd")}) {
            QList<quint16> cells;
            QSet<int> want, got;
            for (qsizetype i = 0, n = 0; i < s.size(); ++i) {
                if (!s[i].isLowSurrogate() && s[i] != QChar(0x301) && i) ++n;
                cells << quint16(n);
                if (s[i] != QChar(0x202f) && s[i] != QChar(0x2003)) want << int(n);
            }
            for (const ShapedGlyph &g : plain.shape(s, cells, 0, false)) got << g.cell;
            QCOMPARE(got, want);
        }
        set("font-codepoint-map", "U+0041=OpenDyslexicM Nerd Font Mono");
        m_cfg->unset("font-codepoint-map");
    }
    void linesHaveTimes()
    {
        QVERIFY(term()->noteAt(0).isEmpty());
        auto line = [&](const char *s) { type(s); key(Qt::Key_Return); QTRY_COMPARE(term()->screenText().count(s), 2); };
        const QTime from = QTime::currentTime().addSecs(-1);
        line("one");
        QTest::qWait(1200);
        line("two");
        act("toggle_line_times"); // they were kept all the time
        QTRY_VERIFY(!term()->noteAt(2).isEmpty());
        const QTime a = QTime::fromString(term()->noteAt(0), "HH:mm:ss"), b = QTime::fromString(term()->noteAt(2), "HH:mm:ss");
        QVERIFY2(a.isValid() && a >= from && b > a, qPrintable(term()->noteAt(0) + " " + term()->noteAt(2)));
        QVERIFY(term()->noteAt(8).isEmpty()); // nothing printed there
        act("toggle_line_times");
        QTRY_VERIFY(term()->noteAt(0).isEmpty());
    }
    void theDropDownKeepsToItself()
    {
        set("drop-down-autohide", false);
        for (const char *state : {"maximized", "fullscreen", "normal"}) {
            set("window-state", state);
            const auto before = QGuiApplication::topLevelWindows();
            m_app->toggleDropDown();
            QQuickWindow *drop = nullptr;
            for (QWindow *w : QGuiApplication::topLevelWindows()) if (!before.contains(w) && qobject_cast<QQuickWindow *>(w)) drop = qobject_cast<QQuickWindow *>(w);
            QVERIFY2(drop, state);
            QVERIFY2(drop->isVisible(), state);
            QCOMPARE(drop->height(), drop->screen()->size().height() * 45 / 100);
            m_app->remote("toggle");
            QVERIFY(!m_win->isVisible() && drop->isVisible());
            m_app->remote("toggle");
            QVERIFY(m_win->isVisible() && drop->isVisible());
            m_app->toggleDropDown();
            QVERIFY(m_win->isVisible() && !drop->isVisible());
            m_app->remote("toggle");
            QVERIFY(!m_win->isVisible() && !drop->isVisible());
            m_app->remote("toggle");
            QVERIFY(m_win->isVisible() && !drop->isVisible());
            drop->setProperty("closing", true);
            drop->show();
            drop->close();
            QTest::qWait(30);
        }
        m_cfg->unset("window-state");
        m_cfg->unset("drop-down-autohide");
    }
    void windowDropsDown()
    {
        const auto before = QGuiApplication::topLevelWindows();
        m_app->toggleDropDown();
        QQuickWindow *drop = nullptr;
        for (QWindow *w : QGuiApplication::topLevelWindows()) if (!before.contains(w) && qobject_cast<QQuickWindow *>(w)) drop = qobject_cast<QQuickWindow *>(w);
        QVERIFY(drop && QTest::qWaitForWindowExposed(drop));
        const QSize screen = drop->screen()->size();
        QCOMPARE(drop->width(), screen.width());
        QCOMPARE(drop->height(), screen.height() * 45 / 100);
        QTRY_VERIFY(drop->isActive());
        m_app->toggleDropDown();
        QVERIFY(!drop->isVisible());
        set("drop-down-edge", "right");
        set("drop-down-size", 30);
        m_app->toggleDropDown();
        QTRY_VERIFY(drop->isActive());
        QCOMPARE(drop->width(), screen.width() * 30 / 100);
        QCOMPARE(drop->x(), screen.width() - drop->width());
        m_win->requestActivate(); // it leaves when you do
        QTRY_VERIFY(!drop->isVisible());
        m_cfg->unset("drop-down-edge");
        m_cfg->unset("drop-down-size");
        drop->setProperty("closing", true);
        drop->show();
        drop->close();
        QTest::qWait(50);
    }
    // The titles are what Codex 0.179 really sent.
    void codexIsDoneSometimes()
    {
        QDir().mkpath(m_dir.filePath("bin2")); // a real program of that name
        QVERIFY(QFile::copy(AXEMCP, m_dir.filePath("bin2/codex"))); // it waits for input. Macs end copies of their own programs, and some end them signed anew as well
        js(QString("newTab('', '%1')").arg(m_dir.filePath("bin2/codex")));
        TerminalView *t = term();
        auto say = [&](const char *title) { QMetaObject::invokeMethod(t, "printForTest", Q_ARG(QByteArray, QByteArray("\x1b]0;") + title + "\x07.")); t->watchForTest(); return t->agent()["state"].toString(); };
        QTRY_VERIFY((print("."), t->process().section('/', -1) == "codex")); // looked up when it prints
        QCOMPARE(say("empty"), QString("idle"));
        QCOMPARE(say("⠋ empty"), QString("idle")); // only starting
        QCOMPARE(say("empty"), QString("idle"));
        QCOMPARE(say("⠹ Run the command: touch x.txt | empty"), QString("working"));
        QCOMPARE(t->agent()["task"].toString(), QString("Run the command: touch x.txt"));
        QCOMPARE(say("⠧ Create x.txt | empty"), QString("working"));
        QCOMPARE(say("[ ! ] Action Required | Create x.txt | empty"), QString("waiting"));
        QCOMPARE(say("[ . ] Action Required | Create x.txt | empty"), QString("waiting"));
        QCOMPARE(say("⠧ Create x.txt | empty"), QString("working"));
        QCOMPARE(say("Create x.txt | empty"), QString("done"));
        QCOMPARE(t->agent()["task"].toString(), QString("Create x.txt"));
        for (int i = 0; i < 30; ++i) { QMetaObject::invokeMethod(t, "printForTest", Q_ARG(QByteArray, "\x1b[H*")); t->watchForTest(); QTest::qWait(80); }
        QCOMPARE(t->agent()["state"].toString(), QString("done")); // its idle screen never stands still
        QCOMPARE(say("⠧ Create x.txt | empty"), QString("working"));
    }
    void tabsShowTheirStatus()
    {
        set("tab-position", "left");
        act("new_tab");
        act("goto_tab:1");
        TerminalView *other = qobject_cast<TerminalView *>(js("tabModel.get(1).page.current.term").value<QObject *>());
        auto stripe = [&](int i) -> QQuickItem * {
            QQuickItem *row = js(QString("strip.rowAt(%1)").arg(i)).value<QQuickItem *>();
            return row ? row->findChild<QQuickItem *>("status") : nullptr;
        };
        QTRY_VERIFY(stripe(1) && !stripe(1)->isVisible());
        const QList<QPair<QString, int>> all = {{"working", 4}, {"waiting", 3}, {"failed", 1}, {"done", 2}};
        for (const auto &[state, ink] : all) {
            other->agentStatus("codex", state, "x", "y");
            QTRY_VERIFY(stripe(1)->isVisible());
            QCOMPARE(stripe(1)->property("color").value<QColor>(), m_cfg->signal(ink));
            QCOMPARE(stripe(1)->opacity(), 1.0);
        }
        QSet<QRgb> seen; // four that differ, whatever the look
        for (const char *look : {"ibm-3278", "e-ink", "neon-cyan"}) {
            act(QString("look:") + look);
            seen.clear();
            for (int i : {1, 2, 3, 4}) { seen << m_cfg->signal(i).rgb(); QVERIFY(m_cfg->signal(i).hslSaturationF() > 0.15); }
            QCOMPARE(seen.size(), 4);
        }
        act("goto_tab:2"); // seen, so it steps back
        QTRY_COMPARE(stripe(1)->opacity(), 0.4);
        other->agentStatus("codex", "idle", "", "");
        QTRY_VERIFY(!stripe(1)->isVisible());
        set("tab-status-colors", false);
        other->agentStatus("codex", "waiting", "", "");
        QTest::qWait(30);
        QVERIFY(!stripe(1)->isVisible());
        m_cfg->unset("tab-status-colors");
    }
    void tabsInGroups()
    {
        for (int i = 0; i < 4; ++i) act("new_tab");
        auto order = [&] { QStringList l; for (const QVariant &v : js("outline().tabs.map(t => t.group || '-')").toList()) l << v.toString(); return l.join(' '); };
        act("goto_tab:1");
        act("group_tab:web");
        act("goto_tab:4");
        const QString id = term()->paneId();
        act("group_tab:web"); // comes to the other one
        QCOMPARE(order(), QString("web web - - -"));
        QCOMPARE(term()->paneId(), id);
        QCOMPARE(current(), 1);
        for (const char *edge : {"top", "left"}) {
            set("tab-position", edge);
            auto size = [&](int i) { auto *t = js(QString("strip.rowAt(%1)").arg(i)).value<QQuickItem *>(); return edge == QString("top") ? t->width() : t->height(); };
            for (int i : {0, 1, 3}) QTRY_VERIFY(js(QString("strip.rowAt(%1)").arg(i)).value<QQuickItem *>()); // rows are made when they are drawn
            QTRY_VERIFY(size(0) > size(3)); // a name gets its place just before the next picture
            const double plain = size(3), first = size(0);
            act("fold_group");
            QCOMPARE(order(), QString("web web - - -"));
            QCOMPARE(current(), 2); // out of what is hidden now
            QCOMPARE(size(1), 0.0);
            QVERIFY(size(0) > 0 && size(0) < first);
            act("goto_tab:2"); // going there opens it
            QCOMPARE(size(1), plain);
            QCOMPARE(js("folded.length").toInt(), 0);
        }
        js("moveTab(4, 1)"); // between the two
        QCOMPARE(order(), QString("web web web - -"));
        js("moveTab(1, 4)");
        QCOMPARE(order(), QString("web web - - -"));
        act("goto_tab:1");
        act("ungroup_tab");
        QCOMPARE(order(), QString("web - - - -"));
        QCOMPARE(js("page.save().group").toString(), QString(""));
    }
    void panesFloat()
    {
        act("float_pane"); // nothing to float over
        QCOMPARE(js("page.floats.length").toInt(), 0);
        act("split_right");
        type("up-here");
        QTRY_VERIFY(term()->screenText().contains("up-here"));
        const QString id = term()->paneId();
        const double wide = js("page.width").toDouble();
        act("float_pane");
        QCOMPARE(js("page.floats.length").toInt(), 1);
        QCOMPARE(term()->paneId(), id);
        QVERIFY(term()->screenText().contains("up-here"));
        QTRY_COMPARE(js("page.order(page.tree)[0].width").toDouble(), wide); // the other one has all the room
        QVERIFY(js("page.current.width").toDouble() < wide * 0.7);
        const double x = js("page.current.x").toDouble(), y = js("page.current.y").toDouble();
        const QPointF bar = js("page").value<QQuickItem *>()->mapToScene({x + 60, y - 10});
        drag(bar.toPoint(), bar.toPoint() + QPoint(-90, 30));
        QVERIFY(std::abs(js("page.current.x").toDouble() - (x - 90)) < 3 && std::abs(js("page.current.y").toDouble() - (y + 30)) < 3);
        act("toggle_floats");
        QVERIFY(term()->paneId() != id);
        act("toggle_floats");
        QCOMPARE(term()->paneId(), id);
        act("split_down"); // splits what is below
        QCOMPARE(panes(), 3);
        QCOMPARE(js("page.order(page.tree).length").toInt(), 2);
        const QVariant saved = js("JSON.stringify(page.save())");
        js("addPage().restore(JSON.parse('" + saved.toString() + "'))");
        QCOMPARE(js("tabModel.get(1).page.floats.length").toInt(), 1);
        QCOMPARE(js("tabModel.get(1).page.panes.length").toInt(), 3);
        js("page.focusPane(page.floats[0].pane)");
        act("float_pane"); // back among the others
        QCOMPARE(js("page.floats.length").toInt(), 0);
        QCOMPARE(js("page.order(page.tree).length").toInt(), 3);
        act("new_float");
        QCOMPARE(js("page.floats.length").toInt(), 1);
        act("close_pane");
        QCOMPARE(js("page.floats.length").toInt(), 0);
        QCOMPARE(panes(), 3);
    }
    void pythonScripts()
    {
        if (QStandardPaths::findExecutable("python3").isEmpty()) QSKIP("no python3");
        qputenv("XDG_RUNTIME_DIR", m_dir.path().toUtf8());
        m_app->listen();
        QVERIFY(!m_cfg->value("api").toBool()); // scripts of our own do not need it
        const QString out = m_dir.filePath("said");
        QDir().mkpath(m_dir.filePath("scripts"));
        script("scripts/try.py", "import axeterm, asyncio\nasync def main(app):\n"
            "    log = []\n"
            "    first = await app.pane()\n"
            "    second = await first.split()\n"
            "    log.append(second.id != first.id and len(await app.panes()) == 2)\n"
            "    await second.send('from python')\n"
            "    for _ in range(50):\n"
            "        if 'from python' in await second.text('screen'): break\n"
            "        await asyncio.sleep(.05)\n"
            "    else: log.append('no text')\n"
            "    w = await app.windows()\n"
            "    log.append([len(t.panes) for t in w[0].tabs])\n"
            "    await app.set('font-size', 17); log.append(await app.get('font-size'))\n"
            "    waiting = asyncio.ensure_future(second.wait_for('title'))\n"
            "    await asyncio.sleep(.2)\n"
            "    await first.set_badge('seen')\n"
            "    waiting.cancel()\n"
            "    try: await app.call('nonsense', pane=first.id)\n"
            "    except axeterm.Error as e: log.append(str(e))\n"
            "    await second.close()\n"
            "    open('" + out.toUtf8() + "', 'w').write(repr(log))\n"
            "axeterm.run(main)\n");
        auto *api = Api::instance();
        QCOMPARE(api->scripts(), QStringList{"try"});
        QSignalSpy said(api, &Api::said);
        act("script:try");
        QTRY_VERIFY2_WITH_TIMEOUT(QFileInfo(out).size() > 0, said.isEmpty() ? "nothing" : qPrintable(said.last()[0].toString()), 15000);
        QFile f(out);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(f.readAll()), QString("[True, [2], 17, 'unknown method nonsense']"));
        QCOMPARE(js("page.panes[0].term.givenBadge").toString(), QString("seen"));
        QTRY_COMPARE(panes(), 1);
        m_cfg->unset("font-size");
        // Without a cookie the door stays shut.
        QProcess p;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("PYTHONPATH", QFINDTESTDATA("../resources/python"));
        env.insert("AXETERM_SOCKET", App::ownSocket());
        env.insert("AXETERM_COOKIE", "made-up");
        env.insert("PYTHONDONTWRITEBYTECODE", "1");
        p.setProcessEnvironment(env);
        p.start("python3", {"-c", "import axeterm\nasync def main(app): await app.panes()\naxeterm.run(main)"});
        QTRY_VERIFY(p.state() == QProcess::NotRunning);
        QVERIFY(p.exitCode() != 0 && p.readAllStandardError().contains("not a cookie of mine"));
    }
    void wholeTabsMove()
    {
        act("split_right");
        act("new_tab");
        act("goto_tab:1");
        type("travels");
        QTRY_VERIFY(term()->screenText().contains("travels"));
        const QString id = term()->paneId();
        act("group_tab:trip");
        act("tab_to_new_window");
        QCOMPARE(tabs(), 1);
        QCOMPARE(m_app->windows().size(), 2);
        QQuickWindow *first = m_win;
        m_win = qobject_cast<QQuickWindow *>(m_app->windows().last().value<QObject *>());
        QVERIFY(m_win != first && QTest::qWaitForWindowExposed(m_win));
        QCOMPARE(panes(), 2);
        QCOMPARE(term()->paneId(), id);
        QCOMPARE(js("page.group").toString(), QString("trip"));
        QCOMPARE(js("tabModel.count").toInt(), 1);
        act("merge_windows"); // the other one comes here
        QTRY_COMPARE(m_app->windows().size(), 1);
        QCOMPARE(tabs(), 2);
        act("next_group");
        QCOMPARE(term()->paneId(), id);
        m_win->requestActivate();
        QTRY_VERIFY(term()->hasActiveFocus());
        type("!");
        QTRY_VERIFY(term()->screenText().contains("travels!"));
    }
    void comingForwardChangesNothing()
    {
        // Shown again, a maximized window was one no more, and a tiled one on Hyprland became one.
        const QString id = term()->paneId();
        m_win->showMaximized();
        QTRY_COMPARE(m_win->visibility(), QWindow::Maximized);
        const auto forward = {std::function<void()>([&] { Api::instance()->reveal(id); }), std::function<void()>([&] { m_app->remote("action agents"); key(Qt::Key_Escape); })};
        for (const auto &f : forward) {
            f();
            QTest::qWait(50);
            QCOMPARE(m_win->visibility(), QWindow::Maximized);
        }
        for (const auto &f : forward) { // but one that is out of sight comes back
            m_win->hide();
            f();
            QTRY_VERIFY(m_win->isVisible());
        }
        m_win->showNormal();
    }
    void tabsGoToOtherWindows()
    {
        act("tab_to_window");
        QTRY_COMPARE(js("toast.said").toString(), QString("There is no other window"));
        QQuickWindow *first = m_win;
        act("group_tab:there");
        m_app->newWindow();
        m_win = m_app->windows().last().value<QQuickWindow *>();
        QVERIFY(m_win != first && QTest::qWaitForWindowExposed(m_win));
        m_win->requestActivate();
        QTRY_VERIFY(term() && term()->hasActiveFocus());
        act("split_right");
        type("travels");
        QTRY_VERIFY(term()->screenText().contains("travels"));
        const QString id = term()->paneId();
        act("new_tab");
        const QString other = term()->paneId();
        act("goto_tab:1");
        act("tab_to_window");
        QTRY_COMPARE(js("palette.open").toBool(), true);
        QCOMPARE(js("palette.hits.map(h => h.hint).join()").toString(), QString("1 tab"));
        key(Qt::Key_Return);
        QQuickWindow *second = m_win;
        QCOMPARE(tabs(), 1);
        QCOMPARE(term()->paneId(), other);
        m_win = first;
        QCOMPARE(tabs(), 2);
        QCOMPARE(panes(), 2);
        QCOMPARE(term()->paneId(), id);
        QTRY_VERIFY(term()->hasActiveFocus());
        type("!");
        QTRY_VERIFY(term()->screenText().contains("travels!"));
        // With its last tab a window goes
        m_win = second;
        const auto before = m_app->windows().size();
        act("tab_to_window:" + id);
        QTRY_COMPARE(m_app->windows().size(), before - 1);
        m_win = first;
        QCOMPARE(tabs(), 3);
        QCOMPARE(term()->paneId(), other);
        act("tab_to_window:nowhere");
        QTRY_COMPARE(js("toast.said").toString(), QString("There is no other window"));
    }
    void aRestingMouseHoldsNoBar_data()
    {
        QTest::addColumn<QString>("edge");
        QTest::newRow("left") << "left";
        QTest::newRow("right") << "right";
    }
    void aRestingMouseHoldsNoBar()
    {
        QFETCH(QString, edge);
        set("tab-position", edge);
        const auto moveMouse = [&](QPoint p) { this->moveMouse(edge == "left" ? p : QPoint(m_win->width() - p.x(), p.y())); };
        moveMouse({500, 300});
        QTRY_COMPARE(strip()->width(), 46.0);
        moveMouse({120, 300}); // over the text, where the bar opens to
        QTest::qWait(300);
        QCOMPARE(strip()->width(), 46.0);
        act("rename_tab");
        QTRY_COMPARE(strip()->width(), 220.0);
        QTest::qWait(100);
        type("work");
        key(Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(strip()->width(), 46.0, 1500);
        QTest::qWait(300);
        QCOMPARE(strip()->width(), 46.0);
        act("rename_tab");
        QTRY_COMPARE(strip()->width(), 220.0);
        moveMouse({130, 320}); // one that moves has come for it
        moveMouse({135, 330});
        key(Qt::Key_Escape);
        QTest::qWait(500);
        QCOMPARE(strip()->width(), 220.0);
        moveMouse({500, 300});
        QTRY_COMPARE(strip()->width(), 46.0);
        moveMouse({20, 300});
        QTRY_COMPARE(strip()->width(), 220.0);
        moveMouse({500, 300});
        QTRY_COMPARE(strip()->width(), 46.0);
    }
    void theDotMeansNewOutput()
    {
        const auto dot = [&](int i) { return js(QString("tabModel.get(%1).page.attention").arg(i)).toBool(); };
        // Draws again at every new size, as shells do with their prompt
        set("command", script("drawer.sh", "#!/bin/sh\ntrap 'echo again' WINCH\necho ready\nwhile :; do sleep 0.05; done\n"));
        act("new_tab");
        TerminalView *hidden = term();
        QTRY_VERIFY(hidden->screenText().contains("ready"));
        QTest::qWait(1100);
        act("new_tab");
        QTest::qWait(300);
        QVERIFY(!dot(1)); // left, and nothing else
        set("cursor-style", "bar"); // drawn anew, by us
        QTest::qWait(200);
        QVERIFY(!dot(1));
        m_win->resize(900, 560);
        QTRY_VERIFY(hidden->screenText().contains("again"));
        QTest::qWait(200);
        QVERIFY(!dot(1));
        QTest::qWait(1300);
        const auto news = [&] { if (!dot(1)) QMetaObject::invokeMethod(hidden, "printForTest", Q_ARG(QByteArray, "news\r\n")); return dot(1); };
        QTRY_VERIFY(news()); // more than once: the new size may have come late, on a slow computer
        QTest::qWait(300);
        act("goto_tab:2");
        QVERIFY(!dot(1));
        act("goto_tab:3");
        QTest::qWait(300);
        QVERIFY(!dot(1));
        set("command", "cat");
        m_cfg->unset("cursor-style");
    }
    void draggedTabsStayUnderTheMouse()
    {
        // While they glide to their places there are gaps, and names of groups among them. A tab is where the mouse is all the same.
        set("tab-position", "left");
        set("tab-expand", "always");
        for (int i = 0; i < 6; ++i) act("new_tab");
        js("[1, 2, 3].forEach(i => tabModel.get(i).page.group = 'work'); ++groupStamp");
        QTest::qWait(400);
        const auto middle = [&](int i) { return js(QString("(() => { const t = strip.rowAt(%1).body; const p = t.mapToItem(null, 60, t.height / 2); return Qt.point(p.x, p.y) })()").arg(i)).toPoint(); };
        const QPoint from = middle(1), to = middle(4);
        js("tabModel.get(1).page.customTitle = 'mine'");
        const auto at = [&] { for (int i = 0; i < tabs(); ++i) if (js(QString("tabModel.get(%1).page.customTitle").arg(i)).toString() == "mine") return i; return -1; };
        QList<int> way;
        const auto drag = [&](QPoint a, QPoint b, int step, int wait) {
            QTest::mouseMove(m_win, a);
            QTest::mousePress(m_win, Qt::LeftButton, {}, a);
            way = {at()};
            for (int k = 1, n = qAbs(b.y() - a.y()) / step; k <= n + 1; ++k) {
                QTest::mouseMove(m_win, k > n ? b : a + (b - a) * k / n);
                QTest::qWait(wait);
                if (way.last() != at()) way << at();
            }
            QTest::mouseRelease(m_win, Qt::LeftButton, {}, b);
            QTest::qWait(400);
        };
        // Right behind the one that still glides, where nobody is for the moment
        const int row = middle(3).y() - middle(2).y();
        QTest::mouseMove(m_win, from);
        QTest::mousePress(m_win, Qt::LeftButton, {}, from);
        QTest::mouseMove(m_win, middle(2) - QPoint(0, row / 2 - 3));
        QCOMPARE(at(), 2);
        QTest::qWait(30);
        QTest::mouseMove(m_win, middle(3) - QPoint(0, row / 2 + 3));
        QCOMPARE(at(), 2);
        QTest::mouseMove(m_win, from);
        QTest::mouseRelease(m_win, Qt::LeftButton, {}, from);
        QTest::qWait(400);
        QCOMPARE(at(), 1);
        drag(from, to, 9, 8);
        QCOMPARE(way, (QList<int>{1, 2, 3, 4}));
        drag(middle(4), middle(1), 9, 8);
        QCOMPARE(way, (QList<int>{4, 3, 2, 1}));
        // One with an agent is higher than the others. Not back and forth over its edge
        QMetaObject::invokeMethod(js("tabModel.get(2).page.current.term").value<QObject *>(), "printForTest", Q_ARG(QByteArray, "\x1b]7501;state=working:app=deploy:progress=40\x07"));
        QTRY_VERIFY(js("strip.rowAt(2).height").toInt() > js("strip.rowAt(4).height").toInt());
        QTest::qWait(400);
        drag(middle(1), middle(3), 3, 15);
        QCOMPARE(way, (QList<int>{1, 2, 3}));
        drag(middle(3), middle(1), 3, 15);
        QCOMPARE(way, (QList<int>{3, 2, 1}));
        m_cfg->unset("tab-expand");
    }
    void renamingIsLeftAlone()
    {
        print("\x1b]0;before\x07");
        QTRY_COMPARE(js("page.title").toString(), QString("before"));
        act("rename_tab");
        QTRY_COMPARE(js("activeFocusItem.selectedText").toString(), QString("before"));
        print("\x1b]0;busy 1\x07"); // before the first letter, and between two
        QTest::qWait(50);
        type("my");
        print("\x1b]0;busy 2\x07");
        QTest::qWait(50);
        type("tab");
        key(Qt::Key_Return);
        QCOMPARE(js("page.title").toString(), QString("mytab"));
        js("page.customTitle = ''");
        act("rename_tab"); // and away again without a change
        QTRY_COMPARE(js("activeFocusItem.selectedText").toString(), QString("busy 2"));
        js("page.current.forceActiveFocus()");
        print("\x1b]0;busy 3\x07");
        QTRY_COMPARE(js("page.title").toString(), QString("busy 3"));
        act("rename_tab");
        type("kept"); // what was typed counts
        js("page.current.forceActiveFocus()");
        QCOMPARE(js("page.title").toString(), QString("kept"));
    }
    void movedTabsStayAsTheyAre()
    {
        QQuickWindow *first = m_win;
        const auto other = [&] { return qobject_cast<QQuickWindow *>(m_app->windows().last().value<QObject *>()); };
        const char *looks = "[page.zoomed === page.current && page.zoomed !== null, page.floats.length, page.floatsShown, page.broadcast].join()";
        act("new_tab");
        act("split_right"); act("new_float"); act("toggle_floats"); act("goto_pane:2"); act("toggle_broadcast"); act("toggle_zoom");
        const QString was = js(looks).toString();
        QCOMPARE(was, QString("true,1,false,true"));
        act("tab_to_new_window");
        QTRY_COMPARE(m_app->windows().size(), 2);
        m_win = other();
        QCOMPARE(js(looks).toString(), was);
        // Next to it, there: a folded group, a hidden tab, and one that was closed
        act("new_tab"); act("group_tab:g"); act("new_tab"); js("page.customTitle = 'under'"); act("bury_tab");
        set("undo-timeout", 0);
        act("new_tab"); js("page.customTitle = 'gone'"); act("close_tab");
        QTRY_COMPARE(js("closed.length").toInt(), 1);
        m_cfg->unset("undo-timeout");
        act("new_tab"); js("page.customTitle = 'just now'"); act("close_tab"); // it still runs
        QCOMPARE(js("parted.length").toInt(), 1);
        act("goto_tab:1"); act("fold_group:g");
        QCOMPARE(js("folded.join()").toString(), QString("g"));
        const QString theirs = term()->paneId();
        m_win = first;
        const QString here = term()->paneId();
        act("merge_windows");
        QTRY_COMPARE(m_app->windows().size(), 1);
        QCOMPARE(tabs(), 3);
        QCOMPARE(term()->paneId(), here); // what one looks at stays in front
        js("selectTab(inBar().findIndex(p => p.panes.some(q => q.term.paneId === '" + theirs + "')))");
        QCOMPARE(js("buried.map(p => p.title).join()").toString(), QString("under"));
        QCOMPARE(js("folded.join()").toString(), QString("g"));
        QCOMPARE(js("closed.map(p => p.title).join()").toString(), QString("gone,just now"));
        QCOMPARE(js(looks).toString(), was);
        // Saved and brought back as well
        QCOMPARE(js("page.save(true).floatsHidden").toBool(), true);
        act("duplicate_tab");
        QCOMPARE(js("page.floats.length + ' ' + page.floatsShown").toString(), QString("1 false"));
        js("unbury(buried[0])");
        QCOMPARE(js("page.title").toString(), QString("under"));
    }
    void chosenPanesHear()
    {
        act("toggle_hears");
        act("split_right");
        act("toggle_hears");
        act("split_right"); // does not
        act("previous_pane");
        QTRY_VERIFY(term()->hasActiveFocus());
        type("psst");
        QTRY_COMPARE(js("page.panes.filter(p => p.term.screenText().includes('psst')).length").toInt(), 2);
        QVERIFY(!js("page.panes[2].term.screenText().includes('psst')").toBool());
    }
    void recordingsPlay()
    {
        type("early");
        QTRY_VERIFY(term()->frames() > 0);
        QTest::qWait(400);
        const int then = term()->frames();
        type("-late");
        QTRY_VERIFY(term()->frames() > then);
        const QString file = term()->saveRecording(m_dir.filePath("try.cast"));
        QVERIFY(!file.isEmpty());
        act("clear_replay");
        QCOMPARE(term()->frames(), 0);
        act("play_recording:" + file);
        QVERIFY(js("replay.open").toBool());
        js("replay.go(replay.count - 1)");
        QVERIFY(js("replay.view.screenText()").toString().contains("early-late"));
        js("replay.go(" + QString::number(then - 1) + ")");
        const QString shown = js("replay.view.screenText()").toString();
        QVERIFY2(shown.contains("early") && !shown.contains("-late"), qPrintable(shown));
        key(Qt::Key_Escape);
        QVERIFY(!js("replay.open").toBool());
        QVERIFY(m_app->readRecording(m_dir.filePath("config")).isEmpty());
    }
    void smallHelpers()
    {
        auto on = [&](const char *name) { for (const QVariant &v : term()->modes()) if (v.toMap()["name"] == name) return v.toMap()["on"].toBool(); return false; };
        QVERIFY(!on("Bracketed paste") && on("Cursor visible"));
        term()->setMode("Bracketed paste", true);
        QVERIFY(on("Bracketed paste"));
        term()->setMode("Bracketed paste", false);
        term()->setMode("Alternate screen", true);
        QVERIFY(on("Alternate screen"));
        term()->setMode("Alternate screen", false);

        print("{\"a\":[1,2]}\r\n");
        term()->selectAll();
        QCOMPARE(term()->pretty("json"), QString("{\n    \"a\": [\n        1,\n        2\n    ]\n}"));
        QVERIFY(term()->pretty("decoded").isEmpty());
        act("show_as:json");
        QVERIFY(js("composer.open").toBool());
        js("composer.hide()");

        const QByteArray path = qgetenv("PATH");
        script("bin/lp", "#!/bin/sh\ncat > " + m_dir.filePath("paper").toUtf8() + "\n");
        qputenv("PATH", m_dir.path().toUtf8() + "/bin:" + path);
        act("print:selection");
        QTRY_VERIFY(QFileInfo(m_dir.filePath("paper")).size() > 5);
        qputenv("PATH", path);

        for (int i = 0; i < 100; ++i) print("more\r\n");
        QVERIFY(term()->showSelection());
        QTRY_VERIFY(term()->visibleRows().contains("{\"a\":[1,2]}"));
        act("find_cursor");
        QTRY_VERIFY(!term()->visibleRows().contains("{\"a\":[1,2]}"));
        term()->clearSelection();
        QVERIFY(!term()->showSelection());

        m_cfg->flush();
        QFile f(m_cfg->path());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray before = f.readAll();
        f.close();
        QVERIFY(!m_cfg->addLine("trigger", "nonsense").isEmpty());
        QVERIFY(m_cfg->errors().isEmpty() && m_cfg->triggers().isEmpty());
        QCOMPARE(m_cfg->addLine("trigger", "title:\"got \\1\" ^go (.*)$"), QString());
        QCOMPARE(m_cfg->triggers().size(), 1);
        act("toggle_triggers");
        QVERIFY(m_cfg->triggers().isEmpty());
        act("toggle_triggers");
        QCOMPARE(m_cfg->triggers().size(), 1);
        m_cfg->flush();
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(before);
        f.close();
        m_cfg->reload();
        const QString made = m_app->newScript("My Try!");
        QCOMPARE(QFileInfo(made).fileName(), QString("my-try-.py"));
        QVERIFY(QFileInfo(made).size() > 50);
        QFile::remove(made);
    }
    void commandStaysInSight()
    {
        QVERIFY(term()->stickyCommand().isEmpty());
        print("\x1b]133;A\x07$ \x1b]133;B\x07seq 200\r\n\x1b]133;C\x07");
        for (int i = 0; i < 200; ++i) print(QByteArray::number(i) + "\r\n");
        print("\x1b]133;D;0\x07\x1b]133;A\x07$ \x1b]133;B\x07");
        term()->scrollPages(-1);
        QTRY_COMPARE(term()->stickyCommand(), QString("seq 200"));
        term()->showSticky();
        QTRY_VERIFY(term()->visibleRows().value(0).contains("seq 200"));
        QTRY_VERIFY(term()->stickyCommand().isEmpty()); // it is there itself
        term()->scrollLines(20);
        QTRY_COMPARE(term()->stickyCommand(), QString("seq 200"));
        set("sticky-command", false);
        term()->scrollLines(3);
        QTRY_VERIFY(term()->stickyCommand().isEmpty());
        m_cfg->unset("sticky-command");
    }
    void doubleClickKnowsMore()
    {
        print("go https://a.example/x?y=1, mail me@some.host or ~/dir/file.txt:12 \"two words\" ID-77/8\r\n");
        const QString row = term()->visibleRows().value(0);
        auto at = [&](const char *what) { return term()->smartSelect(int(row.indexOf(what)) + 1, 0) ? term()->selectedText() : QString("nothing"); };
        QTRY_VERIFY(!term()->visibleRows().value(0).isEmpty());
        QCOMPARE(at("a.example"), QString("https://a.example/x?y=1"));
        QCOMPARE(at("some.host"), QString("me@some.host"));
        QCOMPARE(at("file.txt"), QString("~/dir/file.txt:12"));
        QCOMPARE(at("words"), QString("two words"));
        QCOMPARE(at("go "), QString("nothing"));
        m_cfg->flush();
        QFile f(m_cfg->path());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray before = f.readAll();
        f.close();
        QCOMPARE(m_cfg->addLine("smart-select", "ID-\\d+"), QString());
        QVERIFY(!m_cfg->addLine("smart-select", "(").isEmpty());
        QCOMPARE(at("ID-77"), QString("ID-77"));
        QCOMPARE(m_cfg->addLine("palette-entry", "Say hello=text:hello"), QString());
        act("command_palette");
        type("Say hello");
        QCOMPARE(offered().value(0), QString("Say hello"));
        js("palette.hide()");
        m_cfg->flush();
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(before);
        f.close();
        m_cfg->reload();
    }
    void logsInOtherFormats()
    {
        const QString dir = m_dir.filePath("logs");
        auto last = [&] { QFile f(QDir(dir).entryInfoList(QDir::Files, QDir::Time).value(0).filePath()); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        set("log-directory", dir);
        set("log-format", "plain");
        act("new_tab");
        print("\x1b[31mred\x1b[0m\r\nold\rnew\r\n");
        QCOMPARE(last(), QByteArray("red\nnew\n"));
        QDir(dir).removeRecursively();
        set("log-format", "asciinema");
        act("new_tab");
        print("caf\xc3");
        print("\xa9");
        QVERIFY2(last().contains("\"version\":2") && last().contains("\"caf\"") && last().contains("\"\xc3\xa9\""), last().constData());
        m_cfg->unset("log-directory");
        m_cfg->unset("log-format");
        QDir(dir).removeRecursively();
        set("archive-directory", dir);
        print("\r\nkeep me\r\n");
        js("shut(page)");
        QTRY_VERIFY(last().contains("keep me"));
        m_cfg->unset("archive-directory");
    }
    void historyAndSmallThings()
    {
        set("save-history", true);
        QGuiApplication::clipboard()->clear();
        print("take\r\n");
        set("clipboard-codepoint-map", "U+0061=U+0062, U+006B=[k]");
        term()->selectAll();
        term()->copy();
        QTRY_COMPARE(QGuiApplication::clipboard()->text().trimmed(), QString("tb[k]e"));
        QVERIFY(m_app->history("clips").value(0).contains("tb[k]e"));
        QCOMPARE(QFile::permissions(m_dir.filePath("axeterm/clips.json")) & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
        m_cfg->unset("clipboard-codepoint-map");
        m_cfg->unset("save-history");
        term()->clearSelection();

        set("pane-titles", true);
        const double alone = term()->height();
        act("split_right");
        QTRY_COMPARE(term()->height(), alone - 20);
        QCOMPARE(term()->y(), 20.0);
        const QString second = term()->paneId();
        act("goto_pane:1");
        QVERIFY(term()->paneId() != second);
        act("goto_pane:2");
        QCOMPARE(term()->paneId(), second);
        m_cfg->unset("pane-titles");

        act("new_tab");
        act("new_tab");
        act("goto_tab:1");
        act("last_used_tab");
        QCOMPARE(current(), 2);
        act("last_used_tab");
        QCOMPARE(current(), 0);

        QDir().mkpath(m_dir.filePath("pics"));
        for (const char *n : {"b.png", "a.jpg", "no.txt"}) script(QString("pics/") + n, "x");
        QCOMPARE(m_app->pictures(m_dir.filePath("pics")).size(), 2);
        QCOMPARE(m_app->pictures("/one.png"), QStringList{"/one.png"});
        set("after-exit", "restart");
        js("newTab('', 'sh -c \"echo round; sleep 1.7\"')");
        const int n = tabs();
        QTRY_VERIFY(term()->screenText().count("round") >= 2);
        QCOMPARE(tabs(), n);
        m_cfg->unset("after-exit");
    }
    void savedWindowsTypeForYou()
    {
        QFile f(m_dir.filePath("again.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(R"({"windows":[{"current":1,"tabs":[{"title":"","tree":{"cwd":"/usr"}},{"title":"chat","tree":{"across":true,"ratio":0.5,"a":{"cwd":"/usr/share","type":"typed for you"},"b":{"cwd":"/"}}}]}]})");
        f.close();
        const auto before = m_app->windows().size();
        QVERIFY(!m_app->restoreArrangement(m_dir.filePath("missing.json")));
        QVERIFY(m_app->restoreArrangement(f.fileName()));
        QCOMPARE(m_app->windows().size(), before + 1);
        m_win->setProperty("closing", true);
        m_win->close();
        m_win = qobject_cast<QQuickWindow *>(m_app->windows().last().value<QObject *>());
        QCOMPARE(tabs(), 2);
        QCOMPARE(current(), 1);
        QCOMPARE(js("page.title").toString(), QString("chat"));
        QTRY_VERIFY(js("page.panes[0].term.screenText()").toString().contains("typed for you"));
        QTRY_COMPARE(js("page.panes[0].term.currentDirectory()").toString(), QString("/usr/share"));
        QVERIFY(!js("page.save().tree.a.id").toString().isEmpty());
    }
    void oneThingAtATime()
    {
        act("command_palette");
        type("sett");
        act("settings");
        QTRY_COMPARE(js("palette.open").toBool(), false);
        QCOMPARE(js("settings.open").toBool(), true);
        key(Qt::Key_Escape);
        QCOMPARE(js("settings.open").toBool(), false);
        QVERIFY(term()->hasActiveFocus());
        act("command_palette");
        QTest::qWait(30);
        QCOMPARE(js("palette.open").toBool(), true);
        // The word as it is typed comes before letters that are only in order
        auto first = [&](const char *q) { js(QString("palette.hits = palette.all().map(e => ({ e: e, s: palette.score(e.title, '%1') })).filter(e => e.s >= 0).sort((a, b) => b.s - a.s).map(e => e.e)").arg(q)); return js("palette.hits[0].title").toString(); };
        for (const char *q : {"tab", "zoom", "read-only", "notes"}) QVERIFY2(first(q).contains(q, Qt::CaseInsensitive), qPrintable(first(q)));
        key(Qt::Key_Escape);
        set("status-bar", true);
        act("toggle_toolbelt");
        QTRY_COMPARE(js("status.width").toDouble(), double(m_win->width()));
        act("toggle_toolbelt");
        m_cfg->unset("status-bar");
    }
    void toolbeltHelps()
    {
        ghosttyFolder("/usr/lib");
        QTRY_COMPARE(m_app->folders().value(0), QString("/usr/lib"));
        const double wide = js("page.width").toDouble();
        act("toggle_toolbelt");
        QTRY_COMPARE(js("page.width").toDouble(), wide - 240);
        auto entries = [&](const char *name) { QStringList l; for (const QVariant &v : js(QString("belt.entries('%1').map(e => e.text)").arg(name)).toList()) l << v.toString(); return l; };
        QCOMPARE(entries("folders").value(0), QString("/usr/lib"));
        js(QString("newTab('', '%1')").arg(script("busy", "#!/bin/sh\nsleep 4321\necho was-ended\nsleep 30\n")));
        QTRY_VERIFY(entries("jobs").contains("sleep 4321"));
        term()->endJob(1); // not one of its own
        const int pid = js("belt.jobs.find(j => j.name === 'sleep 4321').pid").toInt();
        QVERIFY(pid > 1);
        term()->endJob(pid);
        QTRY_VERIFY(term()->screenText().contains("was-ended"));
        // Typed into the sheet, letter by letter, and another window's lines join it
        QFile::remove(QFileInfo(App::sessionFile()).absolutePath() + "/notes.txt");
        QQuickItem *sheet = nullptr;
        QList<QQuickItem *> look{m_win->contentItem()};
        while (!sheet && !look.isEmpty()) { auto *i = look.takeFirst(); if (i->objectName() == "notes") sheet = i; look += i->childItems(); }
        QVERIFY(sheet);
        sheet->setProperty("text", "");
        sheet->forceActiveFocus();
        for (const char c : {'n', 'o', 't', 'e'}) QTest::keyClick(m_win, c);
        QCOMPARE(sheet->property("text").toString(), QString("note"));
        QCOMPARE(m_app->notes(), QString("note"));
        { QFile f(QFileInfo(App::sessionFile()).absolutePath() + "/notes.txt"); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("theirs"); }
        QTRY_COMPARE(sheet->property("text").toString(), QString("note\ntheirs"));
        QCOMPARE(sheet->property("cursorPosition").toInt(), 4);
        m_app->setNotes("remember");
        QCOMPARE(m_app->notes(), QString("remember"));
        act("toggle_toolbelt");
        QTRY_COMPARE(js("page.width").toDouble(), wide);
        QTRY_VERIFY(term()->hasActiveFocus());
    }
    void foldersAreRemembered()
    {
        ghosttyFolder("/usr/share");
        ghosttyFolder("/usr/lib");
        QTRY_COMPARE(m_app->folders().value(0), QString("/usr/lib"));
        QCOMPARE(m_app->folders().value(1), QString("/usr/share"));
        act("open_quickly");
        type("usr/share");
        QTRY_COMPARE(offered().value(0), QString("/usr/share"));
        js("palette.run(0)");
        QTRY_COMPARE(tabs(), 2);
        QTRY_COMPARE(term()->currentDirectory(), QString("/usr/share"));
    }
    void typingAfterClickingTabs()
    {
        act("new_tab");
        QTest::mouseClick(m_win, Qt::LeftButton, {}, {60, 17});
        QCOMPARE(current(), 0);
        type("hello");
        QTRY_VERIFY(term()->screenText().contains("hello"));
    }

    void broadcastTypesEverywhere()
    {
        act("split_right");
        act("toggle_broadcast");
        type("both");
        TerminalView *a = term();
        act("next_pane");
        QVERIFY(a != term());
        QTRY_VERIFY(a->screenText().contains("both") && term()->screenText().contains("both"));
        QVERIFY(!a->screenText().contains("bbooth")); // and only once each
    }

    void tabsComeBack()
    {
        act("split_right");
        act("tab_color:#ff8800");
        act("duplicate_tab");
        QCOMPARE(tabs(), 2);
        QCOMPARE(panes(), 2);
        QCOMPARE(js("page.tint").toString(), QString("#ff8800"));
        act("close_tab");
        QTRY_COMPARE(tabs(), 1);
        act("reopen_tab");
        QCOMPARE(tabs(), 2);
        QCOMPARE(panes(), 2);
        QCOMPARE(js("page.tint").toString(), QString("#ff8800"));
        act("new_tab");
        act("goto_tab:1");
        act("move_tab_right");
        QCOMPARE(current(), 1);
        act("close_tabs_after");
        QTRY_COMPARE(tabs(), 2);
        act("close_other_tabs");
        QTRY_COMPARE(tabs(), 1);
        QTRY_VERIFY(term()->hasActiveFocus());
    }
    void closedTabsStayAliveForAWhile()
    {
        act("new_tab");
        type("precious");
        QTRY_VERIFY(term()->screenText().contains("precious"));
        TerminalView *was = term();
        act("close_tab");
        QCOMPARE(tabs(), 1);
        QVERIFY(term() != was);
        act("reopen_tab");
        QCOMPARE(tabs(), 2);
        QCOMPARE(term(), was); // the very same shell
        QVERIFY(term()->screenText().contains("precious"));
        type("again");
        QTRY_VERIFY(term()->screenText().contains("again"));
        set("undo-timeout", 1);
        QPointer<TerminalView> gone(was);
        act("close_tab");
        QTRY_VERIFY_WITH_TIMEOUT(gone.isNull(), 3000);
        set("undo-timeout", 5);
    }
    void severalTabsAndPins()
    {
        for (int i = 0; i < 4; ++i) act("new_tab");
        for (int i = 0; i < 5; ++i) js(QString("tabModel.get(%1).page.customTitle = 't%1'").arg(i));
        auto order = [&] { return js("outline().tabs.map(t => t.title).join(' ')").toString(); };
        act("goto_tab:4");
        act("pin_tab");
        QCOMPARE(order(), QString("t3 t0 t1 t2 t4"));
        QCOMPARE(current(), 0);
        for (int i : {0, 1}) QTRY_VERIFY(js(QString("strip.rowAt(%1)").arg(i)).value<QQuickItem *>());
        QTRY_COMPARE(js("strip.rowAt(0).width").toDouble(), 48.0);
        js("moveTab(0, 3)"); // it stays at the beginning, and others behind it
        QCOMPARE(order(), QString("t3 t0 t1 t2 t4"));
        js("moveTab(4, 0)");
        QCOMPARE(order(), QString("t3 t4 t0 t1 t2"));
        QTest::qWait(250); // they glide to their places
        QTest::mouseClick(m_win, Qt::MiddleButton, {}, {30, 17}); // not by accident
        QCOMPARE(tabs(), 5);

        // t0 is in front, t2 is added with Ctrl, and both move together
        act("goto_tab:3");
        QTest::qWait(250);
        const QPoint last = js("strip.rowAt(4)").value<QQuickItem *>()->mapToScene({40, 17}).toPoint();
        QTest::mouseClick(m_win, Qt::LeftButton, Qt::ControlModifier, last); // Cmd on a Mac
        QCOMPARE(js("chosenPages().map(p => p.customTitle).join(' ')").toString(), QString("t0 t2"));
        QCOMPARE(current(), 2);
        js("moveTab(2, 1)");
        js("gather(chosenPages()[0])");
        QCOMPARE(order(), QString("t3 t0 t2 t4 t1"));
        act("group_chosen_tabs:pair");
        QCOMPARE(js("chosenPages().length").toInt(), 0);
        QCOMPARE(js("outline().tabs.map(t => t.group || '-').join(' ')").toString(), QString("- pair pair - -"));
        js("chooseTab(4, true)"); // from the one in front to the last
        QCOMPARE(js("chosenPages().length").toInt(), 5 - current());
        js("chooseNone()");
        js("tabModel.get(3).page.chosen = true; tabModel.get(4).page.chosen = true; selectTab(3)");
        act("tab_to_new_window");
        QCOMPARE(order(), QString("t3 t0 t2"));
        auto *other = m_app->windows().last().value<QQuickWindow *>();
        QCOMPARE(other->property("tabModel").value<QObject *>()->property("count").toInt(), 2);
        act("merge_windows");
        QCOMPARE(tabs(), 5);
        act("choose_tabs");
        js("tabModel.get(0).page.chosen = false"); // all of them would be the window, too
        act("close_chosen_tabs");
        QTRY_COMPARE(tabs(), 1);
    }
    void changesAreCounted()
    {
        if (QStandardPaths::findExecutable("git").isEmpty()) QSKIP("git is not installed");
        const QString repo = m_dir.filePath("repo");
        QDir().mkpath(repo);
        auto git = [&](QStringList a) { QProcess p; p.start("git", QStringList{"-C", repo, "-c", "user.name=t", "-c", "user.email=t@t"} + a); p.waitForFinished(5000); return p.exitCode(); };
        auto put = [&](const QString &name, const QByteArray &t) { QFile f(repo + '/' + name); if (f.open(QIODevice::WriteOnly)) f.write(t); };
        QCOMPARE(git({"init", "-q", "-b", "main"}), 0);
        put("a", "1\n2\n3\n");
        git({"add", "."});
        QCOMPARE(git({"commit", "-qm", "x"}), 0);
        put("a", "1\n3\n4\n5\n");
        put("new", "x");
        QVERIFY(m_app->changes(repo).isEmpty()); // not known yet, and nobody waits for it
        QTRY_COMPARE(m_app->changes(repo)["files"].toInt(), 2);
        const QVariantMap c = m_app->changes(repo);
        QCOMPARE(c["added"].toInt(), 2);
        QCOMPARE(c["removed"].toInt(), 1);
        QCOMPARE(c["branch"].toString(), QString("main"));
        QVERIFY(m_app->changes(m_dir.filePath("nowhere")).isEmpty());

        js("newTab('" + repo + "', '')");
        term()->agentHook("claude", {{"hook_event_name", "UserPromptSubmit"}, {"prompt", "Change things"}});
        act("agents");
        QTRY_COMPARE(js("agentList.changed(agentList.list[0].path)").toString(), QString("±2  +2  −1"));
        key(Qt::Key_D);
        QCOMPARE(tabs(), 3);
        QTRY_VERIFY(term()->screenText().contains("a | 3 ++-"));
        for (int i = 0; i < 20 && tabs() == 3; ++i) { type("q"); QTest::qWait(200); } // the pager drops what comes before it is ready
        QTRY_COMPARE(tabs(), 2);
        // One that was unpacked from an archive could bring this along
        const QString trap = m_dir.filePath("trap");
        const QString prog = script("trapped", "#!/bin/sh\ntouch " + trap.toUtf8() + "\ncat 2>/dev/null\n");
        for (const char *k : {"diff.external", "core.pager", "pager.diff", "core.fsmonitor", "diff.x.textconv", "diff.x.command"}) QCOMPARE(git({"config", k, prog}), 0);
        put(".gitattributes", "a diff=x\n");
        act("show_changes:" + repo);
        QTRY_VERIFY(term()->screenText().contains("a | 3 ++-"));
        QVERIFY(!QFile::exists(trap));
        for (const char *k : {"diff.external", "core.pager", "pager.diff", "core.fsmonitor", "diff.x.textconv", "diff.x.command"}) git({"config", "--unset", k});
        QFile::remove(repo + "/.gitattributes");
        type("q");
        QTRY_COMPARE(tabs(), 2);
        set("status-bar", true);
        set("status-bar-items", "git changes cpu network clock:HH_mm nothing-else");
        QTRY_VERIFY(js("status.changed.files").toInt() == 2);
        QCOMPARE(js("status.value('changes')").toString(), QString("±2 +2 −1"));
        QVERIFY(js("status.value('clock:HH_mm')").toString().contains(' '));
#ifdef Q_OS_LINUX
        QTRY_VERIFY(js("status.value('cpu')").toString().startsWith("cpu "));
        QVERIFY(js("status.value('network')").toString().contains("B"));
#endif
        act("split_right");
        const int rows = term()->gridSize().height();
        set("status-bar-panes", true);
        QCOMPARE(js("status.visible").toBool(), false);
        QCOMPARE(js("page.current.foot").toInt(), 24);
        QTRY_VERIFY(std::abs(term()->gridSize().height() - rows) <= 1); // where the common one was
        for (const char *k : {"status-bar", "status-bar-items", "status-bar-panes"}) m_cfg->unset(k);
    }
    void severalRuns()
    {
        for (int i = 1; i <= 3; ++i) {
            const QByteArray n = QByteArray::number(i);
            print("\x1b]133;A\x07$ \x1b]133;B\x07" "do " + n + "\r\n\x1b]133;C\x07" + (i == 2 ? QByteArray() : "out " + n + "\r\n") + "\x1b]133;D;0\x07");
        }
        print("\x1b]133;A\x07$ \x1b]133;B\x07");
        QCOMPARE(term()->runs(false).size(), 3);
        QCOMPARE(term()->runs(false)[1].toMap()["output"].toString(), QString()); // not that of the third
        act("copy_runs");
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("$ do 1\nout 1\n$ do 2\n\n$ do 3\nout 3"));
        // The selection is in the output of the first and the line of the second
        const QPointF from = term()->mapToScene({30, js("term.cellSize.height").toDouble() * 1.5 + 14}), to = from + QPointF(40, js("term.cellSize.height").toDouble());
        drag(from.toPoint(), to.toPoint());
        QVERIFY(term()->hasSelection());
        QCOMPARE(term()->runs(true).size(), 2);
    }
    void smallThingsOfTheThirdKind()
    {
        // Around the splits
        act("split_right");
        TerminalView *right = term();
        act("focus_right");
        QCOMPARE(term(), right);
        set("split-navigation-wraps", true);
        act("focus_right");
        QVERIFY(term() != right);
        act("focus_left");
        QCOMPARE(term(), right);
        act("close_pane");
        QTRY_COMPARE(panes(), 1);
        // The scrollbar knows the command
        print("\x1b]133;A\x07$ \x1b]133;B\x07" "make all\r\n\x1b]133;C\x07");
        for (int i = 0; i < 100; ++i) print("line\r\n");
        print("\x1b]133;D;0\x07\x1b]133;A\x07$ \x1b]133;B\x07");
        term()->scrollTo(0.5);
        QVERIFY2(term()->momentInView().endsWith("make all"), qPrintable(term()->momentInView()));
        term()->scrollTo(1);
        // A jump, but not a step
        QSignalSpy jumps(term(), &TerminalView::cursorJumped);
        const double cell = term()->cellSize().width();
        print("\x1b[2J\x1b[5;1H");
        QTRY_VERIFY(term()->cursorRect().y() > 3 * term()->cellSize().height() && term()->cursorRect().y() < 6 * term()->cellSize().height());
        const double edge = term()->cursorRect().x();
        print("\x1b[5;5H");
        QTRY_COMPARE(term()->cursorRect().x(), edge + 4 * cell); // seen, and not only asked for
        QCOMPARE(jumps.size(), 0);
        set("cursor-trail", true);
        print("\x1b[5;6H");
        QTRY_COMPARE(term()->cursorRect().x(), edge + 5 * cell);
        QCOMPARE(jumps.size(), 0);
        print("\x1b[9;40H");
        QTRY_COMPARE(jumps.size(), 1);
        QVERIFY(jumps[0][1].toRectF().x() > jumps[0][0].toRectF().x());
        // The wheel in a pager
        set("wheel-up-text", "up!");
        set("scroll-multiplier", 1);
        print("\x1b[?1049h\x1b[H");
        QWheelEvent wheel({300, 200}, m_win->mapToGlobal(QPointF(300, 200)), {}, {0, 240}, {}, {}, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(m_win, &wheel);
        QTRY_VERIFY(term()->screenText().contains("up!up!"));
        print("\x1b[?1049l");
        // Names of logs stay in their folder
        set("log-directory", m_dir.filePath("logs"));
        set("log-name", "../../{process}/x-{date}");
        const QString log = term()->toggleLog();
        QCOMPARE(QFileInfo(log).absolutePath(), m_dir.filePath("logs"));
        QVERIFY2(log.endsWith(QDateTime::currentDateTime().toString("yyyyMMdd") + ".log"), qPrintable(log));
        term()->toggleLog();
        for (const char *k : {"split-navigation-wraps", "cursor-trail", "wheel-up-text", "scroll-multiplier", "log-directory", "log-name"}) m_cfg->unset(k);
    }
    void foldingAndUnfolding()
    {
        auto run = [&](const QByteArray &command, const QByteArray &out) { print("\x1b]133;A\x07$ \x1b]133;B\x07" + command + "\r\n\x1b]133;C\x07" + out + "\x1b]133;D;0\x07"); };
        QByteArray many;
        for (int i = 1; i <= 60; ++i) many += "\x1b[3" + QByteArray::number(i % 8) + "mrow " + QByteArray::number(i) + " \xe6\xbc\xa2\r\n"; // the color stays on over the end of the line
        run("first", many + "\x1b[0m");
        run("second", "\x1b[1mbold\r\nstill bold\x1b[0m\r\nlast\r\n");
        run("third", "short\r\n");
        print("\x1b[?2004h\x1b]133;A\x07$ \x1b]133;B\x07typed");
        const QString before = term()->screenText();
        const QByteArray html = [&] { term()->selectAll(); term()->copyAs("html"); term()->clearSelection(); return QGuiApplication::clipboard()->text().toUtf8(); }();
        auto cursor = [&] { return term()->inspect()["cursor"].toString(); };
        const QString at = cursor();
        const auto runs = term()->runs(false);

        term()->scrollTo(1);
        QCOMPARE(term()->screenText(), before);
        QCOMPARE(term()->fold("all"), 63);
        QVERIFY2(!term()->screenText().contains("row 7"), qPrintable(term()->screenText()));
        QVERIFY(term()->screenText().contains("60 lines") && term()->screenText().contains("3 lines") && term()->screenText().contains("short"));
        QCOMPARE(term()->runs(false).size(), 3);
        QVERIFY(term()->screenText().trimmed().endsWith("$ typed"));
        type("!"); // the cursor is where it was, and the program does not know a thing
        QTRY_VERIFY(term()->screenText().trimmed().endsWith("$ typed!"));
        print("\b \b");

        // A click opens one of them
        const QStringList rows = term()->visibleRows();
        int row = 0;
        while (row < rows.size() && !rows[row].contains(" 3 lines")) ++row;
        QVERIFY2(row < rows.size(), qPrintable(rows.join('\n')));
        const QPointF on = term()->mapToScene({40, 14 + (row + 0.5) * term()->cellSize().height()});
        QTest::mouseClick(m_win, Qt::LeftButton, {}, on.toPoint());
        QVERIFY(term()->screenText().contains("still bold") && !term()->screenText().contains("row 7"));
        act("unfold");
        QCOMPARE(term()->screenText(), before);
        for (int i = 0; i < runs.size(); ++i) QCOMPARE(term()->runs(false).value(i).toMap()["output"].toString(), runs[i].toMap()["output"].toString());
        QCOMPARE(term()->runs(false), runs);
        term()->selectAll();
        term()->copyAs("html");
        QCOMPARE(QGuiApplication::clipboard()->text().toUtf8(), html); // every color is back
        term()->clearSelection();
        QVERIFY(term()->inspect()["modes"].toString().contains("bracketed"));
        QCOMPARE(cursor(), at);

        // Folded into something folded
        act("select_all");
        QVERIFY(term()->fold("all") > 0);
        act("select_all");
        QVERIFY(term()->fold("selection") > 2);
        act("unfold");
        QCOMPARE(term()->screenText(), before);

        QVERIFY(term()->clearAbove("prompt") > 60);
        QCOMPARE(term()->screenText().trimmed(), QString("$ typed"));
        print("\x1b[?1049h");
        QCOMPARE(term()->fold("all"), 0); // not in a full-screen program
        print("\x1b[?1049l");
        QVERIFY(term()->screenText().contains("typed"));
    }
    // A folder dropped on the icon of a Mac, "open -a axeterm", or a link
    // The edge of the axe has the colors of the looks. One that changes needs a new icon: scripts/draw-icon.py
    void iconHasTheColorsOfTheLooks()
    {
        for (const int size : {16, 24, 32, 48, 64, 96, 128, 256}) QCOMPARE(QImage(QString(":/axeterm/icons/%1.png").arg(size)).size(), QSize(size, size));
        const QImage icon(":/axeterm/icons/256.png");
        const auto pixel = [&](int column, int row) { return QColor(icon.pixel(40 + 8 * column + 4, 48 + 8 * row + 4)).name(); }; // the axe has 22 x 20
        const QList<QPair<QString, int>> edge = {{"amber", 2}, {"green", 4}, {"ibm-3278", 7}, {"neon-cyan", 10}, {"deep-blue", 14}, {"ghost", 17}, {"plasma", 19}};
        for (const auto &[look, column] : edge) {
            act("look:" + look);
            QCOMPARE(pixel(column, 2), m_cfg->value("text-color").toString());
        }
        QCOMPARE(pixel(10, 10), QString("#ffffff"));
        act("about"); // shows it, and other questions do not
        QVERIFY(js("dialog.open && dialog.pictureItem.visible && dialog.pictureItem.status === Image.Ready").toBool());
        key(Qt::Key_Escape);
        js("ask('One', 'Two', 'Three', null)");
        QVERIFY(js("dialog.open && !dialog.pictureItem.visible").toBool());
        key(Qt::Key_Escape);
    }

    // Two of these words do not fit into a line. Broken anywhere, all three would only take two lines
    void questionsKeepWordsWhole()
    {
        js("ask('One', Array(3).fill('w'.repeat(30)).join(' '), 'OK', null)");
        QCOMPARE(js("dialog.bodyItem.lineCount").toInt(), 3);
        key(Qt::Key_Escape);
        js("ask('One', '/' + 'folder/'.repeat(20), 'OK', null)"); // nothing to break it at
        QVERIFY(js("dialog.bodyItem.lineCount").toInt() > 1);
        QVERIFY(js("dialog.bodyItem.contentWidth <= dialog.bodyItem.width").toBool());
        key(Qt::Key_Escape);
    }

    void openedFromOutside()
    {
        const auto give = [](const QUrl &url) { QFileOpenEvent e(url); QCoreApplication::sendEvent(qApp, &e); };
        const auto file = [&](const QString &name, const QByteArray &all, bool program) {
            QFile f(m_dir.filePath(name));
            if (f.open(QIODevice::WriteOnly)) f.write(all);
            f.close();
            if (program) f.setPermissions(f.permissions() | QFile::ExeOwner);
            return f.fileName();
        };
        const auto folder = [&] { return QFileInfo(term()->currentDirectory()).canonicalFilePath(); };
        const QString there = QFileInfo(m_dir.path()).canonicalFilePath() + "/a folder; echo no";
        QVERIFY(QDir().mkpath(there));
        act("new_tab"); // so that there is more than the first, empty one
        give(QUrl::fromLocalFile(there));
        QCOMPARE(tabs(), 3);
        QCOMPARE(current(), 2);
        QTRY_COMPARE(folder(), there);
        // A program is only run after a question, and one sees what is run
        const QString run = file("a folder; echo no/it's me.command", "#!/bin/sh\necho ran-$((40+2))\n", true);
        give(QUrl::fromLocalFile(run));
        QCOMPARE(tabs(), 3);
        QVERIFY(js("dialog.open").toBool());
        QCOMPARE(js("dialog.body").toString(), run);
        key(Qt::Key_Escape);
        QCOMPARE(tabs(), 3);
        give(QUrl::fromLocalFile(run));
        key(Qt::Key_Return); // it may have been meant for something else: the question came from outside
        QVERIFY(js("dialog.open").toBool());
        set("command", "/bin/sh"); // says nothing about its prompt
        key(Qt::Key_Y);
        QCOMPARE(tabs(), 4);
        QTRY_VERIFY2(term()->screenText().contains("ran-42"), qPrintable(term()->screenText()));
        set("command", "cat");
        // Its name is typed. With Ctrl+C in it, what comes after that would be a command of its own
        const QString evil = file(QString("evil\x03" "echo bad\r.sh"), "#!/bin/sh\n", true);
        give(QUrl::fromLocalFile(evil));
        QVERIFY(!js("dialog.open").toBool());
        QCOMPARE(tabs(), 5); // its folder
        // Other files are nothing to run
        give(QUrl::fromLocalFile(file("notes.txt", "rm -rf /\n", false)));
        QVERIFY(!js("dialog.open").toBool());
        QCOMPARE(tabs(), 6);
        QTRY_COMPARE(folder(), QFileInfo(m_dir.path()).canonicalFilePath());
        give(QUrl::fromLocalFile(m_dir.filePath("nowhere")));
        give(QUrl("https://example.org/"));
        QCOMPARE(tabs(), 6);
        // Links come from any page: nothing in them may be an option or a command
        for (const char *bad : {"ssh://-oProxyCommand=touch%20x/", "ssh://a%3Btouch%20x/", "ssh://-l@host/", "x-man-page://-P/ls", "x-man-page://a/b/c", "x-man-page://ls;x", "ssh:///"}) {
            give(QUrl(QString::fromLatin1(bad)));
            QVERIFY2(!js("dialog.open").toBool() && tabs() == 6, bad);
        }
        give(QUrl("ssh://me@box.example:2222"));
        QCOMPARE(js("dialog.heading").toString(), QString("Log in to me@box.example?"));
        key(Qt::Key_Escape);
        QCOMPARE(tabs(), 6);
    }
    void theTerminalOfTheDesktop()
    {
        if (QSysInfo::kernelType() == "darwin") QSKIP("that would change it for whoever runs this");
        const QString list = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/xdg-terminals.list";
        QVERIFY2(list.startsWith(m_dir.path()) || list.startsWith(QDir::tempPath()), qPrintable(list));
        const auto write = [&](const QByteArray &all) { QDir().mkpath(QFileInfo(list).absolutePath()); QFile f(list); return f.open(QIODevice::WriteOnly) && f.write(all) == all.size(); };
        const auto read = [&] { QFile f(list); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("none"); };
        QFile::remove(list);
        QVERIFY(!m_app->isDefaultTerminal());
        act("make_default");
        QCOMPARE(read(), QByteArray("axeterm.desktop\n"));
        QVERIFY(m_app->isDefaultTerminal());
        QVERIFY(write("# mine\n\nfoot.desktop\naxeterm.desktop\n"));
        QVERIFY(!m_app->isDefaultTerminal());
        act("make_default");
        QCOMPARE(read(), QByteArray("axeterm.desktop\n# mine\n\nfoot.desktop\n"));
        QVERIFY(m_app->isDefaultTerminal());
        act("make_default:other");
        QCOMPARE(read(), QByteArray("# mine\n\nfoot.desktop\n"));
        QVERIFY(!m_app->isDefaultTerminal());
        QFile::remove(list);
    }
    void asksBeforeWhatCannotBeUndone()
    {
        m_cfg->flush();
        QFile f(m_cfg->path());
        QVERIFY(f.open(QIODevice::ReadWrite));
        const QByteArray before = f.readAll();
        f.write("ask-before = rm -\\w*r\\w*f\nask-before = (\n");
        f.close();
        m_cfg->reload();
        QCOMPARE(m_cfg->errors().size(), 1); // that is no pattern
        m_cfg->unset("nothing");
        QSignalSpy sent(term(), &TerminalView::typed);
        auto prompt = [&](const QByteArray &c) { print("\x1b]133;A\x07$ \x1b]133;B\x07" + c); };
        prompt("ls");
        key(Qt::Key_Return);
        QCOMPARE(sent.size(), 1);
        print("\r\n");
        prompt("sudo rm -rf /srv");
        key(Qt::Key_Return);
        QCOMPARE(sent.size(), 1);
        QCOMPARE(js("dialog.open").toBool(), true);
        QCOMPARE(js("dialog.body").toString(), QString("sudo rm -rf /srv"));
        key(Qt::Key_Return); // the second of two quick ones
        QCOMPARE(js("dialog.open").toBool(), true);
        key(Qt::Key_Escape);
        QCOMPARE(js("dialog.open").toBool(), false);
        key(Qt::Key_Return);
        QSignalSpy wrote(term(), &TerminalView::contextMenuRequested);
        key(Qt::Key_Y);
        QCOMPARE(js("dialog.open").toBool(), false);
        QVERIFY(term()->hasActiveFocus());
        m_cfg->flush();
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(before);
        f.close();
        m_cfg->reload();
    }
    void tabsOfAGroupStayTogether()
    {
        for (int i = 0; i < 4; ++i) act("new_tab");
        for (int i = 0; i < 5; ++i) js(QString("tabModel.get(%1).page.customTitle = 't%1'").arg(i));
        const auto order = [&] { return js("outline().tabs.map((t, i) => t.title + (tabModel.get(i).page.pinned ? '*' : '') + (t.group ? ':' + t.group : '')).join(' ')").toString(); };
        const auto heads = [&] { return js("outline().tabs.filter((t, i, all) => t.group && (!i || all[i - 1].group !== t.group)).length").toInt(); };
        for (int i : {0, 1, 2}) { js(QString("selectTab(%1)").arg(i)); act("group_tab:work"); }
        act("goto_tab:2"); // one in the middle begins a group of its own
        act("group_tab:other");
        QCOMPARE(order(), QString("t0:work t2:work t1:other t3 t4"));
        QCOMPARE(js("page.customTitle").toString(), QString("t1"));
        QCOMPARE(heads(), 2);
        js("setGroup(2, 'work')");
        js("chooseNone(); tabModel.get(0).page.chosen = tabModel.get(1).page.chosen = true"); // the first two of three
        act("group_chosen_tabs:pair");
        QCOMPARE(heads(), 2);
        QCOMPARE(js("groups().length").toInt(), 2);
        QCOMPARE(js("page.customTitle").toString(), QString("t1"));
        // Away and back: beside its group, wherever that is by now
        js("selectTab(0)");
        act("bury_tab");
        js("unbury(buried[0])");
        QCOMPARE(heads(), 2);
        QCOMPARE(js("groups().length").toInt(), 2);
        // A pane that leaves a tab in the middle of a group
        js("selectTab(outline().tabs.findIndex(t => t.group === 'pair'))");
        act("split_right");
        const QString id = term()->paneId();
        act("pane_to_new_tab");
        QCOMPARE(term()->paneId(), id);
        QCOMPARE(heads(), 2);
        QCOMPARE(js("groups().length").toInt(), 2);
    }
    void groupsStayWhole()
    {
        for (int i = 0; i < 7; ++i) act("new_tab");
        // Whatever is done, each group is in one piece, pinned tabs come first and in no group, and the tab in front is seen.
        const int steps = qEnvironmentVariableIntValue("STEPS") ? qEnvironmentVariableIntValue("STEPS") : 400;
        const QString wrong = js(QString(R"((() => {
            let seed = %1
            const pick = n => { seed = (seed * 1103515245 + 12345) %% 2147483648; return Math.floor(seed / 65536) %% n }
            const names = ["a", "b", "a/x", "a/y", "b/x", "c", ""], done = []
            for (let step = 0; step < %2; ++step) {
                const n = tabs.count, i = pick(n), name = names[pick(names.length)]
                const what = [["moveTab", () => moveTab(i, pick(n))], ["moveTab", () => moveTab(i, pick(n))], ["setGroup " + name, () => setGroup(i, name)], ["setGroup " + name, () => setGroup(i, name)],
                    ["ungroup", () => perform("ungroup_tab")], ["nest", () => perform("nest_group:" + ["a", "b", "c"][pick(3)])], ["unnest", () => perform("unnest_group")],
                    ["fold", () => { const g = groups(); if (g.length) perform("fold_group:" + g[pick(g.length)]) }], ["select", () => selectTab(i)], ["pin", () => setPinned(i, !tabs.get(i).page.pinned)],
                    ["bury", () => { if (n > 3) { selectTab(i); perform("bury_tab") } }], ["unbury", () => { if (buried.length) unbury(buried[0]) }]][pick(12)]
                const before = inBar().map(p => (p.pinned ? "*" : "") + p.group).join(" ") + " at " + current
                what[1]()
                done.push(what[0] + " " + i)
                const l = inBar(), now = l.map(p => (p.pinned ? "*" : "") + p.group).join(" ") + " at " + current
                const say = why => why + " at step " + step + ": " + before + " -> " + what[0] + " " + i + " -> " + now + " folded " + folded.join()
                for (const g of groups()) if (l.filter((p, k) => inside(p.group, g) && (!k || !inside(l[k - 1].group, g))).length !== 1) return say(g + " in pieces")
                if (l.some((p, k) => p.pinned && (p.group || k && !l[k - 1].pinned))) return say("pins")
                if (shutBy(page.group)) return say("front hidden")
                if (l.some((p, k) => p.visible !== (k === current))) return say("wrong one shown")
            }
            return "" })())").arg(qMax(1, qEnvironmentVariableIntValue("SEED"))).arg(steps).replace("%%", "%")).toString();
        QCOMPARE(wrong, QString());
    }
    void movingIntoAFoldedGroup()
    {
        for (int i = 0; i < 2; ++i) act("new_tab");
        for (int i : {1, 2}) { act(QString("goto_tab:%1").arg(i)); act("group_tab:web"); }
        act("goto_tab:3");
        act("fold_group:web");
        QCOMPARE(js("folded.length").toInt(), 1);
        js("moveTab(2, 1)"); // between the two, out of sight
        QCOMPARE(js("page.group").toString(), QString("web"));
        QCOMPARE(js("folded.length").toInt(), 0); // the tab in front is always seen
    }
    void groupsInsideGroups()
    {
        for (int i = 0; i < 5; ++i) act("new_tab");
        for (int i = 0; i < 6; ++i) js(QString("tabModel.get(%1).page.customTitle = 't%1'").arg(i));
        const auto order = [&] { return js("outline().tabs.map(t => t.title + (t.group ? ':' + t.group : '')).join(' ')").toString(); };
        const auto put = [&](const char *title, const char *group) { js(QString("setGroup(outline().tabs.findIndex(t => t.title === '%1'), '%2')").arg(title, group)); };
        put("t0", "work"); put("t1", "work"); put("t4", "work / api"); put("t2", "work/api");
        QCOMPARE(order(), QString("t0:work t1:work t4:work/api t2:work/api t3 t5"));
        put("t5", "work"); // to the others that are only in the outer one
        QCOMPARE(order(), QString("t0:work t1:work t5:work t4:work/api t2:work/api t3"));
        put("t3", "work/db"); // a second one inside, behind everything of the outer one
        QCOMPARE(order(), QString("t0:work t1:work t5:work t4:work/api t2:work/api t3:work/db"));
        js("moveTab(0, 3)"); // between two of the inner one
        QCOMPARE(order(), QString("t1:work t5:work t4:work/api t0:work/api t2:work/api t3:work/db"));
        js("moveTab(3, 1)"); // out of the inner one, still in the outer one
        QCOMPARE(order(), QString("t1:work t0:work t5:work t4:work/api t2:work/api t3:work/db"));
        act("goto_tab:4");
        act("ungroup_tab"); // one step out
        QCOMPARE(order(), QString("t1:work t0:work t5:work t2:work/api t4:work t3:work/db"));
        act("ungroup_tab"); // and all the way
        QCOMPARE(order(), QString("t1:work t0:work t5:work t2:work/api t3:work/db t4"));
        for (const char *edge : {"top", "left"}) {
            set("tab-position", edge);
            const auto size = [&](int i) { auto *t = js(QString("strip.rowAt(%1)").arg(i)).value<QQuickItem *>(); return !t ? -1. : edge == QString("top") ? t->width() : t->height(); };
            act("goto_tab:6");
            const double plain = size(5);
            QTRY_VERIFY(size(0) > plain && size(3) > plain && size(4) > plain); // each with a name
            QCOMPARE(size(1), plain);
            if (edge == QString("top")) { // the names do not push anything out of sight
                double all = 0;
                for (int i = 0; i < 6; ++i) all += size(i);
                const double room = js("strip.rowAt(0)").value<QQuickItem *>()->parentItem()->parentItem()->width();
                QVERIFY2(all <= room + 1, qPrintable(QString("%1 in %2").arg(all).arg(room)));
            }
            act("fold_group:work/api");
            QTRY_VERIFY(size(3) > 0 && size(3) < plain);
            QCOMPARE(size(1), plain);
            QVERIFY(size(4) > plain);
            act("fold_group:work"); // hides the names inside as well
            QTRY_COMPARE(size(3), 0.);
            QCOMPARE(size(4), 0.);
            QVERIFY(size(0) > 0 && size(0) < plain);
            QCOMPARE(js("current").toInt(), 5);
            act("goto_tab:4"); // opens both
            QCOMPARE(js("folded.length").toInt(), 0);
            QTRY_VERIFY(size(3) > plain);
        }
        // Round through those that have tabs
        act("goto_tab:6");
        QStringList seen;
        for (int i = 0; i < 4; ++i) { act("next_group"); seen << js("page.group").toString(); }
        QCOMPARE(seen.join(' '), QString("work work/api work/db work"));
        // A whole group into another one and out again
        put("t4", "home");
        act("goto_tab:6");
        act("nest_group:work");
        QCOMPARE(js("page.group").toString(), QString("work/home"));
        act("unnest_group");
        QCOMPARE(order(), QString("t1:work t0:work t5:work t2:work/api t3:work/db t4:home"));
        act("goto_tab:1");
        act("nest_group:home"); // has groups of its own
        QCOMPARE(order(), QString("t1:work t0:work t5:work t2:work/api t3:work/db t4:home"));
        act("goto_tab:4");
        act("unnest_group");
        QCOMPARE(order(), QString("t1:work t0:work t5:work t3:work/db t2:api t4:home"));
        // A hidden one goes along
        put("t3", "api"); put("t3", "api");
        act("goto_tab:5");
        act("bury_tab");
        act(QString("goto_tab:%1").arg(js("outline().tabs.findIndex(t => t.group === 'api')").toInt() + 1));
        act("nest_group:work");
        QCOMPARE(js("page.group").toString(), QString("work/api"));
        QCOMPARE(js("buried[0].group").toString(), QString("work/api"));
        js("unbury(buried[0])");
        QCOMPARE(js("page.group").toString(), QString("work/api"));
        // A new tab belongs to what is on both sides of it
        set("tab-new-position", "current");
        act("goto_tab:3");
        act("new_tab");
        QCOMPARE(js("page.group").toString(), QString("work"));
        m_cfg->unset("tab-new-position");
    }
    void pinnedTabsComeFirst()
    {
        for (int i = 0; i < 3; ++i) act("new_tab");
        for (int i = 0; i < 4; ++i) js(QString("tabModel.get(%1).page.customTitle = 't%1'").arg(i));
        const auto order = [&] { return js("outline().tabs.map((t, i) => (tabModel.get(i).page.customTitle || 'new') + (tabModel.get(i).page.pinned ? '*' : '')).join(' ')").toString(); };
        js("setPinned(0, true)");
        js("selectTab(0)");
        act("bury_tab");
        QCOMPARE(order(), QString("t1 t2 t3"));
        js("unbury(buried[0])");
        QCOMPARE(order(), QString("t0* t1 t2 t3"));
        QCOMPARE(js("page.customTitle").toString(), QString("t0"));
        js("setPinned(1, true)");
        js("selectTab(0)");
        act("bury_tab");
        js("unbury(buried[0])"); // behind the other one
        QCOMPARE(order(), QString("t1* t0* t2 t3"));
        QCOMPARE(js("page.customTitle").toString(), QString("t0"));
        js("selectTab(0)");
        act("split_right");
        const QString id = term()->paneId();
        act("pane_to_new_tab");
        QCOMPARE(order(), QString("t1* t0* new t2 t3"));
        QCOMPARE(term()->paneId(), id);
        // Closed as the first, and others were pinned until it came back
        set("undo-timeout", 5);
        js("setPinned(0, false); setPinned(0, false)");
        js("selectTab(0)");
        act("close_tab");
        js("setPinned(0, true); setPinned(1, true)");
        act("reopen_tab");
        QVERIFY2(QRegularExpression("^\\S+\\* \\S+\\* [^*]+$").match(order()).hasMatch(), qPrintable(order()));
        QVERIFY(!js("page.pinned").toBool());
        m_cfg->unset("undo-timeout");
    }
    void readingWhatIsMeant()
    {
        const auto table = [&](const char *text) {
            print("\x1b[2J\x1b[3J\x1b[H" + QByteArray(text).replace("\n", "\r\n"));
            term()->selectAll();
            act("read");
            return js("(reader.table(term.selectedText()) || []).map(r => r.join(' / ')).join('; ')").toString();
        };
        const auto shown = [&] { return m_win->findChild<QObject *>("words")->property("textDocument").value<QQuickTextDocument *>()->textDocument()->toPlainText(); };
        QCOMPARE(table("name,size\n\"abc \"\"xyz\"\"\",4\n\"a, b\",3\n\"say \"\"a, b\"\"\",5\n"), QString("name / size; abc \"xyz\" / 4; a, b / 3; say \"a, b\" / 5"));
        QVERIFY2(shown().contains("abc \"xyz\"\n4"), qPrintable(shown()));
        QCOMPARE(table("disk,inch\n3.5\" drive,3\nx,4\n"), QString("disk / inch; 3.5\" drive / 3; x / 4"));
        table("name,size\n\"a &amp; b &#65; & c\",3\n~~a|b~~,4\n");
        QVERIFY2(shown().contains("a &amp; b &#65; & c\n3\n~~a|b~~\n4"), qPrintable(shown()));
        // Markdown has its own line under the head.
        for (const char *t : {"| A | B |\n|---|---|\n| X | 1 |\n", "A | B\n:---:|---:\nX | 1\n", "text before\n\n| A | B |\n| :-- | --- |\n| X | 1 |\n"}) {
            QCOMPARE(table(t), QString());
            QVERIFY2(shown().contains("A\nB\nX\n1"), qPrintable(shown()));
        }
        QCOMPARE(table("a|b\n-|c\n"), QString("a / b; - / c"));
        // A tilde is the home folder, two of them strike out.
        js("reader.show('me ~ $ cp a ~\\nme ~ $ ls ~/x~ `~/y` ~~gone~~\\n\\n```\\ncd ~\\n```\\n')");
        QVERIFY2(shown().contains("me ~ $ cp a ~ me ~ $ ls ~/x~ ~/y gone") && shown().contains("cd ~"), qPrintable(shown()));
        const QString html = m_win->findChild<QObject *>("words")->property("textDocument").value<QQuickTextDocument *>()->textDocument()->toHtml();
        QCOMPARE(html.count("line-through"), 1);
    }
    void inputForWhoHasEnded()
    {
        auto *api = Api::instance();
        set("after-exit", "keep");
        js("newTab('', 'true')");
        auto *t = term();
        QTRY_VERIFY(t->screenText().contains("press any key to close"));
        QSignalSpy typed(t, &TerminalView::typed);
        for (bool paste : {false, true}) {
            QString wrong;
            api->call("send", {{"pane", t->paneId()}, {"text", "hello"}, {"paste", paste}}, Api::Full, {}, &wrong);
            QVERIFY2(wrong.contains("ended"), qPrintable(wrong));
        }
        QCOMPARE(typed.size(), 0);
        t->setProperty("command", "cat");
        t->restart();
        QString wrong;
        api->call("send", {{"pane", t->paneId()}, {"text", "hello"}}, Api::Full, {}, &wrong);
        QCOMPARE(wrong, QString());
        QTRY_VERIFY(t->screenText().contains("hello"));
        m_cfg->unset("after-exit");
    }
    void readingTables()
    {
        print("name,size\r\n\"a, b\",3\r\nc|d,4\r\n");
        term()->selectAll();
        act("read");
        QCOMPARE(js("reader.open").toBool(), true);
        QCOMPARE(js("reader.table(term.selectedText()).length").toInt(), 3);
        QCOMPARE(js("reader.table(term.selectedText())[1][0]").toString(), QString("a, b"));
        key(Qt::Key_Escape);
        QVERIFY(term()->hasActiveFocus());
        auto read = [&](const QStringList &l) {
            QStringList rows;
            for (const QVariant &r : js(QString("(reader.table(%1.join('\\n')) || []).map(r => r.join('|'))").arg(QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(l)).toJson(QJsonDocument::Compact)))).toList()) rows << r.toString();
            return rows;
        };
        QCOMPARE(read({"Filesystem      Size  Used Avail Use% Mounted on", "dev              16G     0   16G   0% /dev", "/dev/nvme0n1p2  1.9T  1.1T  800G  58% /"}),
                 QStringList({"Filesystem|Size|Used|Avail|Use%|Mounted on", "dev|16G|0|16G|0%|/dev", "/dev/nvme0n1p2|1.9T|1.1T|800G|58%|/"}));
        QCOMPARE(read({"total 8", "drwxr-xr-x 1 root root    104 Dec 23 21:10 .", "dr-xr-xr-x 1 root root    150 Dec 22 23:28 ..", "lrwxrwxrwx 1 root root      3 Oct 12  2025 lib64"}).value(0),
                 QString("drwxr-xr-x|1|root|root|104|Dec|23|21:10|."));
        QCOMPARE(read({"NAME    READY  STATUS   AGE", "web-1   1/1    Running  3d", "db-0           Pending  4s"}), QStringList({"NAME|READY|STATUS|AGE", "web-1|1/1|Running|3d", "db-0||Pending|4s"}));
        QVERIFY(read({"This is a text of some lines, and it goes on.", "It is no table. Nobody would say that it is one,", "even if a blank stands under a blank by chance."}).isEmpty());
        QVERIFY(read({"- one   thing", "- two   things", "- three  things"}).isEmpty());
        js("reader.show('# Title\\n\\n![x](http://127.0.0.1:9/x.png) <img src=http://127.0.0.1:9/y.png> **bold**')");
        auto *words = m_win->findChild<QObject *>("words")->property("textDocument").value<QQuickTextDocument *>();
        QVERIFY(words);
        const QString html = words->textDocument()->toHtml();
        QVERIFY2(html.contains("bold") && html.contains("Title") && !html.contains("<img"), qPrintable(html)); // nothing in it may fetch anything
        js("reader.hide()");

        const QByteArray path = qgetenv("PATH");
        script("bin3/lp", "#!/bin/sh\ncp \"$3\" " + m_dir.filePath("paper.pdf").toUtf8() + "\n");
        qputenv("PATH", m_dir.path().toUtf8() + "/bin3:" + path);
        print("\x1b[31mred\x1b[0m\r\n");
        act("print:color");
        QTRY_VERIFY(QFileInfo(m_dir.filePath("paper.pdf")).size() > 500);
        qputenv("PATH", path);
    }
    void onlyOneAltKey()
    {
        QSignalSpy sent(term(), &TerminalView::typed);
        auto press = [&](int code) {
            QKeyEvent down(QEvent::KeyPress, Qt::Key_Alt, Qt::NoModifier, quint32(code), 0, 0), a(QEvent::KeyPress, Qt::Key_A, Qt::AltModifier, 38, 0, 0, "a"), up(QEvent::KeyRelease, Qt::Key_Alt, Qt::AltModifier, quint32(code), 0, 0);
            for (QKeyEvent *e : {&down, &a, &up}) QCoreApplication::sendEvent(m_win, e);
            return sent.isEmpty() ? QByteArray() : sent.takeLast()[0].toByteArray();
        };
#ifndef Q_OS_MACOS
        QCOMPARE(press(108), QByteArray("\x1b" "a"));
        set("alt-side", "left");
        QCOMPARE(press(108), QByteArray("a"));
        QCOMPARE(press(64), QByteArray("\x1b" "a"));
        m_cfg->unset("alt-side");
#endif
    }
    void suggestsAndOffers()
    {
        QFile h(m_dir.filePath(".bash_history"));
        QVERIFY(h.open(QIODevice::WriteOnly));
        h.write("git push origin main\ngit commit -m x\n#123\nls\n");
        h.close();
        QCOMPARE(m_app->shellHistory(), QStringList({"ls", "git commit -m x", "git push origin main"}));
        // The others write it in their own ways: zsh turns a bit of some bytes over, fish escapes line breaks
        const QByteArray shell = qgetenv("SHELL");
        const QString other = m_dir.filePath("zsh_history");
        QFile z(other);
        QVERIFY(z.open(QIODevice::WriteOnly));
        z.write(": 1700000000:0;echo caf\xc3\x83\x89\n: 1700000001:0;for i in 1 2; do\\\necho $i\\\ndone\nplain\n");
        z.close();
        qputenv("SHELL", "/bin/zsh");
        qputenv("HISTFILE", other.toUtf8());
        QCOMPARE(m_app->shellHistory(), QStringList({"plain", "for i in 1 2; do\necho $i\ndone", QString::fromUtf8("echo caf\xc3\xa9")}));
        qunsetenv("HISTFILE");
        const QByteArray data = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", m_dir.filePath("data").toUtf8());
        const QString fish = m_dir.filePath("data/fish");
        QDir().mkpath(fish);
        QFile y(fish + "/fish_history");
        QVERIFY(y.open(QIODevice::WriteOnly));
        y.write("- cmd: printf 'a\\\\nb'\n  when: 1\n- cmd: begin\\nls\\nend\n  when: 2\n");
        y.close();
        qputenv("SHELL", "/usr/bin/fish");
        QCOMPARE(m_app->shellHistory(), QStringList({"begin\nls\nend", "printf 'a\\nb'"}));
        data.isEmpty() ? qunsetenv("XDG_DATA_HOME") : qputenv("XDG_DATA_HOME", data);
        qputenv("SHELL", shell);
        set("suggest-commands", true);
        QSignalSpy sent(term(), &TerminalView::typed);
        print("\x1b]133;A\x07$ \x1b]133;B\x07git p");
        QTRY_COMPARE(term()->property("suggestion").toString(), QString("ush origin main"));
        key(Qt::Key_Right);
        QCOMPARE(sent.takeLast()[0].toByteArray(), QByteArray("ush origin main"));
        QCOMPARE(term()->property("suggestion").toString(), QString());
        // Until the shell has printed it, it would fit once more
        QVERIFY(term()->typedNow() != QString("git p"));
        QTRY_VERIFY(term()->screenText().contains("git push origin main")); // the echo of it, which else came after the next prompt on a slow machine
        print("\r\n\x1b]133;A\x07$ \x1b]133;B\x07git ");
        QTRY_COMPARE(term()->property("suggestion").toString(), QString("commit -m x")); // the space counts
        QTest::keyClick(m_win, Qt::Key_X);
        QCOMPARE(sent.takeLast()[0].toByteArray(), QByteArray("x"));
        print("\x1b[1D"); // the cursor is in the middle of something
        QTest::qWait(80);
        QCOMPARE(term()->property("suggestion").toString(), QString());
        m_cfg->unset("suggest-commands");

        print("\x1b[2J\x1b[3J\x1b[H\x1b]133;A\x07$ \x1b]133;B\x07" "make\r\n\x1b]133;C\x07one\r\ntwo\r\n\x1b]133;D;0\x07\x1b]133;A\x07$ \x1b]133;B\x07");
        QCOMPARE(term()->runAt(0)["output"].toString(), QString("one\ntwo"));
        QVERIFY(term()->runAt(1).isEmpty());
        // A program may print what looks like a command. It must not run itself.
        QVERIFY(TerminalView::harmless("git push; é") && !TerminalView::harmless("true\rrm x") && !TerminalView::harmless("a\nb") && !TerminalView::harmless("a\x03"));
        js("commands = ['git evil\\r', 'git ev\\nil']");
        QCOMPARE(js("page.current.suggest('git ev')").toString(), QString());
        moveMouse({500, 300});
        QCOMPARE(term()->property("commandUnderMouse").toInt(), -1);
        const QPointF at = term()->mapToScene({200, 14 + 0.5 * term()->cellSize().height()});
        moveMouse(at.toPoint());
        QTRY_COMPARE(term()->property("commandUnderMouse").toInt(), 0);
        QMetaObject::invokeMethod(js("page.current").value<QObject *>(), "commandAction", Q_ARG(QString, "output"), Q_ARG(int, 0));
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("one\ntwo"));
        QMetaObject::invokeMethod(js("page.current").value<QObject *>(), "commandAction", Q_ARG(QString, "fold"), Q_ARG(int, 0));
        QTRY_VERIFY(term()->screenText().contains("2 lines"));
        set("status-bar", true);
        set("status-bar-items", "cpu-graph network-graph clock");
        js("status.look()");
        QTRY_VERIFY(js("status.past['cpu-graph'].length").toInt() > 0);
        m_cfg->unset("status-bar");
        m_cfg->unset("status-bar-items");
    }
    void historyIsShared()
    {
        QFile::remove(QFileInfo(App::sessionFile()).absolutePath() + "/commands.json");
        set("save-history", true);
        QQuickWindow *first = m_win;
        TerminalView *a = term();
        m_app->newWindow();
        auto *other = m_app->windows().last().value<QQuickWindow *>();
        auto *b = qobject_cast<TerminalView *>(other->property("term").value<QObject *>());
        auto saved = [&] { return m_app->history("commands").mid(0, 3); };
        m_app->addRecent("commands", "zero"); // whatever other tests left is behind this
        emit a->commandStarted("alpha");
        emit b->commandStarted("beta");
        emit a->commandStarted("gamma");
        QCOMPARE(saved(), QStringList({"gamma", "beta", "alpha"}));
        QCOMPARE(js("commands[1]").toString(), QString("beta"));
        set("save-history", false);
        emit a->commandStarted("not this");
        QCOMPARE(js("commands[0]").toString(), QString("not this"));
        set("save-history", true);
        emit a->commandStarted("delta");
        QCOMPARE(saved(), QStringList({"delta", "gamma", "beta"}));
        m_cfg->unset("save-history");
        other->setProperty("closing", true);
        other->close();
        m_win = first;
        m_win->requestActivate();
    }
    void switchingSurvivesOthers()
    {
        js("newTab('', 'sleep 1')");
        act("new_tab"); QTest::qWait(3);
        QObject *c = js("page").value<QObject *>();
        act("goto_tab:1"); QTest::qWait(3);
        set("undo-timeout", 0);
        moveMouse({300, 150}); // where a preview will be
        js("overview.step(1)");
        QTest::qWait(300);
        QCOMPARE(js("tabModel.get(overview.at).page").value<QObject *>(), c); // a resting pointer chooses nothing
        QTRY_COMPARE_WITH_TIMEOUT(tabs(), 2, 4000); // the one in between ends
        QCOMPARE(js("overview.open").toBool(), true);
        QCOMPARE(js("tabModel.get(overview.at).page").value<QObject *>(), c);
        QTest::keyRelease(m_win, Qt::Key_Control);
        QCOMPARE(js("overview.open").toBool(), false);
        QCOMPARE(js("page").value<QObject *>(), c);
        QTRY_VERIFY(term()->hasActiveFocus());
        m_cfg->unset("undo-timeout");
    }
    void smallPromisesOfTabs()
    {
        // The tab used last is gone: the one before it
        act("new_tab"); QTest::qWait(3);
        act("new_tab"); QTest::qWait(3);
        js("closeTab(1)");
        act("last_used_tab");
        QCOMPARE(current(), 0);
        act("last_used_tab");
        QCOMPARE(current(), 1);
        // The size of a profile is no zoom
        set("font-size", 12);
        QDir().mkpath(m_dir.filePath("profiles"));
        for (const auto &[name, size] : {std::pair("large", "20"), std::pair("small", "10")}) { QFile f(m_dir.filePath(QString("profiles/%1.conf").arg(name))); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(QByteArray("font-size = ") + size + "\n"); }
        m_cfg->reload();
        act("profile:large");
        QCOMPARE(term()->fontSize(), 20.0);
        act("profile:small");
        QCOMPARE(term()->fontSize(), 10.0);
        act("profile:");
        QCOMPARE(term()->fontSize(), 12.0);
        term()->setFontSize(15);
        act("new_tab");
        QCOMPARE(term()->fontSize(), 15.0); // that one is
        m_cfg->unset("font-size");
    }
    void floatsAndTheirTab()
    {
        act("new_tab");
        TerminalView *tile = term();
        act("new_float");
        QPointer<TerminalView> lifted(term());
        // Typing goes to what one sees
        act("toggle_floats");
        QCOMPARE(term(), tile);
        js("page.focusPane(page.floats[0].pane)");
        QCOMPARE(term(), lifted.data());
        QCOMPARE(js("page.floatsShown && page.current.visible").toBool(), true);
        act("toggle_floats");
        // The last tile goes, what floats above it takes its place
        act("close_pane");
        QTest::qWait(30);
        QCOMPARE(tabs(), 2);
        QVERIFY(lifted);
        QCOMPARE(term(), lifted.data());
        QCOMPARE(js("page.floats.length").toInt(), 0);
        QCOMPARE(js("page.current.visible").toBool(), true);
        QCOMPARE(js("page.save().tree.id").toString(), lifted->paneId());
        // Into a tab where one that floats has the focus
        act("new_float");
        js("newTab('', '')");
        TerminalView *moved = term();
        js("movePane(tabModel.get(1).page)");
        QCOMPARE(tabs(), 2);
        QCOMPARE(term(), moved);
        QCOMPARE(js("page.order(page.tree).length").toInt(), 2);
        QCOMPARE(js("page.floats.length").toInt(), 1);
        // A zoomed one leaves, the rest is there again
        js("page.focusPane(page.floats[0].pane)");
        act("toggle_zoom");
        act("pane_to_new_tab");
        act("goto_tab:2");
        QVERIFY(!js("page.zoomed").value<QObject *>());
        QCOMPARE(js("page.current.visible").toBool(), true);
        // The cross asks as well
        set("confirm-close", true);
        js("lift = page.lift(page.makePane('', 'sleep 60'))");
        QTRY_COMPARE(term()->busyProcess(), QString("sleep"));
        const QPointF cross = js("page.current.mapToItem(null, page.current.width - 12, -11)").toPointF();
        QTest::mouseClick(m_win, Qt::LeftButton, {}, cross.toPoint());
        QCOMPARE(js("dialog.open").toBool(), true);
        key(Qt::Key_Escape);
        QCOMPARE(js("page.floats.length").toInt(), 1);
        set("confirm-close", false);
    }
    void halfAKeySequenceEnds()
    {
        const QString file = m_cfg->path();
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray before = f.readAll();
        f.close();
        auto write = [&](const QByteArray &more) { m_cfg->flush(); QFile o(file); if (o.open(QIODevice::WriteOnly)) o.write(before + more); o.close(); m_cfg->reload(); };
        write("\nkeybind = ctrl+b>c=new_tab\n");
        QTest::keyClick(m_win, Qt::Key_B, kCtrl);
        write("");
        type("hello");
        QTRY_VERIFY(term()->screenText().contains("hello"));
        write("\nkeybind = ctrl+b>c=new_tab\n");
        type("xy");
        QTRY_VERIFY(term()->screenText().contains("xy"));
        QTest::keyClick(m_win, Qt::Key_B, kCtrl); // begun here, and not meant for the next pane
        act("split_right");
        type("cd");
        QTRY_VERIFY(term()->screenText().contains("cd"));
        QCOMPARE(tabs(), 1);
        QTest::keyClick(m_win, Qt::Key_B, kCtrl);
        m_cfg->reload(); // any new file next to the settings does that, and the keys are the same as before
        QTest::keyClick(m_win, Qt::Key_C);
        QCOMPARE(tabs(), 2);
        write("");
    }
    void namesAreNotMarkup()
    {
        // Titles, names of processes and files come from anywhere. As markup they could load pictures from a server.
        const QString evil = "<b>x</b><img src='http://127.0.0.1:9/p.png'>";
        js("ask('" + QString(evil).replace("'", "\\'") + "', '" + QString(evil).replace("'", "\\'") + "', 'Yes', () => {})");
        js("palette.choose('" + QString(evil).replace("'", "\\'") + "', [{ title: '" + QString(evil).replace("'", "\\'") + "', hint: '" + QString(evil).replace("'", "\\'") + "', run: () => {} }])");
        print("\x1b]2;" + evil.toUtf8() + "\x07");
        QTRY_COMPARE(js("page.title").toString(), evil);
        js("menu.show(10, 10, [['" + QString(evil).replace("'", "\\'") + "', 'copy', true]])");
        QTest::qWait(40);
        int seen = 0;
        QList<QQuickItem *> look{m_win->contentItem()};
        while (!look.isEmpty()) {
            auto *i = look.takeFirst();
            look += i->childItems();
            const QVariant format = i->property("textFormat");
            if (!format.isValid() || !i->property("text").toString().contains("<img")) continue;
            ++seen;
            QVERIFY2(format.toInt() == Qt::PlainText, qPrintable(i->property("text").toString()));
        }
        QVERIFY2(seen >= 6, qPrintable(QString::number(seen)));
        js("menu.visible = false; palette.hide(); dialog.finish(false)");
    }
    void clocksAreSetBack()
    {
        set("persistence", 0.05); // shorter than a blink of the cursor
        js("effects.poke()");
        const double was = js("effects.lastUpdate").toDouble();
        QVERIFY(was > 0);
        js("effects.epoch += 3600 * 1000"); // an hour ago, all at once
        js("effects.poke()");
        QTest::qWait(60);
        js("effects.poke()");
        QVERIFY(js("effects.lastUpdate").toDouble() > was);
        QTRY_COMPARE_WITH_TIMEOUT(js("effects.fading").toBool(), false, 4000); // and it comes to rest
        m_cfg->unset("persistence");
    }
    void whatEndsBehindAPanel()
    {
        // A hidden tab that has ended is still in the list that is open
        js("newTab('', 'sleep 0.6')");
        act("bury_tab");
        QCOMPARE(tabs(), 1);
        act("buried_tabs");
        QTRY_COMPARE(js("buried.length").toInt(), 0);
        QTest::qWait(60);
        key(Qt::Key_Return);
        QTest::qWait(30);
        QCOMPARE(tabs(), 1);
        QVERIFY(term() && term()->hasActiveFocus());
        // What is read goes with its tab, however that ends
        for (const char *how : {"act", "end", "undo"}) {
            set("undo-timeout", how == QByteArray("undo") ? 5 : 0);
            act("new_tab");
            print("# Sample\r\n");
            term()->selectAll();
            act("read");
            QCOMPARE(js("reader.open").toBool(), true);
            if (how == QByteArray("end")) js("page.closePane(page.current)"); else act("close_tab");
            QTRY_COMPARE(tabs(), 1);
            QCOMPARE(js("reader.open").toBool(), false);
            QVERIFY(term()->hasActiveFocus());
        }
        m_cfg->unset("undo-timeout");
        // A neighbor ends: the reader stays, and keeps the keyboard
        act("split_right");
        act("new_tab");
        act("goto_tab:1");
        print("# Sample\r\n");
        term()->selectAll();
        act("read");
        js("page.closePane(page.order(page.tree)[0])");
        QTRY_COMPARE(panes(), 1);
        QCOMPARE(js("reader.open && reader.activeFocus").toBool(), true);
        QSignalSpy typed(term(), &TerminalView::typed);
        type("test");
        QCOMPARE(typed.size(), 0);
        key(Qt::Key_Escape);
        QVERIFY(term()->hasActiveFocus());
        // The overview keeps the tab that was in front, whoever ends
        act("new_tab");
        act("new_tab"); // four, the third in front
        act("goto_tab:3");
        TerminalView *third = term();
        act("tab_overview");
        js("shut(tabModel.get(1).page)");
        QTRY_COMPARE(tabs(), 3);
        key(Qt::Key_Return);
        QCOMPARE(term(), third);
        act("tab_overview");
        js("shut(tabModel.get(2).page)");
        QTRY_COMPARE(tabs(), 2);
        key(Qt::Key_Return);
        QCOMPARE(term(), third);
    }
    void overviewOutlivesItsTab()
    {
        act("new_tab");
        act("new_tab");
        act("tab_overview");
        js("overview.at = -1; overview.target = null"); // the chosen one went while another came
        js("shut(tabModel.get(0).page)");
        QTRY_COMPARE(tabs(), 2);
        QCOMPARE(js("overview.open && overview.at").toInt(), 0);
        key(Qt::Key_Return); // cleanup() looks for errors
        QCOMPARE(current(), 0);
        QVERIFY(term()->hasActiveFocus());
        act("bury_tab");
        act("tab_overview");
        js("shut(page)"); // the last one, and the hidden one takes its place
        QTRY_COMPARE(js("buried.length").toInt(), 0);
        QCOMPARE(tabs(), 1);
        js("overview.hide()");
    }
    void mistypedActions()
    {
        for (const char *a : {"goto_tab:x", "goto_tab:0", "goto_pane:x", "set:nothing", "set:fnt-size=3", "set:=", "set_font_size:x", "scroll_lines:x", "resize_split:x,y"}) act(a);
        m_cfg->flush();
        QFile f(m_cfg->path());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray all = f.readAll();
        QVERIFY2(!all.contains("fnt-size") && !all.contains("nothing ="), all.constData());
        QCOMPARE(tabs(), 1);
        act("set:font-size=13");
        QCOMPARE(term()->fontSize(), 13.0);
        m_cfg->unset("font-size");
    }
    void askedAndGone()
    {
        set("confirm-close", true);
        act("new_tab");
        for (const char *what : {"close_tab", "close_pane"}) {
            js("newTab('', 'sleep 30')");
            QTRY_COMPARE(term()->busyProcess(), QString("sleep"));
            act(what);
            QCOMPARE(js("dialog.open").toBool(), true);
            js("page.closePane(page.current)"); // as if it had ended by itself
            QTRY_COMPARE(tabs(), 2);
            key(Qt::Key_Return); // cleanup() looks for errors
            QTest::qWait(30);
            QCOMPARE(tabs(), 2);
        }
        set("confirm-close", false);
        // A pinned tab comes back among the pinned ones
        set("undo-timeout", 5);
        act("goto_tab:2");
        act("pin_tab");
        act("goto_tab:1");
        act("close_tab");
        act("new_tab");
        act("new_tab");
        act("goto_tab:3");
        act("pin_tab");
        act("reopen_tab");
        QCOMPARE(js("page.pinned").toBool(), true);
        QCOMPARE(js("outline().tabs.map((t, i) => tabModel.get(i).page.pinned ? 'p' : '-').join('')").toString(), QString("pp--"));
        m_cfg->unset("undo-timeout");
    }
    void floatsAreNotTiles()
    {
        TerminalView *left = term();
        act("split_right");
        TerminalView *right = term();
        act("new_float");
        TerminalView *lifted = term();
        // Its size, not a divider somewhere below
        const double wide = js("page.current.width").toDouble(), ratio = js("page.tree.ratio").toDouble();
        act("resize_split:right,60");
        QVERIFY(js("page.current.width").toDouble() > wide + 40);
        QCOMPARE(js("page.tree.ratio").toDouble(), ratio);
        // Beside everything, so that it would be the nearest on that side
        js("page.floats[0].x = 0.7; page.floats[0].w = 0.3; page.relayout(); page.focusPane(page.order(page.tree)[1])");
        act("swap_pane:right");
        QCOMPARE(term(), right);
        act("swap_pane:left");
        QCOMPARE(js("page.order(page.tree)[0].term").value<TerminalView *>(), right);
        QCOMPARE(js("page.order(page.tree)[1].term").value<TerminalView *>(), left);
        act("toggle_floats");
        QCOMPARE(js("page.floatsShown").toBool(), false);
        for (const char *way : {"left", "right", "up", "down", "right"}) act(QString("focus_%1").arg(way));
        QCOMPARE(js("page.floatsShown").toBool(), false);
        QVERIFY(term() != lifted);
    }
    void hiddenTabsOutliveTheOthers()
    {
        act("new_tab");
        QPointer<TerminalView> hidden(term());
        act("bury_tab");
        QCOMPARE(tabs(), 1);
        act("close_tab");
        QTest::qWait(60);
        QCOMPARE(m_app->windows().size(), 1);
        QVERIFY(hidden);
        QCOMPARE(term(), hidden.data());
    }
    void pinnedAndHiddenComesBack()
    {
        for (const bool pinned : {true, false})
            for (const bool byItself : {true, false}) {
                while (tabs() > 1) { act("goto_tab:2"); act("close_tab"); QTRY_VERIFY(term() && term()->hasActiveFocus()); }
                if (js("page.pinned").toBool()) js("setPinned(0, false)");
                js("page.customTitle = 'keep'");
                if (pinned) js("setPinned(0, true)");
                QPointer<TerminalView> hidden(term());
                if (byItself) act("run:sleep 0.4"); else act("new_tab");
                act("goto_tab:1");
                act("bury_tab");
                QCOMPARE(tabs(), 1);
                QVERIFY(term() != hidden);
                if (!byItself) act("close_tab");
                QTRY_COMPARE(term(), hidden.data());
                QCOMPARE(tabs(), 1);
                QCOMPARE(js("buried.length").toInt(), 0);
                QCOMPARE(js("page.customTitle").toString(), QString("keep"));
                QTRY_VERIFY(term()->hasActiveFocus());
                act("new_tab");
                QCOMPARE(tabs(), 2);
            }
    }
    // Whatever ends or begins meanwhile: the rest of what is typed goes where it began.
    void typingStaysWhereItBegan()
    {
        for (int i = 0; i < 4; ++i) act("new_tab");
        act("goto_tab:4");
        QPointer<TerminalView> front(term());
        const auto endOne = [&](int i) {
            const int before = tabs();
            js(QString("shut(tabModel.get(%1).page)").arg(i));
            QTRY_COMPARE(tabs(), before - 1);
            QTest::qWait(50);
            QCOMPARE(term(), front.data());
        };
        // Find, before and behind the one in front
        act("search");
        type("fo");
        endOne(1);
        type("nt");
        endOne(3);
        type("size");
        QCOMPARE(js("search.open").toBool(), true);
        QCOMPARE(js("search.children.length > 0 && activeFocusItem.text").toString(), QString("fontsize"));
        key(Qt::Key_Escape);
        QVERIFY(front->hasActiveFocus());
        // A color
        act("new_tab");
        act("goto_tab:3");
        act("pick_text_color");
        type("12");
        endOne(0);
        QCOMPARE(js("colors.open").toBool(), true);
        type("3456");
        QCOMPARE(m_cfg->color("text"), QColor("#123456"));
        key(Qt::Key_Escape);
        QVERIFY(!m_cfg->isSet("text-color"));
        QVERIFY(front->hasActiveFocus());
        // The name of a tab
        act("rename_tab");
        type("ab");
        endOne(0);
        type("cd");
        key(Qt::Key_Return);
        QCOMPARE(js("page.title").toString(), QString("abcd"));
        // A split that ends beside the one in front
        act("split_right");
        auto *left = js("page.panes[0]").value<QObject *>();
        front = term();
        act("search");
        type("spl");
        QMetaObject::invokeMethod(js("page").value<QObject *>(), "closePane", Q_ARG(QVariant, QVariant::fromValue(left)));
        QTest::qWait(50);
        QCOMPARE(panes(), 1);
        type("it");
        QCOMPARE(js("activeFocusItem.text").toString(), QString("split"));
        key(Qt::Key_Escape);
        QVERIFY(front->hasActiveFocus());
        // The tab in front ends while somebody looks for a setting
        act("close_other_tabs");
        QTRY_COMPARE(tabs(), 1);
        act("new_tab");
        act("settings");
        js("settings.find('')");
        type("cur");
        js("shut(page)");
        QTRY_COMPARE(term(), front.data());
        QTest::qWait(50);
        type("sor");
        QCOMPARE(js("activeFocusItem.text").toString(), QString("cursor"));
        js("settings.hide()");
        QTRY_VERIFY(front->hasActiveFocus());
        // And in the moment in which they open. They were not there yet for whoever looked, and what one typed went to the terminal: seen on a slow computer (29 December 2026).
        act("new_tab");
        QTRY_COMPARE(js("settings.shown").toDouble(), 0.0); // all of the way out
        js("settings.show()"); js("settings.find('')"); js("shut(page)");
        QTRY_COMPARE(term(), front.data());
        type("quick");
        QCOMPARE(js("activeFocusItem.text").toString(), QString("quick"));
        js("settings.hide()");
        QTRY_VERIFY(front->hasActiveFocus());
        QTest::qWait(100);
        QVERIFY2(front->screenText().trimmed().isEmpty(), qPrintable(front->screenText()));
    }
    void newOnesBehindAPanel()
    {
        const auto quiet = [&] { type("test"); QTest::qWait(120); for (const QVariant &v : js("allPanes().map(p => p.term.screenText())").toList()) if (v.toString().contains("test")) return false; return true; };
        act("tab_overview");
        QCOMPARE(js("overview.open").toBool(), true);
        newTabKey();
        QCOMPARE(tabs(), 2);
        QCOMPARE(js("overview.open").toBool(), true);
        QVERIFY(!term()->hasActiveFocus());
        QVERIFY(quiet());
        key(Qt::Key_Escape);
        QTRY_VERIFY(term()->hasActiveFocus());
        QCOMPARE(current(), 1);
        print("# Sample\r\n");
        term()->selectAll();
        act("read");
        for (const char *what : {"split_right", "new_float"}) {
            const int before = panes();
            act(what);
            QCOMPARE(panes(), before + 1);
            QCOMPARE(js("reader.open").toBool(), true);
            QVERIFY(!term()->hasActiveFocus());
            QVERIFY(quiet());
        }
        key(Qt::Key_Escape);
        QTRY_VERIFY(term()->hasActiveFocus());
        QCOMPARE(js("page.panes.indexOf(page.current)").toInt(), 2);
    }
    void theActiveTabIsMarked()
    {
        const auto fine = [&](const char *what) {
            QTest::qWait(30);
            const bool ok = js("strip.marked").toInt() == current() && js("strip.rowAt(strip.marked).page === page").toBool();
            if (!ok) qWarning("%s: %d is marked, %d is active", what, js("strip.marked").toInt(), current());
            return ok;
        };
        for (int i = 0; i < 6; ++i) act("new_tab");
        act("goto_tab:4");
        QVERIFY(fine("chosen"));
        for (const char *s : {"shut(tabModel.get(0).page)", "shut(tabModel.get(tabModel.count - 1).page)", "moveTab(0, 3)", "moveTab(3, 0)", "moveTab(current, 0)", "moveTab(0, 2)", "setPinned(3, true)", "addPage(0).open('', 'cat')",
                 "closeTab(0)", "reopenTab()", "bury()", "unbury(buried[0])", "shut(tabModel.get(0).page)", "shut(tabModel.get(0).page)"}) {
            js(s);
            QVERIFY(fine(s));
        }
    }
    void hiddenTabsAreNotChosen()
    {
        for (const bool closed : {false, true}) {
            set("undo-timeout", 5);
            while (tabs() < 4) act("new_tab");
            for (int i = 0; i < 4; ++i) js(QString("tabModel.get(%1).page.customTitle = '%2'").arg(i).arg(QChar('A' + i)));
            act("goto_tab:2");
            act("choose_tabs");
            act(closed ? "close_tab" : "bury_tab");
            act("choose_tabs:none");
            if (closed) act("reopen_tab"); else js("unbury(buried[0])");
            QCOMPARE(js("chosenPages().length").toInt(), 0);
            QCOMPARE(js("page.customTitle").toString(), QString("B"));
            act("goto_tab:1");
            js("chooseTab([0, 1, 2, 3].find(i => tabModel.get(i).page.customTitle === 'C'), false)");
            QCOMPARE(js("chosenPages().map(p => p.customTitle).join()").toString(), QString("A,C"));
            act("choose_tabs:none");
        }
        // One that is left of two is not several
        act("goto_tab:1");
        js("chooseTab(1, false)");
        act("bury_tab");
        QCOMPARE(js("chosenPages().length").toInt(), 0);
        m_cfg->unset("undo-timeout");
    }
    void renamingAPinnedTab()
    {
        act("new_tab");
        act("rename_tab");
        QTest::qWait(250);
        type("abc");
        key(Qt::Key_Return);
        js("setPinned(1, true)");
        act("goto_tab:1");
        QTest::qWait(250);
        const double pinned = js("strip.rowAt(0).width").toDouble();
        QVERIFY(pinned < 60);
        for (const Qt::Key end : {Qt::Key_Return, Qt::Key_Escape}) {
            act("rename_tab");
            QTest::qWait(250);
            type("xyz");
            QCOMPARE(js("activeFocusItem.text").toString(), QString("xyz"));
            QVERIFY2(js("activeFocusItem.width").toDouble() > 100, qPrintable(js("activeFocusItem.width").toString()));
            key(end);
            QTest::qWait(250);
            QCOMPARE(js("strip.rowAt(0).width").toDouble(), pinned);
            QCOMPARE(js("page.customTitle").toString(), QString("xyz"));
        }
        // With so many that each is small
        for (int i = 0; i < 18; ++i) act("new_tab");
        act("rename_tab");
        QTest::qWait(250);
        QVERIFY(js("activeFocusItem.width").toDouble() > 100);
        const QPointF at = m_win->activeFocusItem()->mapToItem(nullptr, QPointF(m_win->activeFocusItem()->width(), 0));
        QVERIFY2(at.x() <= m_win->width(), qPrintable(QString::number(at.x())));
        key(Qt::Key_Escape);
        set("tab-position", "left");
        set("tab-expand", "never");
        act("rename_tab");
        QTest::qWait(300);
        QVERIFY(js("activeFocusItem.width").toDouble() > 60);
        key(Qt::Key_Escape);
        m_cfg->unset("tab-expand");
    }
    void codeIsShownAsItStands()
    {
        const auto document = [&] { return m_win->findChild<QObject *>("words")->property("textDocument").value<QQuickTextDocument *>()->textDocument(); };
        const auto read = [&](const QString &text) {
            js("reader.show(" + QString::fromUtf8(QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact)) + "[0])");
            return document()->toPlainText();
        };
        QCOMPARE(read("# Example\n\n~~~js\nif(a<b) { }\nif(a < b) { }\n~~~\n"), QString("Example\nif(a<b) { }\nif(a < b) { }"));
        QCOMPARE(read("```\n<div>hello</div> ~ ![x](y)\n```\n"), QString("<div>hello</div> ~ ![x](y)"));
        QCOMPARE(read("The tag `<a>` and ``<b> ` ~`` but <c>\n"), QString("The tag <a> and <b> ` ~ but <c>"));
        QCOMPARE(read("````\n```\n<x>\n````\n"), QString("```\n<x>"));
        // Nothing gets out by looking like code. Every one of these was once a picture somewhere.
        const QString image = "<img src=http://127.0.0.1:9/y.png>", mark = "![x](http://127.0.0.1:9/x.png)";
        for (const QString &bad : {image, mark}) {
            QStringList l = {"%1", "\\`%1`", "\\%1", "a ` b\nc ` %1 ` d", "# a ` b\nc ` %1 ` d", "# a ` b\n%1\nc ` d", "|a|b|\n|---|---|\n| ` %1 | ` |", "|a|b|\n|---|---|\n| ` | %1 | ` |", "- a\n  ```\n%1\n```",
                "  ```\n```\n%1\n```", "- a\n  ```\nfoo\n```\n```\n%1\n```", "> ```\n%1\n> ```", "> ```\n> x\n```\n```\n%1", "```\n```\n%1", "~~~\n```\n~~~\n%1\n```", "``` a`b\n%1\n```", "```\n    ```\n```\n%1", "`` a ` %1 ` b",
                "1. ```\n%1\n```\n%1", "`a\n\n%1`", "```a```\n%1", "~~~~\n~~~\n~~~~\n%1", "[a]: x '`\n%1 `'", "<a `> %1 `", "* `\n* %1 `", "\t```\n%1\n\t```", "a\\\\`%1`", "` %1 ``", "`` %1 `", "`%1", "` a `` b ` c ` %1 ``"};
            for (const QString &t : l) {
                read(t.arg(bad));
                QVERIFY2(!document()->toHtml().contains("<img"), qPrintable(t));
                for (QTextBlock b = document()->begin(); b.isValid(); b = b.next())
                    for (auto it = b.begin(); !it.atEnd(); ++it) QVERIFY2(!it.fragment().charFormat().isImageFormat(), qPrintable(t));
            }
        }
        js("reader.hide()");
    }
    void quotedBlanksStay()
    {
        print("name,size\r\n\"  text  \",3\r\n\"ab  cd\",4\r\n\"   \" ,5\r\n  padded , 6\r\n");
        term()->selectAll();
        act("read");
        QCOMPARE(js("reader.table(term.selectedText()).map(r => r[0]).join('|')").toString(), QString("name|  text  |ab  cd|   |padded"));
        const QString shown = m_win->findChild<QObject *>("words")->property("textDocument").value<QQuickTextDocument *>()->textDocument()->toPlainText();
        QVERIFY2(shown.contains("\n  text  \n3\nab  cd\n4\n   \n5\npadded\n6"), qPrintable(shown));
        js("reader.hide()");
    }
    void ringAroundTheCursor()
    {
        print("\x1b[2J\x1b[H");
        const auto ring = [&] {
            for (QQuickItem *i : js("page.current").value<QQuickItem *>()->childItems()) if (i->property("cx").isValid()) return QPointF(i->property("cx").toDouble(), i->property("cy").toDouble());
            return QPointF();
        };
        for (const double zoom : {0., 20.}) {
            if (zoom) term()->setProperty("fontSize", zoom);
            for (const char *to : {"\x1b[3;9H", "\x1b[8;21H"}) {
                print(to);
                QTest::qWait(30);
                term()->drawnForTest(0, 0);
                act("find_cursor");
                const QPointF want = term()->mapToItem(js("page.current").value<QQuickItem *>(), term()->property("cursorRect").toRectF().center());
                QVERIFY(want.x() > 50);
                QVERIFY2((ring() - want).manhattanLength() < 2, qPrintable(QString("%1,%2 for %3,%4").arg(ring().x()).arg(ring().y()).arg(want.x()).arg(want.y())));
            }
        }
        act("reset_font");
    }
    void keysOfAProfile()
    {
        QDir().mkpath(m_dir.filePath("profiles"));
        for (const auto &[name, text] : {std::pair("swapped", "key-remap = alt=ctrl\nkeybind = ctrl+shift+y=new_local_tab\n"), {"other", "key-remap = ctrl=alt\nkeybind = ctrl+shift+y=new_local_tab\n"}}) {
            QFile f(m_dir.filePath(QString("profiles/%1.conf").arg(name)));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
        }
        const auto sent = [&] { QSignalSpy typed(term(), &TerminalView::typed); key(Qt::Key_B, Qt::AltModifier); return typed.value(0).value(0).toByteArray(); };
        const QByteArray alone = sent(); // Escape and b, or on a Mac what Option makes of it
        QVERIFY(alone.endsWith('b'));
        act("set_profile:swapped");
        QCOMPARE(sent(), QByteArray("\x02"));
        key(Qt::Key_Y, Qt::AltModifier | Qt::ShiftModifier);
        QCOMPARE(tabs(), 2);
        act("set_profile:other");
        key(Qt::Key_Y, kCtrl | Qt::ShiftModifier);
        QCOMPARE(tabs(), 2);
        QCOMPARE(sent(), alone);
        act("goto_tab:1");
        QCOMPARE(sent(), QByteArray("\x02"));
        act("tab_overview"); // belongs to no profile
        newTabKey();
        QCOMPARE(tabs(), 3);
        key(Qt::Key_Escape);
        QTRY_VERIFY(term()->hasActiveFocus());
    }
    void colorsAndTheirTheme()
    {
        QDir().mkpath(m_dir.filePath("profiles"));
        QFile f(m_dir.filePath("profiles/tinted.conf"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("theme = dracula\n");
        f.close();
        Config *own = m_cfg->profile("tinted");
        QVERIFY(own != m_cfg.get());
        set("theme", "dracula");
        // Another one was looked at in the settings, and has nothing to do with this
        act("settings");
        js("settings.edit('tinted')");
        js("settings.hide()");
        for (const char *which : {"text", "screen"})
            for (const bool keep : {false, true}) {
                act(QString("pick_%1_color").arg(which));
                type("123456");
                key(keep ? Qt::Key_Return : Qt::Key_Escape);
                m_cfg->reload();
                own->reload();
                QCOMPARE(m_cfg->isSet(QString(which) + "-color"), keep);
                QCOMPARE(m_cfg->value("theme").toString(), QString(keep ? "auto" : "dracula"));
                QVERIFY(!own->isSet(QString(which) + "-color"));
                QCOMPARE(own->value("theme").toString(), QString("dracula"));
                m_cfg->unset(QString(which) + "-color");
                set("theme", "dracula");
            }
        // From the settings, of either one, with a color that was there or without
        for (Config *c : {m_cfg.get(), own})
            for (const bool had : {false, true}) {
                if (had) { c->set("text-color", "#abcdef"); }
                js(c == own ? "settings.edit('tinted')" : "settings.edit('')");
                act("settings");
                js("settings.find('text-color')");
                QTest::qWait(300);
                QQuickItem *swatch = nullptr;
                QList<QQuickItem *> all{js("settings").value<QQuickItem *>()};
                while (!all.isEmpty() && !swatch) { QQuickItem *i = all.takeFirst(); if (i->isVisible()) { if (i->property("which").toString() == "text") swatch = i; all += i->childItems(); } }
                QVERIFY(swatch);
                QTest::mouseClick(m_win, Qt::LeftButton, {}, swatch->mapToScene(QPointF(swatch->width() / 2, swatch->height() / 2)).toPoint());
                QTest::qWait(30);
                QCOMPARE(js("colors.open").toBool(), true);
                type("345678");
                QCOMPARE(c->value("theme").toString(), QString("auto"));
                key(Qt::Key_Escape);
                c->reload();
                QCOMPARE(c->value("theme").toString(), QString("dracula"));
                QCOMPARE(c->isSet("text-color"), had);
                if (had) QCOMPARE(c->color("text"), QColor("#abcdef"));
                c->unset("text-color");
                js("settings.edit('')");
                js("settings.hide()");
            }
        m_cfg->unset("theme");
    }
    void colorsGoWhereTheyBelong()
    {
        QDir().mkpath(m_dir.filePath("profiles"));
        QFile f(m_dir.filePath("profiles/lab.conf"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        Config *lab = m_cfg->profile("lab");
        QVERIFY(lab && lab != m_cfg.get());
        act("settings");
        js("settings.edit('lab')");
        js("pickOption('cursor-color', 'Cursor', '#ffffff', null, settings.target)");
        js("colors.take(Qt.color('#345678')); colors.send(); colors.close(true)");
        QVERIFY(lab->isSet("cursor-color") && !m_cfg->isSet("cursor-color"));
        lab->unset("cursor-color");
        js("settings.edit('')");
        js("settings.hide()");
        // Changing one's mind leaves no trace
        set("theme", "dracula");
        act("pick_text_color");
        key(Qt::Key_Escape);
        QVERIFY(!m_cfg->isSet("text-color"));
        QCOMPARE(m_cfg->value("theme").toString(), QString("dracula"));
        QVERIFY(term()->hasActiveFocus()); // and the keyboard is back
        act("pick_text_color");
        js("colors.send()");
        QVERIFY(m_cfg->isSet("text-color"));
        js("colors.close(false)");
        QVERIFY(!m_cfg->isSet("text-color"));
        QCOMPARE(m_cfg->value("theme").toString(), QString("dracula"));
        m_cfg->unset("theme");
    }
    void panelsAndTabs()
    {
        // Find belongs to a pane, and goes with it
        act("split_right");
        act("search:foo");
        act("close_pane");
        QTRY_COMPARE(js("search.open").toBool(), false);
        act("search");
        QCOMPARE(js("search.open").toBool(), true);
        key(Qt::Key_Escape);
        // What covers the terminal does not stay when another tab comes
        type("example");
        QTRY_VERIFY(term()->frames() > 0);
        act("new_tab");
        act("goto_tab:1");
        act("instant_replay");
        QCOMPARE(js("replay.open").toBool(), true);
        act("next_tab");
        QCOMPARE(js("replay.open").toBool(), false);
        act("command_palette");
        act("next_tab");
        QCOMPARE(js("palette.open").toBool(), false);
        // Between two of a group
        set("tab-new-position", "current");
        act("goto_tab:1"); act("group_tab:g");
        act("goto_tab:2"); act("group_tab:g");
        act("goto_tab:1");
        act("new_tab");
        QCOMPARE(js("outline().tabs.map(t => t.group).join()").toString(), QString("g,g,g"));
        m_cfg->unset("tab-new-position");
        // Joining a folded one opens it
        act("new_tab");
        js("tabModel.get(3).page.group = ''; ++groupStamp");
        act("goto_tab:4");
        act("fold_group:g");
        QCOMPARE(js("folded.length").toInt(), 1);
        act("group_tab:g");
        QCOMPARE(js("folded.length").toInt(), 0);
    }
    void notesAreShared()
    {
        const QString file = QFileInfo(App::sessionFile()).absolutePath() + "/notes.txt";
        QFile::remove(file);
        QCOMPARE(m_app->notes(), QString());
        m_app->setNotes("alpha");
        QCOMPARE(m_app->notes(), QString("alpha")); // another window sees it at once
        auto disk = [&] { QFile f(file); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        QTRY_COMPARE(disk(), QString("alpha"));
        m_app->setNotes("alpha\nbeta");
        { QFile f(file); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("alpha\nfrom elsewhere\n"); }
        QTRY_COMPARE(disk(), QString("alpha\nbeta\nfrom elsewhere"));
        QFile::remove(file);
    }
    void recordingsBeginAgain()
    {
        QFile f(m_dir.filePath("sizes.cast"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{\"version\":2,\"width\":80,\"height\":24}\n[0,\"o\",\"abcde1234567890\"]\n[20,\"r\",\"10x8\"]\n[30,\"o\",\"!\"]\n");
        f.close();
        act("play_recording:" + f.fileName());
        js("replay.go(2)");
        QTRY_COMPARE(js("replay.view.gridSize.width").toInt(), 10);
        js("replay.go(0)");
        QTRY_COMPARE(js("replay.view.gridSize.width").toInt(), 80);
        js("replay.hide()");
        // Two in the same second
        type("some text");
        QTRY_VERIFY(term()->frames() > 0);
        const QString a = term()->saveRecording(), b = term()->saveRecording();
        QVERIFY(a != b && QFileInfo(a).size() > 0 && QFileInfo(b).size() > 0);
    }
    void tabsFindTheirPlaces()
    {
        // The window shrinks while tabs are on their way, as a tiling desktop does when one is dragged out
        const QSize size = m_win->size();
        m_win->resize(1280, 700);
        for (int i = 0; i < 4; ++i) act("new_tab");
        QTest::qWait(250);
        auto placed = [&] {
            double x = 0;
            for (int i = 0; i < tabs(); ++i) {
                auto *t = js(QString("strip.rowAt(%1)").arg(i)).value<QQuickItem *>();
                if (!t || std::abs(t->x() - x) > 1) return false;
                x += t->width();
            }
            return true;
        };
        QTRY_VERIFY(placed());
        js("pagesToNewWindow([tabModel.get(0).page])");
        QTest::qWait(40);
        m_win->resize(640, 700);
        QTest::qWait(400);
        QCOMPARE(tabs(), 4);
        QTRY_VERIFY(placed());
        act("move_tab:1");
        QTest::qWait(30);
        m_win->resize(900, 700);
        QTest::qWait(400);
        QTRY_VERIFY(placed());
        auto *other = m_app->windows().last().value<QQuickWindow *>();
        other->setProperty("closing", true);
        other->close();
        m_win->resize(size);
    }
    void tabsAreDraggedOut()
    {
        act("new_tab");
        TerminalView *t = term();
        const QPoint second(260, 14);
        drag(second, QPoint(500, 60)); // a little beside the bar is still the bar
        QCOMPARE(tabs(), 2);
        const auto before = m_app->windows().size();
        act("goto_tab:2");
        drag(second, QPoint(500, 300));
        QTRY_COMPARE(m_app->windows().size(), before + 1);
        QCOMPARE(tabs(), 1);
        QVERIFY(t->window() != m_win); // the pane itself went, with its program
        // Another tab comes to the front while one is held: the held one goes
        act("new_tab");
        TerminalView *held = term();
        moveMouse(second);
        QTest::mousePress(m_win, Qt::LeftButton, {}, second);
        for (int i = 1; i <= 8; ++i) moveMouse(second + QPoint(0, 36) * i);
        act("goto_tab:1");
        TerminalView *stays = term();
        QTest::mouseRelease(m_win, Qt::LeftButton, {}, second + QPoint(0, 288));
        QTRY_VERIFY(held->window() != m_win);
        QCOMPARE(stays->window(), m_win);
        held->window()->setProperty("closing", true);
        held->window()->close();
        auto *other = m_app->windows().last().value<QQuickWindow *>();
        other->setProperty("closing", true);
        other->close();
    }
    void tabsAreDroppedElsewhere()
    {
        const auto drop = [&](QQuickWindow *on, QPoint at, const QByteArray &what) {
            QMimeData mime;
            mime.setData("application/x-axeterm-tab", what);
            QDragEnterEvent in(at, Qt::MoveAction, &mime, Qt::LeftButton, {});
            QCoreApplication::sendEvent(on, &in);
            if (!in.isAccepted()) return false;
            QDropEvent d(at, Qt::MoveAction, &mime, Qt::LeftButton, {});
            QCoreApplication::sendEvent(on, &d);
            return d.isAccepted() && d.dropAction() == Qt::MoveAction;
        };
        const auto tab = [&](const QStringList &panes) { return QJsonDocument(QJsonObject{{"process", qint64(QCoreApplication::applicationPid())}, {"address", App::ownSocket()}, {"panes", QJsonArray::fromStringList(panes)}}).toJson(); };
        const auto order = [&] { return js("inBar().map(p => p.customTitle).join(' ')").toString(); };
        js("page.customTitle = 'a'");
        for (const char *n : {"b", "c", "d"}) { act("new_tab"); js(QString("page.customTitle = '%1'").arg(n)); }
        const auto pane = [&](const QString &title) { return js("inBar().find(p => p.customTitle === '" + title + "').current.term.paneId").toString(); };
        const QString b = pane("b"), c = pane("c"), d = pane("d"), a = pane("a");
        QQuickWindow *first = m_win;
        m_app->newWindow();
        QQuickWindow *second = m_win = m_app->windows().last().value<QQuickWindow *>();
        QVERIFY(m_win != first && QTest::qWaitForWindowExposed(m_win));
        js("page.customTitle = 'x'");
        act("new_tab"); js("page.customTitle = 'y'");
        QTest::qWait(300);
        // On the bar it goes where it is dropped, on the window to the end
        const QPoint between = js("(() => { const r = strip.rowAt(1); const p = r.mapToItem(null, 4, 8); return Qt.point(p.x, p.y) })()").toPoint();
        QVERIFY(drop(second, between, tab({b})));
        QTRY_COMPARE(order(), QString("x b y"));
        QCOMPARE(term()->paneId(), b);
        QVERIFY(drop(second, QPoint(500, 400), tab({c, d})));
        QTRY_COMPARE(order(), QString("x b y c d"));
        // Its own window: another place in the bar, or a window of its own
        QTest::qWait(300);
        QVERIFY(drop(second, js("(() => { const r = strip.rowAt(0); const p = r.mapToItem(null, 4, 8); return Qt.point(p.x, p.y) })()").toPoint(), tab({d})));
        QTRY_COMPARE(order(), QString("d x b y c"));
        const auto before = m_app->windows().size();
        QVERIFY(drop(second, QPoint(500, 400), tab({c})));
        QTRY_COMPARE(m_app->windows().size(), before + 1);
        QCOMPARE(order(), QString("d x b y"));
        // What others drop here is not trusted
        for (const char *junk : {"", "{}", "[]", "null", "{\"panes\":\"x\"}", "{\"panes\":[7,null,{}]}", "{\"panes\":[\"nobody\"],\"process\":1,\"address\":\"/etc/passwd\"}"}) {
            drop(second, QPoint(500, 400), junk);
            QTest::qWait(20);
            QCOMPARE(order(), QString("d x b y"));
        }
        // With its last tab the other window goes
        const auto left = m_app->windows().size();
        QVERIFY(drop(second, QPoint(500, 400), tab({a})));
        QTRY_COMPARE(m_app->windows().size(), left - 1);
        QCOMPARE(order(), QString("d x b y a"));
        // Out of the window, and nobody takes it
        const QPoint at = js("(() => { const r = strip.rowAt(1); const p = r.mapToItem(null, 30, 8); return Qt.point(p.x, p.y) })()").toPoint();
        QTest::qWait(300);
        QTest::mousePress(m_win, Qt::LeftButton, {}, at);
        for (int y = at.y(); y < m_win->height() + 60; y += 40) moveMouse({at.x(), y});
        QTRY_COMPARE(m_app->windows().size(), left);
        QCOMPARE(order(), QString("d b y a"));
        QCOMPARE(js("carrying").toBool(), false);
        QTest::mouseRelease(m_win, Qt::LeftButton, {}, QPoint(at.x(), 300));
        QTest::qWait(50);
        QCOMPARE(m_app->windows().size(), left);
        for (const QVariant &v : m_app->windows()) if (auto *w = v.value<QQuickWindow *>(); w != second) { w->setProperty("closing", true); w->close(); }
    }
    void whatDeadProgramsLeaveBehind()
    {
        print("\x1b[?1003h\x1b[?1006h\x1b]9;4;1;40\x07");
        QTRY_COMPARE(term()->progress(), 40);
        QVERIFY(term()->inspect()["modes"].toString().contains("mouse"));
        print("\x1b]133;A\x07$ \x1b]133;B\x07");
        QVERIFY(!term()->inspect()["modes"].toString().contains("mouse"));
    }
    void tabsInTheOrderOfUse()
    {
        act("new_tab"); QTest::qWait(3);
        act("new_tab"); QTest::qWait(3);
        act("goto_tab:1"); QTest::qWait(3); // used: 1, 3, 2
        m_cfg->flush();
        QFile f(m_cfg->path());
        QVERIFY(f.open(QIODevice::ReadWrite));
        const QByteArray before = f.readAll();
        f.write("keybind = ctrl+tab=switch_tab\n");
        f.close();
        m_cfg->reload();
        QTest::keyPress(m_win, Qt::Key_Tab, kCtrl); // a click would let go of Ctrl as well
        QCOMPARE(js("overview.open").toBool(), true);
        QCOMPARE(js("overview.at").toInt(), 2);
        QCOMPARE(js("overview.opacity").toDouble(), 0.0);
        QCOMPARE(current(), 0);
        QTest::keyRelease(m_win, Qt::Key_Control);
        QCOMPARE(current(), 2);
        QCOMPARE(js("overview.open").toBool(), false);
        QTRY_VERIFY(term()->hasActiveFocus());
        QTest::qWait(3);
        act("switch_tab"); act("switch_tab"); // 3, 1, 2
        QCOMPARE(js("overview.at").toInt(), 1);
        QTRY_COMPARE(js("overview.opacity").toDouble(), 1.0);
        act("switch_tab:back");
        QCOMPARE(js("overview.at").toInt(), 0);
        key(Qt::Key_Escape);
        QCOMPARE(current(), 2);
        m_cfg->flush();
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(before);
        f.close();
        m_cfg->reload();
    }
    void runsAndNotes()
    {
        print("\x1b]133;A\x07$ \x1b]133;B\x07" "echo hi\r\n\x1b]133;C\x07hi ```\r\nthere\r\n\x1b]133;D;0\x07\x1b]133;A\x07$ \x1b]133;B\x07");
        act("copy_last_run");
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("$ echo hi\nhi ```\nthere"));
        act("copy_last_run:markdown");
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("````console\n$ echo hi\nhi ```\nthere\n````\n"));
        act("annotate:look here");
        for (int i = 0; i < 60; ++i) print("line\r\n");
        act("set_mark");
        for (int i = 0; i < 60; ++i) print("line\r\n");
        QTest::qWait(50);
        act("previous_note"); // past the mark without words
        QTRY_VERIFY(term()->noteAt(0) == "look here" || term()->noteAt(1) == "look here");
        act("lock_size");
        QCOMPARE(m_win->minimumWidth(), m_win->width());
        QCOMPARE(m_win->maximumHeight(), m_win->height());
        act("lock_size");
        QCOMPARE(m_win->minimumWidth(), 200);
        QSignalSpy told(term(), &TerminalView::notification);
        set("ignore-notifications", "^build");
        print("\x1b]777;notify;Build done;ok\x07\x1b]777;notify;Other;ok\x07");
        QTRY_COMPARE(told.size(), 1);
        QCOMPARE(told[0][0].toString(), QString("Other"));
        m_cfg->unset("ignore-notifications");
        set("resize-overlay-position", "bottom-right");
        set("window-padding-color", "background");
        set("background-opacity-cells", true);
        print("\x1b[44mcolored\x1b[0m\r\n");
        QTest::qWait(30);
        for (const char *k : {"resize-overlay-position", "window-padding-color", "background-opacity-cells"}) m_cfg->unset(k);
    }
    void theActiveTabOfOldLayouts()
    {
        const QByteArray gone = "null", bad = "{\"title\":\"x\"}";
        const auto tab = [](const char *name) { return QByteArray("{\"title\":\"") + name + "\",\"tree\":{\"cwd\":\"/\"}}"; };
        const auto opened = [&](const QList<QByteArray> &l, int current) {
            m_app->newWindow("", "", QJsonDocument::fromJson("{\"current\":" + QByteArray::number(current) + ",\"tabs\":[" + l.join(',') + "]}").object().toVariantMap());
            auto *w = qobject_cast<QQuickWindow *>(QGuiApplication::topLevelWindows().last());
            const QString s = QQmlExpression(qmlContext(w), w, "tabModel.count + ' ' + page.customTitle").evaluate().toString();
            w->setProperty("closing", true);
            w->close();
            return s;
        };
        QCOMPARE(opened({tab("a"), tab("b"), gone, tab("focus"), tab("end")}, 3), QString("4 focus"));
        QCOMPARE(opened({gone, bad, tab("focus"), gone, tab("end")}, 2), QString("2 focus"));
        QCOMPARE(opened({tab("a"), tab("focus"), gone, tab("end")}, 1), QString("3 focus"));
        QCOMPARE(opened({tab("a"), gone, tab("end")}, 1).section(' ', 0, 0), QString("2")); // it was the one that is gone
        QCOMPARE(opened({tab("a"), gone}, 1), QString("1 a"));
        QCOMPARE(opened({tab("a"), tab("focus")}, 1), QString("2 focus"));
    }
    void arrangements()
    {
        qputenv("XDG_STATE_HOME", m_dir.path().toUtf8());
        act("split_right");
        act("save_arrangement:My ../work");
        QTRY_VERIFY2(m_app->arrangements().contains("My ../work"), qPrintable(m_app->arrangements().join('|'))); // others may have left some
        const auto before = QGuiApplication::topLevelWindows().size();
        act("restore_arrangement:My ../work");
        QCOMPARE(QGuiApplication::topLevelWindows().size(), before + 1);
        QQuickWindow *first = m_win;
        m_win = qobject_cast<QQuickWindow *>(QGuiApplication::topLevelWindows().last());
        QCOMPARE(panes(), 2);
        m_win->setProperty("closing", true);
        m_win->close();
        m_win = first;
        QVERIFY(!m_app->restoreArrangement("nothing"));
        // Every name is another one
        const QString longName(150, QChar(0x6f22));
        for (const QString &n : {QString("a+b"), QString("a=b"), QString("..."), longName + "1", longName + "2", QString("50% \"x\""), QString("/no/such-file"), QString("no/such-file")}) {
            js("page.customTitle = " + QString::fromUtf8(QJsonDocument(QJsonArray{n}).toJson(QJsonDocument::Compact)) + "[0]");
            act("save_arrangement:" + n);
            QTRY_COMPARE(js("toast.said").toString(), "Saved the window as " + n);
            QVERIFY(m_app->arrangements().contains(n));
        }
        for (const QString &n : {QString("a+b"), longName + "1", QString("/no/such-file"), QString("no/such-file")}) {
            QVERIFY(m_app->restoreArrangement(n));
            m_win = m_app->windows().last().value<QQuickWindow *>();
            QCOMPARE(js("page.title").toString(), n);
            m_win->setProperty("closing", true);
            m_win->close();
            m_win = first;
        }
        // And a file from anywhere, by its path
        const QString other = m_dir.filePath("elsewhere.json");
        QVERIFY(QFile::copy(QDir(QFileInfo(App::sessionFile()).absolutePath() + "/arrangements").entryInfoList({"a*b.json"}, QDir::Files).value(0).filePath(), other));
        QVERIFY(m_app->restoreArrangement(other));
        m_win = m_app->windows().last().value<QQuickWindow *>();
        m_win->setProperty("closing", true);
        m_win->close();
        m_win = first;
        act("save_arrangement:  ");
        QCOMPARE(js("toast.said").toString(), QString("It needs a name"));
        QDir(QFileInfo(App::sessionFile()).absolutePath() + "/arrangements").removeRecursively();
        QFile block(QFileInfo(App::sessionFile()).absolutePath() + "/arrangements");
        QVERIFY(block.open(QIODevice::WriteOnly));
        block.close();
        act("save_arrangement:x");
        QVERIFY(js("toast.said").toString().startsWith("Could not make the folder")); // and it says so
        block.remove();
    }
    void questionsTakeKeys()
    {
        const auto open = [&] { return js("dialog.open").toBool(); };
        const auto real = [&](bool careful) { js(QString("dialog.show('Close this tab?', 'Still running: sleep', 'Close', () => { page.customTitle = 'yes' }, %1)").arg(careful ? "true" : "false")); js("page.customTitle = 'no'"); };
        const auto said = [&] { return open() ? QString("open") : js("page.customTitle").toString(); };
        struct { bool careful; QList<int> keys; const char *then; } all[] = {
            {false, {Qt::Key_Return}, "yes"}, {false, {Qt::Key_Space}, "yes"}, {false, {Qt::Key_Y}, "yes"}, {false, {Qt::Key_N}, "no"}, {false, {Qt::Key_Escape}, "no"},
            {false, {Qt::Key_Left, Qt::Key_Return}, "no"}, {false, {Qt::Key_Left, Qt::Key_Right, Qt::Key_Enter}, "yes"}, {false, {Qt::Key_Tab, Qt::Key_Return}, "no"}, {false, {Qt::Key_Tab, Qt::Key_Tab, Qt::Key_Return}, "yes"},
            {false, {Qt::Key_X}, "open"},
            {true, {Qt::Key_Return}, "open"}, {true, {Qt::Key_Space}, "open"}, {true, {Qt::Key_Y}, "yes"}, {true, {Qt::Key_N}, "no"}, // Enter is what one presses without thinking
            {true, {Qt::Key_Right, Qt::Key_Return}, "yes"}, {true, {Qt::Key_Tab, Qt::Key_Return}, "yes"}, {true, {Qt::Key_Left, Qt::Key_Return}, "no"},
        };
        for (const auto &one : all) {
            real(one.careful);
            for (int k : one.keys) QTest::keyClick(m_win, Qt::Key(k));
            QVERIFY2(said() == one.then, qPrintable(QString("careful %1, keys %2: %3").arg(one.careful).arg(QVariant::fromValue(one.keys).toStringList().join(' '), said())));
            js("dialog.finish(false)");
        }
        js("page.customTitle = ''");
    }
    void softLettersOnAnyScreen()
    {
        QCOMPARE(js("effects.ratio").toDouble(), 1.0); // a screen at 100 %, where nothing has to be enlarged
        set("effects", true);
        for (const bool on : {true, false}) {
            set("soft-text", on);
            QCOMPARE(js("effects.softens").toDouble() > 0, on);
        }
        m_cfg->unset("soft-text");
        m_cfg->unset("effects");
    }
    void moreTabsThanRoom()
    {
        const auto wheel = [&](QPoint at, int notches) {
            for (int i = 0; i < qAbs(notches); ++i) {
                QWheelEvent e(at, m_win->mapToGlobal(at), {}, {0, notches < 0 ? 120 : -120}, Qt::NoButton, {}, Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(m_win, &e);
            }
            QTest::qWait(20);
        };
        const auto seen = [&](int i) { return js(QString("(() => { const t = strip.rowAt(%1), a = t.mapToItem(strip, 0, 0), l = strip.vertical ? a.y : a.x; return l >= 0 && l + 20 < (strip.vertical ? strip.height : strip.width) })()").arg(i)).toBool(); };
        for (const char *edge : {"left", "top", "right", "bottom"}) {
            set("tab-position", edge);
            while (tabs() < 30) act("new_tab");
            QTRY_VERIFY(js("strip.tabsMore").toDouble() > 100);
            const QPoint on = js("(() => { const p = strip.mapToItem(null, strip.vertical ? 12 : 200, strip.vertical ? 150 : 12); return Qt.point(p.x, p.y) })()").toPoint();
            act("goto_tab:1");
            QTRY_VERIFY(seen(0) && !seen(29));
            QTest::qWait(250);
            wheel(on, 3);
            QVERIFY2(js("strip.tabsAt").toDouble() > 100, edge);
            QCOMPARE(current(), 0); // looking is not going there
            wheel(on, 60);
            QVERIFY(seen(29) && !seen(0));
            QCOMPARE(js("strip.tabsAt").toDouble(), js("strip.tabsMore").toDouble()); // and no further
            wheel(on, -80);
            QVERIFY(seen(0) && !seen(29));
            QCOMPARE(js("strip.tabsAt").toDouble(), 0.0);
            // Whoever goes to a tab sees it
            act("goto_tab:30");
            QTRY_VERIFY(seen(29));
            act("goto_tab:2");
            QTRY_VERIFY(seen(1));
            // One that is dragged to the end takes the others along
            QTest::qWait(250);
            wheel(on, -80);
            const QPoint from = js("(() => { const t = strip.rowAt(1), p = t.mapToItem(null, 12, 12); return Qt.point(p.x, p.y) })()").toPoint();
            const QPoint end = js("(() => { const p = strip.mapToItem(null, strip.vertical ? 12 : strip.tabsRoom, strip.vertical ? strip.tabsRoom + 2 : 12); return Qt.point(p.x, p.y) })()").toPoint();
            js("page.customTitle = 'dragged'");
            QTest::mousePress(m_win, Qt::LeftButton, {}, from);
            moveMouse(from + QPoint(8, 8));
            moveMouse(from + (end - from) / 2);
            moveMouse(end);
            QTRY_VERIFY2(current() > 20, qPrintable(QString("%1: %2").arg(edge).arg(current())));
            QCOMPARE(js("page.customTitle").toString(), QString("dragged"));
            QTest::mouseRelease(m_win, Qt::LeftButton, {}, end);
            js("page.customTitle = ''");
            // With fewer of them there is nothing to scroll
            while (tabs() > 3) { js("shut(tabModel.get(tabModel.count - 1).page)"); QTest::qWait(2); }
            QTRY_COMPARE(js("strip.tabsMore").toDouble(), 0.0);
            QVERIFY(seen(0));
        }
        m_cfg->unset("tab-position");
    }
    void readsWhatIsThere()
    {
        const auto read = [&](const QByteArray &text) {
            term()->printForTest("\x1b[2J\x1b[H" + text);
            act("select_all");
            act("read");
            return js("reader.open ? JSON.stringify(reader.table(term.selectedText()) || 'none') : 'closed'").toString();
        };
        QCOMPARE(read("name,qty\r\n\"red,200 blue\",3\r\n\"green\",4\r\n"), QString("[[\"name\",\"qty\"],[\"red,200 blue\",\"3\"],[\"green\",\"4\"]]"));
        key(Qt::Key_Escape);
        QCOMPARE(read("name,qty\r\n\"red,200\r\nblue\",3\r\n\"green\",4\r\n"), QString("[[\"name\",\"qty\"],[\"red,200\\nblue\",\"3\"],[\"green\",\"4\"]]"));
        key(Qt::Key_Escape);
        QCOMPARE(read("name;qty\r\n\"red\r\n\r\n\"\"blue\"\"\";3\r\n"), QString("[[\"name\",\"qty\"],[\"red\\n\\n\\\"blue\\\"\",\"3\"]]"));
        key(Qt::Key_Escape);
        QCOMPARE(read("name,qty\r\n\"red,3\r\nblue,4\r\n"), QString("[[\"name\",\"qty\"],[\"\\\"red\",\"3\"],[\"blue\",\"4\"]]")); // a quote that nobody closes is a character
        key(Qt::Key_Escape);
        // Nothing but blanks
        set("copy-trim", false);
        term()->printForTest("\x1b[2J\x1b[HA    B\r\n");
        QCOMPARE(js("JSON.stringify(reader.table('    '))").toString(), QString("null"));
        js("reader.show('    ')");
        QVERIFY(!js("reader.open").toBool());
        QVERIFY(!js("toast.said").toString().isEmpty());
        m_cfg->unset("copy-trim");
    }
    void whatAServiceGetsAndGives()
    {
        QQmlComponent c(m_engine.get(), QUrl("qrc:/axeterm/ui/MacMenu.qml"));
        const std::unique_ptr<QObject> menus(c.create());
        QVERIFY2(menus, qPrintable(c.errorString()));
        const auto selected = [&] { QVariant s; return QMetaObject::invokeMethod(menus.get(), "selected", Q_RETURN_ARG(QVariant, s)) ? s.toString() : QString("?"); };
        QCOMPARE(selected(), QString());
        type("for a service");
        QTRY_VERIFY(term()->screenText().contains("for a service"));
        act("select_all");
        QCOMPARE(selected().trimmed(), QString("for a service"));
        QVERIFY(QMetaObject::invokeMethod(menus.get(), "insert", Q_ARG(QVariant, QString(" made of it"))));
        QTRY_VERIFY2(term()->screenText().contains("for a service made of it"), qPrintable(term()->screenText()));
    }
    void theLineThatWasChosen()
    {
        term()->printForTest("valve red\r\n" + QByteArray("xxx\r\n").repeated(120) + "valve blue, a valve\r\n" + QByteArray("yyy\r\n").repeated(80) + "valve red\r\n" + QByteArray("zzz\r\n").repeated(80));
        for (const char *how : {"search_all", "filter"}) for (int down = 0; down < 3; ++down) {
            act("scroll_bottom");
            act(how);
            type("valve");
            QTRY_VERIFY(js("palette.hits.length").toInt() >= 3);
            for (int i = 0; i < down; ++i) key(Qt::Key_Down);
            key(Qt::Key_Return);
            // 1: the last one; the line in the middle has two of them
            const QStringList index = down == 0 ? QStringList{"1"} : down == 1 ? QStringList{"2", "3"} : QStringList{"4"};
            QTRY_VERIFY2(index.contains(js("term.searchIndex").toString()), qPrintable(QString("%1, line %2: %3").arg(how).arg(down).arg(js("term.searchIndex").toString())));
            QTest::qWait(100);
            const QString seen = term()->visibleRows().join('\n');
            QCOMPARE(seen.contains("blue"), down == 1);
            if (down != 1) QCOMPARE(seen.contains("xxx"), down == 2); // the first line and the last one read the same
            key(Qt::Key_Escape);
        }
    }
    void hiddenTabsStayOutOfSight()
    {
        QQuickWindow *first = m_win;
        const auto closeThat = [&] { m_win->setProperty("closing", true); m_win->close(); m_win = first; };
        js("page.customTitle = 'active'");
        for (const char *title : {"under", "deeper"}) {
            act("new_tab"); act("split_right"); act("group_tab:work");
            js(QString("page.customTitle = '%1'").arg(title));
            act("bury_tab");
        }
        QCOMPARE(js("page.customTitle").toString(), QString("active"));
        const auto whole = [&] {
            QTRY_VERIFY(js("page.parent.width").toDouble() > 100); // it has just been opened
            QCOMPARE(tabs(), 1);
            QCOMPARE(js("page.customTitle").toString(), QString("active"));
            QCOMPARE(js("buried.map(p => p.customTitle + p.panes.length + p.group).join()").toString(), QString("under2work,deeper2work"));
            // Only the one in front can be seen, clicked and typed into
            const QString seen = js("[page.visible, buried.map(p => p.visible).join('+'), [page].concat(buried).indexOf(page.parent.childAt(80, 80)), page.parent.width, page.parent.childAt(80, 80)].join(' ')").toString();
            QVERIFY2(seen.startsWith("true false+false 0 "), qPrintable(seen));
            js("unbury(buried[0])");
            QCOMPARE(js("page.customTitle").toString(), QString("under"));
            QVERIFY(js("page.visible && page.parent.childAt(80, 80) === page").toBool());
        };
        // As a window that was closed comes back
        QVariantMap state = js("JSON.parse(JSON.stringify(state(true)))").toMap();
        QVERIFY(state["tabs"].toList().size() == 3);
        m_app->newWindow({}, {}, QJsonDocument::fromJson(QJsonDocument(QJsonObject::fromVariantMap(state)).toJson().replace("\"id\"", "\"was\"")).object().toVariantMap());
        m_win = m_app->windows().last().value<QQuickWindow *>();
        QVERIFY(m_win != first);
        whole();
        closeThat();
        // Saved under a name they come along
        for (const char *how : {"save_window:one", "save_arrangement:all"}) {
            act(how);
            const QString name = QString(how).section(':', 1);
            QTRY_VERIFY(m_app->arrangements().contains(name));
            QVERIFY(m_app->restoreArrangement(name));
            m_win = m_app->windows().last().value<QQuickWindow *>();
            QVERIFY(m_win != first);
            whole();
            closeThat();
        }
        QDir(QFileInfo(App::sessionFile()).absolutePath() + "/arrangements").removeRecursively();
    }
    void whichLayoutIsMeant()
    {
        QQuickWindow *first = m_win;
        const auto dir = QFileInfo(App::sessionFile()).absolutePath() + "/arrangements/";
        const auto opened = [&] { // the title in the window that came, if one did
            QQuickWindow *w = m_app->windows().last().value<QQuickWindow *>();
            if (w == first) return QString();
            m_win = w;
            const QString title = js("page.title").toString();
            m_win->setProperty("closing", true);
            m_win->close();
            m_win = first;
            return title;
        };
        const auto put = [](const QString &file, const QByteArray &text) { QFile f(file); if (f.open(QIODevice::WriteOnly)) f.write(text); };
        js("page.customTitle = 'first'");
        act("save_window:dev-qa");
        QTRY_VERIFY(m_app->arrangements().contains("dev-qa"));
        for (const char *n : {"dev+qa", "dev/qa", "dev=qa"}) { // once these had all been the same file
            QVERIFY2(!m_app->restoreArrangement(n), n);
            QCOMPARE(opened(), QString());
        }
        QVERIFY(m_app->restoreArrangement("dev-qa"));
        QCOMPARE(opened(), QString("first"));
        put(dir + "old-one.json", R"({"windows":[{"tabs":[{"title":"from before","tree":{"cwd":"/"}}]}]})"); // no name in it: that is how it was then
        QVERIFY(m_app->restoreArrangement("old+one"));
        QCOMPARE(opened(), QString("from before"));
        // A file somebody chooses is that file, even if something is saved under its path as a name
        const QString file = m_dir.filePath("layout.json");
        put(file, R"({"windows":[{"tabs":[{"title":"from the file","tree":{"cwd":"/"}}]}]})");
        act("save_window:" + file);
        QTRY_VERIFY(m_app->arrangements().contains(file));
        QVERIFY(m_app->openArrangement(file));
        QCOMPARE(opened(), QString("from the file"));
        QVERIFY(m_app->restoreArrangement(file));
        QCOMPARE(opened(), QString("first"));
        // One without anything to open is none. What can be opened of another one is.
        put(file, R"({"version":1,"windows":[{"size":[500,500],"tabs":[{}]}]})");
        QVERIFY(!m_app->openArrangement(file));
        QCOMPARE(opened(), QString());
        const auto before = m_app->windows().size();
        put(file, R"({"version":1,"windows":[{"tabs":[{}]},{"tabs":[{},{"title":"good","tree":{"cwd":"/"}}]},7]})");
        QVERIFY(m_app->openArrangement(file));
        QCOMPARE(m_app->windows().size(), before + 1);
        QCOMPARE(opened(), QString("good"));
        QDir(dir).removeRecursively();
    }
    void panesChangeBehindWhatCoversThem()
    {
        act("next_pane"); // there is no other one
        type("one");
        QTRY_VERIFY(term()->frames() > 0);
        for (const bool several : {false, true}) {
            if (several) { act("split_right"); type("two"); QTRY_VERIFY(term()->frames() > 0); }
            for (const char *how : {"next_pane", "previous_pane", "focus_left", "goto_pane:1", "swap_pane:left"}) {
                act("instant_replay");
                QVERIFY(js("replay.open && replay.activeFocus").toBool());
                act(how);
                QVERIFY2(js("replay.open && replay.activeFocus").toBool(), how); // or the keys go into a program that is out of sight
                key(Qt::Key_Q);
                key(Qt::Key_Escape);
                QVERIFY2(!js("replay.open").toBool(), how);
                QVERIFY2(term()->hasActiveFocus(), how);
                QVERIFY2(!js("page.panes.map(p => p.term.screenText()).join('')").toString().contains('q'), how);
            }
        }
        // Whoever is shown a pane sees it
        act("instant_replay");
        QVERIFY(js("replay.open").toBool());
        js("reveal(page.panes[0])");
        QVERIFY(!js("replay.open").toBool());
        QVERIFY(js("page.current === page.panes[0]").toBool() && term()->hasActiveFocus());
    }
    void oneThatIsLeftIsNotChosen()
    {
        for (const char *how : {"close", "end", "hide"}) {
            set("undo-timeout", !qstrcmp(how, "close") ? 5 : 0);
            while (tabs() > 1) { js("shut(tabModel.get(0).page)"); QTest::qWait(20); }
            while (tabs() < 4) act("new_tab");
            for (int i = 0; i < 4; ++i) js(QString("tabModel.get(%1).page.customTitle = '%2'").arg(i).arg(QChar('A' + i)));
            const auto chosen = [&] { return js("chosenPages().map(p => p.customTitle).join()").toString(); };
            act("goto_tab:2");
            js("chooseTab(2, false)"); js("chooseTab(3, false)");
            QCOMPARE(chosen(), QString("B,C,D"));
            const auto leave = [&] {
                const int before = tabs();
                if (!qstrcmp(how, "hide")) act("bury_tab");
                else if (!qstrcmp(how, "close")) act("close_tab");
                else js("shut(page)");
                return QTest::qWaitFor([&] { return tabs() == before - 1; }, 5000);
            };
            QVERIFY(leave()); // B
            QCOMPARE(chosen(), QString("C,D")); // still several
            act("goto_tab:2");
            QVERIFY(leave()); // C
            QCOMPARE(chosen(), QString());
            act("goto_tab:1");
            js("chooseTab(1, false)");
            QCOMPARE(chosen(), QString("A,D"));
            js("chooseNone()");
            js("buried.slice().forEach(p => shut(p)); parted.slice().forEach(d => shut(d.page))");
            QTRY_COMPARE(js("buried.length + parted.length").toInt(), 0);
        }
        // Closing all that are chosen closes all of them
        while (tabs() < 4) act("new_tab");
        act("goto_tab:2");
        js("chooseTab(2, false)"); js("chooseTab(3, false)");
        act("close_chosen_tabs");
        QTRY_COMPARE(tabs(), 1);
        m_cfg->unset("undo-timeout");
    }
    void groupsWhileTabsEnd()
    {
        for (int gone = 0; gone < 3; ++gone) {
            while (tabs() < 4) act("new_tab");
            js("for (let i = 0; i < 4; ++i) setGroup(i, '')");
            act("goto_tab:4");
            act("choose_tabs");
            act("group_chosen_tabs");
            type("te");
            js(QString("shut(tabModel.get(%1).page)").arg(gone)); // its program ends while somebody types
            QTRY_COMPARE(tabs(), 3);
            type("am");
            key(Qt::Key_Return);
            QCOMPARE(js("inBar().map(p => p.group).join()").toString(), QString("team,team,team"));
            QCOMPARE(js("chosenPages().length").toInt(), 0);
        }
    }
    void hiddenTabsBelongToTheirGroup()
    {
        act("group_tab:work");
        act("new_tab"); act("group_tab:work/api");
        act("bury_tab");
        act("nest_group:main"); // there is a group inside, although nobody sees it
        QCOMPARE(js("page.group + '|' + buried[0].group").toString(), QString("work|work/api"));
        js("buried[0].group = 'work'");
        act("nest_group:main");
        QCOMPARE(js("page.group + '|' + buried[0].group").toString(), QString("main/work|main/work"));
    }
    void layoutsKeepHowItLooked()
    {
        act("new_tab"); act("group_tab:g");
        act("new_tab");
        act("split_right"); act("split_down"); // three panes, the last of them in front
        act("goto_pane:2");
        act("increase_font");
        act("toggle_zoom");
        act("fold_group:g");
        m_win->resize(900, 520);
        const double font = term()->property("fontSize").toDouble();
        act("save_arrangement:look");
        QTRY_VERIFY(m_app->arrangements().contains("look"));
        QQuickWindow *first = m_win;
        act("restore_arrangement:look");
        m_win = m_app->windows().last().value<QQuickWindow *>();
        QVERIFY(m_win != first);
        QCOMPARE(m_win->size(), QSize(900, 520));
        QCOMPARE(js("folded.join()").toString(), QString("g"));
        QCOMPARE(current(), 2);
        QVERIFY(js("page.zoomed === page.current && page.current === page.order(page.tree)[1]").toBool());
        QCOMPARE(term()->property("fontSize").toDouble(), font);
        m_win->setProperty("closing", true);
        m_win->close();
        m_win = first;
        // A closed tab comes back the same way, a copy is not zoomed
        act("duplicate_tab");
        QVERIFY(js("page.zoomed === null && page.current === page.order(page.tree)[1]").toBool());
        QCOMPARE(term()->property("fontSize").toDouble(), font);
        act("goto_tab:3");
        set("undo-timeout", 0);
        act("close_tab");
        QTRY_COMPARE(js("closed.length").toInt(), 1);
        act("reopen_tab");
        QVERIFY(js("page.zoomed === page.current && page.current === page.order(page.tree)[1]").toBool());
        m_cfg->unset("undo-timeout");
        QDir(QFileInfo(App::sessionFile()).absolutePath() + "/arrangements").removeRecursively();
    }
    void ownListsInThePalette()
    {
        type("alpha beta");
        QTRY_VERIFY(term()->screenText().contains("alpha beta"));
        act("select_all");
        act("copy");
        act("new_tab");
        act("search_all");
        type("beta");
        QTRY_VERIFY(js("palette.hits.length").toInt() >= 1);
        key(Qt::Key_Return);
        QCOMPARE(current(), 0);
        QCOMPARE(js("search.open").toBool(), true);
        key(Qt::Key_Escape);
        { // in tabs that are hidden and in other windows, too
            act("new_tab");
            type("gamma ray");
            QTRY_VERIFY(term()->screenText().contains("gamma ray"));
            const QString hidden = term()->paneId();
            act("bury_tab");
            QQuickWindow *first = m_win;
            m_app->newWindow();
            m_win = m_app->windows().last().value<QQuickWindow *>();
            QVERIFY(m_win != first && QTest::qWaitForWindowExposed(m_win));
            m_win->requestActivate();
            QTRY_VERIFY(term() && term()->hasActiveFocus());
            act("search_all");
            type("gamma");
            QTRY_COMPARE(js("palette.hits.length").toInt(), 1);
            key(Qt::Key_Return);
            QTRY_VERIFY(first->isActive());
            m_win->setProperty("closing", true);
            m_win->close();
            m_win = first;
            QCOMPARE(term()->paneId(), hidden);
            QCOMPARE(js("buried.length").toInt(), 0);
            QCOMPARE(term()->searchTotal(), 1);
            key(Qt::Key_Escape);
            act("close_tab");
            js("shut(parted[0].page)");
            QTRY_COMPARE(tabs(), 2);
            act("goto_tab:1");
        }
        act("paste_history");
        QCOMPARE(js("palette.hits.length").toInt(), 1);
        key(Qt::Key_Escape);
        act("command_palette"); // back to the commands
        QVERIFY(js("palette.hits.length").toInt() > 40);
        key(Qt::Key_Escape);
        act("composer");
        type("from the box");
        key(Qt::Key_Return, Qt::ControlModifier);
        QTRY_VERIFY(term()->screenText().contains("from the box"));
        act("tab_overview");
        key(Qt::Key_Right);
        key(Qt::Key_Return);
        QCOMPARE(current(), 1);
    }
    void ownShaders()
    {
        QFile good(m_dir.filePath("good.glsl")), bad(m_dir.filePath("bad.glsl"));
        QVERIFY(good.open(QIODevice::WriteOnly) && bad.open(QIODevice::WriteOnly));
        good.write("void mainImage(out vec4 o, in vec2 p) { vec2 uv = p / iResolution.xy; o = texture(iChannel0, uv) * (0.9 + 0.1 * sin(iTime)); }");
        bad.write("void mainImage(out vec4 o, in vec2 p) { o = nonsense; }");
        good.close();
        bad.close();
        qputenv("XDG_CACHE_HOME", m_dir.path().toUtf8());
        const QString made = m_app->compileShader(good.fileName());
        if (made.isEmpty() && m_app->shaderError().contains("qsb")) QSKIP("Qt's shader tools are not installed");
        QVERIFY2(!made.isEmpty(), qPrintable(m_app->shaderError()));
        QVERIFY(m_app->compileShader(bad.fileName()).isEmpty());
        QVERIFY2(m_app->shaderError().contains("nonsense"), qPrintable(m_app->shaderError()));
        set("custom-shader", good.fileName() + ", " + good.fileName());
        QTest::qWait(150);
        type("lit");
        QTRY_VERIFY(term()->screenText().contains("lit"));
        m_cfg->unset("custom-shader");
    }
    // Needs a GPU, or at least OpenGL: QT_QUICK_BACKEND=rhi QSG_RHI_BACKEND=opengl
    void linkColorOnScreen()
    {
        const auto api = m_win->rendererInterface()->graphicsApi();
        if (api == QSGRendererInterface::Null || api == QSGRendererInterface::Software) QSKIP("nothing is drawn here");
        if (qEnvironmentVariableIsSet("NO_PIXELS")) QSKIP("the picture cannot be read here");
        m_win->resize(600, 400); // fits a hidden screen at any scale
        set("effects", false);
        set("link-color", "#d040a0");
        type("https://example.com/path");
        QTRY_VERIFY(term()->screenText().contains("example"));
        auto count = [&] {
            const QImage i = m_win->grabWindow();
            int n = 0;
            for (int y = 0; y < i.height(); ++y) for (int x = 0; x < i.width(); ++x) n += i.pixelColor(x, y) == QColor("#d040a0");
            return n;
        };
        QCOMPARE(count(), 0);
        const QPointF at = term()->mapToScene({40, 14 + term()->cellSize().height() / 2});
        QTest::mouseMove(m_win, at.toPoint());
        QTest::keyPress(m_win, Qt::Key_Control, Qt::ControlModifier);
        QTRY_VERIFY(!term()->property("hoveredLink").toString().isEmpty());
        QTRY_VERIFY(count() > 50);
        QTest::keyRelease(m_win, Qt::Key_Control);
        m_cfg->unset("link-color");
        m_cfg->unset("effects");
    }
    void overviewShowsHiddenTabs()
    {
        const auto api = m_win->rendererInterface()->graphicsApi();
        if (api == QSGRendererInterface::Null || api == QSGRendererInterface::Software) QSKIP("nothing is drawn here");
        if (qEnvironmentVariableIsSet("NO_PIXELS")) QSKIP("the picture cannot be read here");
        m_win->resize(600, 400);
        act("look:plain");
        set("font-pixels", 8); // drawn through a layer, like the soft text on a scaled screen
        print("\x1b[48;2;208;64;160m" + QByteArray(1500, ' ') + "\x1b[0m");
        QTest::qWait(100);
        act("new_tab");
        act("tab_overview");
        auto count = [&] {
            const QImage i = m_win->grabWindow();
            int n = 0;
            for (int y = 0; y < i.height(); ++y) for (int x = 0; x < i.width(); ++x) {
                const QColor c = i.pixelColor(x, y);
                n += std::abs(c.red() - 208) < 12 && std::abs(c.green() - 64) < 12 && std::abs(c.blue() - 160) < 12;
            }
            return n;
        };
        QTRY_VERIFY2(count() > 1000, qPrintable(QString::number(count())));
        js("overview.hide()");
        m_cfg->unset("font-pixels");
    }
    void tabPlacement()
    {
        act("new_tab");
        act("goto_tab:1");
        set("tab-new-position", "current");
        act("new_tab");
        QCOMPARE(current(), 1);
        set("tab-close-focus", "left");
        act("close_tab");
        QTRY_COMPARE(tabs(), 2);
        QCOMPARE(current(), 0);
        set("tab-new-position", "end");
        set("tab-close-focus", "right");
    }
    void tabMenuOpens()
    {
        act("new_tab");
        QTest::mouseClick(m_win, Qt::RightButton, {}, {60, 17});
        QCOMPARE(current(), 0);
        QCOMPARE(js("menu.open").toBool(), true);
        QTest::mouseClick(m_win, Qt::LeftButton, {}, {900, 595});
        QCOMPARE(js("menu.open").toBool(), false);
        // Directions as they are on the screen
        const auto moves = [&] { js("tabMenu(5, 5)"); return js("menu.items.filter(i => i && i[0].startsWith('Move')).map(i => i[0] + (i[2] ? '' : ' (no)')).join()").toString(); };
        QCOMPARE(moves(), QString("Move left (no),Move right,Move to a new window,Move to another window…"));
        set("tab-position", "left");
        act("goto_tab:2");
        QCOMPARE(moves(), QString("Move up,Move down (no),Move to a new window,Move to another window…"));
        key(Qt::Key_Escape);
    }
    void splitsGoAnywhereAndResize()
    {
        TerminalView *first = term();
        act("split_left");
        QVERIFY(term() != first);
        QVERIFY(term()->mapToScene({0, 0}).x() < first->mapToScene({0, 0}).x());
        const double before = term()->width();
        act("resize_split:right,100");
        QVERIFY(std::abs(term()->width() - before - 100) < 3);
        act("resize_split:up"); // no such divider
        QVERIFY(std::abs(term()->width() - before - 100) < 3);
    }
    void keySequencesAndPerformable()
    {
        m_cfg->flush();
        QFile f(m_cfg->path());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray old = f.readAll();
        f.close();
        QVERIFY(f.open(QIODevice::Append));
        f.write("keybind = ctrl+b>c=new_tab\nkeybind = ctrl+c=performable:copy\n");
        f.close();
        m_cfg->reload();
        key(Qt::Key_B, kCtrl);
        key(Qt::Key_C);
        QCOMPARE(tabs(), 2);
        key(Qt::Key_B, kCtrl);
        key(Qt::Key_X); // leads nowhere, and is not typed either
        type("copied");
        QTRY_VERIFY(term()->screenText().contains("copied"));
        QVERIFY(!term()->screenText().contains("x"));
        act("select_all");
        key(Qt::Key_C, kCtrl);
        QVERIFY(QGuiApplication::clipboard()->text().contains("copied"));
        QCOMPARE(tabs(), 2);
        TerminalView *t = term();
        QSignalSpy sent(t, &TerminalView::typed);
        key(Qt::Key_C, kCtrl); // nothing selected now: goes to the program
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent[0][0].toByteArray(), QByteArray("\x03"));
        m_cfg->flush();
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(old);
        f.close();
        m_cfg->reload();
    }
    void settingsSearch()
    {
        act("settings");
        js("settings.section = 0");
        const QString count = "(function f(i) { let n = i.key !== undefined && i.labelWidth !== undefined && i.visible ? 1 : 0; for (const c of i.children) n += f(c); return n })(settings)";
        js("settings.find('divider width')");
        QTRY_COMPARE(js(count).toInt(), 1);
        js("settings.find('minimum-contrast')"); // by key, too
        QCOMPARE(js(count).toInt(), 1);
        js("settings.find('no such thing')");
        QCOMPARE(js(count).toInt(), 0);
        key(Qt::Key_Escape);
        act("settings");
        QTRY_VERIFY(!js("settings.visible").toBool());
    }
    void transparencyIsEasyToFind()
    {
        act("settings");
        js("settings.section = 0");
        js("settings.find('transparency')");
        QQuickItem *row = nullptr, *slider = nullptr;
        const auto look = [&] {
            row = slider = nullptr;
            QList<QQuickItem *> all{js("settings").value<QQuickItem *>()};
            while (!all.isEmpty()) {
                QQuickItem *i = all.takeFirst();
                if (!i->isVisible()) continue;
                if (i->property("key").toString() == "background-opacity") row = i;
                if (row && !slider && row->isAncestorOf(i) && i->property("visualPosition").isValid()) slider = i;
                all += i->childItems();
            }
            return row && slider;
        };
        QTRY_VERIFY(look());
        QTest::qWait(300);
        // To the right is more to see through, though the option counts the other way
        const auto click = [&](double at) { QTest::mouseClick(m_win, Qt::LeftButton, {}, slider->mapToScene(QPointF(slider->width() * at, slider->height() / 2)).toPoint()); };
        QCOMPARE(slider->property("value").toDouble(), 0.0);
        click(0.5);
        QTRY_VERIFY(std::abs(m_cfg->value("background-opacity").toDouble() - 0.65) < 0.04);
        QVERIFY(std::abs(slider->property("value").toDouble() - 0.35) < 0.04);
        click(0.99);
        QTRY_VERIFY(std::abs(m_cfg->value("background-opacity").toDouble() - 0.3) < 0.03);
        QVERIFY(!js("win.blurs").toBool());
        act("toggle:background-blur");
        QVERIFY(js("win.blurs").toBool());
        act("toggle_opacity");
        QCOMPARE(m_cfg->value("background-opacity").toDouble(), 1.0);
        QVERIFY(!js("win.blurs").toBool());
        m_cfg->unset("background-blur");
        m_cfg->unset("background-opacity");
        js("settings.find('')");
        key(Qt::Key_Escape);
    }
    // Every option there is, changed under a running terminal and put back.
    void everyOptionIsLive()
    {
        act("split_right");
        const double height = strip()->window()->height();
        set("status-bar", true);
        QTRY_VERIFY(js("page.height").toDouble() < height - 50);
        const QHash<QString, QString> words = {{"tab-title", "folder"}, {"scrollbar", "always"}, {"resize-overlay", "always"},
            {"background-image-fit", "tile"}, {"cursor-style", "bar"}, {"right-click", "paste"}, {"middle-click", "ignore"},
            {"badge", "{folder} {process} {size}"}, {"window-title", "{title} - {host}"}, {"status-bar-items", "folder git process size load memory battery clock host user hi"},
            {"split-divider-color", "#ff0000"}, {"unfocused-split-fill", "#00ff00"}, {"bold-color", "#ffff00"}, {"search-background", "#334455"},
            {"font-feature", "ss01, zero=1, -calt"}, {"font-family-bold", "Hack Nerd Font Mono"}, {"theme", "light:plain,dark:midnight"}};
        for (auto it = words.cbegin(); it != words.cend(); ++it) set(it.key(), it.value());
        for (const char *k : {"font-thicken", "cursor-guide", "cursor-hide-unfocused", "active-pane-border", "command-times", "focus-follows-mouse"}) set(k, true);
        for (const char *k : {"tab-numbers", "tab-activity", "link-previews", "selection-clear-on-typing", "copy-trim"}) set(k, false);
        for (const char *k : {"minimum-contrast", "split-divider-width", "underline-thickness", "cursor-thickness"}) set(k, 4);
        for (const char *k : {"faint-opacity", "cursor-opacity", "badge-opacity"}) set(k, 0.8);
        QImage picture(8, 8, QImage::Format_RGB32);
        picture.fill(Qt::red);
        QVERIFY(picture.save(m_dir.filePath("a picture #1.png")));
        set("background-image", m_dir.filePath("a picture #1.png"));
        QTest::qWait(100);
        QCOMPARE(js("page.gap").toInt(), 4);
        QVERIFY(m_win->title().contains(" - "));
        type("still here");
        QTRY_VERIFY(term()->screenText().contains("still here"));
        QVERIFY2(m_cfg->errors().isEmpty(), qPrintable(m_cfg->errors().join('\n')));
        QStringList all = words.keys();
        all << "status-bar" << "font-thicken" << "cursor-guide" << "cursor-hide-unfocused" << "active-pane-border" << "command-times"
            << "focus-follows-mouse" << "tab-numbers" << "tab-activity" << "link-previews" << "selection-clear-on-typing" << "copy-trim"
            << "minimum-contrast" << "split-divider-width" << "underline-thickness" << "cursor-thickness" << "faint-opacity"
            << "cursor-opacity" << "badge-opacity" << "background-image";
        for (const QString &k : all) m_cfg->unset(k);
        QTRY_COMPARE(js("page.gap").toInt(), 1);
    }
    void everyActionInTheListWorks()
    {
        // The rest open programs, write files, or close what we test with.
        const QStringList skip = {"open_config", "open_folder", "save_output", "toggle_logging", "new_window", "close_window", "close_tab", "close_pane", "close_chosen_tabs", "ai_explain", "ai_fix", "tmux", "new_window_same", "duplicate_window", "minimize", "connect_claude", "load_arrangement", "check_updates"};
        for (const QVariant &a : js("actions.map(a => a[1])").toList()) {
            if (skip.contains(a.toString())) continue;
            act(a.toString());
            QVERIFY2(!js("toast.said").toString().startsWith("Unknown"), qPrintable(a.toString()));
            js("settings.hide()"); js("palette.hide()"); js("search.hide()"); js("menu.open = false"); js("colors.open && colors.close(false)"); js("aiPanel.hide()"); js("agentList.hide()");
        }
        m_win->showNormal();
        for (const char *k : {"effects", "status-bar", "tab-bar", "window-decoration", "background-opacity"}) m_cfg->unset(k);
        act("look:neon-cyan");
    }

    void dialogsAreNotOurs()
    {
        // Where the desktop has no dialogs Qt makes its own, and those are windows too. Taken for the one in front, one was handed to the
        // interface, which threw it away as garbage. Qt did not know, and axeTerm crashed when the window was closed.
        QQuickWindow *other = m_win;
        m_app->newWindow();
        m_win = qobject_cast<QQuickWindow *>(m_app->windows().last().value<QObject *>());
        QVERIFY(m_win != other && QTest::qWaitForWindowExposed(m_win));
        const auto leave = qScopeGuard([&] { m_win->setProperty("closing", true); m_win->close(); m_win = other; QTest::qWait(300); });
        act("paste_file");
        QPointer<QWindow> dialog;
        const auto there = [&] { dialog = QGuiApplication::focusWindow(); return dialog && dialog != m_win && dialog != other; };
        for (int i = 0; i < 60 && !there(); ++i) QTest::qWait(50);
        if (!there()) QSKIP("Qt draws them within the window here"); // up to 6.10
        emit Api::instance()->said("hello");
        for (int i = 0; i < 3; ++i) { m_engine->collectGarbage(); QTest::qWait(20); }
        QVERIFY(dialog);
        QCOMPARE(js("toast.said").toString(), QString("hello")); // in the window it belongs to
        dialog->close();
    }
    void nothingReachesTheDesktop()
    {
        act("scripts_folder");
        m_app->notify("title", "text");
        QTRY_VERIFY(Alone::calls().contains("notify-send ") || Alone::calls().contains("osascript "));
        act("paste_file"); // Qt's own dialog, in a window that nobody sees
        QTest::qWait(300);
        for (QWindow *w : QGuiApplication::topLevelWindows()) if (w != m_win && w->isVisible()) w->close();
        rlimit dumps{};
        QCOMPARE(getrlimit(RLIMIT_CORE, &dumps), 0);
        QVERIFY(dumps.rlim_cur <= 1); // nor does anybody tell of a test that crashes
    }
    void renameTab()
    {
        act("new_tab");
        act("rename_tab");
        QTest::qWait(30);
        type("servers");
        key(Qt::Key_Return);
        QCOMPARE(js("page.title").toString(), QString("servers"));
        QTRY_VERIFY(term()->hasActiveFocus());
        QVERIFY(!term()->screenText().contains("servers"));
    }

    void paletteRunsCommands()
    {
        act("command_palette");
        type("tabs left");
        QTest::qWait(30);
        key(Qt::Key_Return);
        QCOMPARE(m_cfg->value("tab-position").toString(), QString("left"));
        QTRY_VERIFY(term()->hasActiveFocus());
        act("command_palette");
        key(Qt::Key_Escape);
        QTRY_VERIFY(term()->hasActiveFocus());
    }

    void searchBar()
    {
        type("findme");
        QTRY_VERIFY(term()->screenText().contains("findme"));
        act("search");
        type("findme");
        QTRY_COMPARE(term()->searchTotal(), 1);
        key(Qt::Key_Escape);
        QCOMPARE(term()->searchTotal(), 0);
        QVERIFY(term()->hasActiveFocus());
    }

    void settingsOpenAndSwitchLooks()
    {
        act("settings");
        QTest::qWait(250);
        for (const QVariant &l : m_cfg->looks()) {
            act("look:" + l.toMap()["name"].toString());
            QTest::qWait(40);
            QVERIFY2(m_cfg->errors().isEmpty(), qPrintable(m_cfg->errors().join('\n')));
        }
        act("look:neon-cyan");
        key(Qt::Key_Escape);
        QTRY_VERIFY(term()->hasActiveFocus());
    }

    void toolbarWorksWithASingleTab()
    {
        QCOMPARE(tabs(), 1);
        QVERIFY(strip()->isVisible());
        const int right = m_win->width() - 8 - 13; // the last button's middle
        QTest::mouseClick(m_win, Qt::LeftButton, {}, {right - 4 * 30, 17});
        QCOMPARE(panes(), 2);
        QTest::mouseClick(m_win, Qt::LeftButton, {}, {right, 17});
        QCOMPARE(js("settings.open").toBool(), true);
        for (int i = 0; i < 7; ++i) {
            js(QString("settings.section = %1").arg(i));
            QTest::qWait(30);
        }
        js("settings.section = 0");
        act("settings");
        QTRY_VERIFY(!js("settings.visible").toBool()); // it slides away over the buttons
        QTest::mouseClick(m_win, Qt::LeftButton, {}, {right - 5 * 30, 17});
        QCOMPARE(tabs(), 2);
        for (const char *edge : {"left", "right", "bottom"}) {
            set("tab-position", edge);
            moveMouse({edge[0] == 'l' ? 20 : 980, 580});
        }
    }

    void recordsShortcuts()
    {
        const auto mods = Qt::ControlModifier | Qt::AltModifier;
        act("settings:keys");
        QCOMPARE(js("settings.names[settings.section]").toString(), QString("keys"));
        js("settings.record('new_tab')");
        key(Qt::Key_Y); // would fire while typing
        QCOMPARE(js("settings.recording").toString(), QString("new_tab"));
        key(Qt::Key_Y, mods);
        QCOMPARE(js("settings.recording").toString(), QString());
        QCOMPARE(tabs(), 1);
        key(Qt::Key_Y, mods);
        QCOMPARE(tabs(), 2);
        js("settings.record('new_tab')");
        key(Qt::Key_Escape); // cancels recording, not the panel
        QCOMPARE(js("settings.open").toBool(), true);
        m_cfg->resetShortcut("new_tab");
        // A key that begins a longer shortcut could do nothing by itself
        const QString here = m_cfg->actionForChord(Qt::Key_Y, int(mods)); // a Mac has something there
        QCOMPARE(m_cfg->addLine("keybind", QString(kCtrl == Qt::ControlModifier ? "ctrl" : "cmd") + "+alt+y>c=split_right"), QString());
        const QString was = m_cfg->shortcutFor("new_tab");
        js("settings.record('new_tab')");
        key(Qt::Key_Y, mods);
        QVERIFY2(js("toast.said").toString().startsWith("That key begins"), qPrintable(js("toast.said").toString()));
        QCOMPARE(m_cfg->shortcutFor("new_tab"), was);
        js("settings.record('split_right')"); // unless it is this very shortcut that is replaced
        key(Qt::Key_Y, mods);
        QCOMPARE(m_cfg->actionForChord(Qt::Key_Y, int(mods)), QString("split_right"));
        QVERIFY(m_cfg->errors().isEmpty());
        m_cfg->resetShortcut("split_right");
        QCOMPARE(m_cfg->actionForChord(Qt::Key_Y, int(mods)), here);
        js("settings.section = 0");
        js("settings.record('new_tab')");
        act("settings"); // closing lets go of the keyboard
        type("still typing");
        QTRY_VERIFY(term()->screenText().contains("still typing"));
    }

    void colorPicker()
    {
        act("pick_text_color");
        QCOMPARE(js("colors.open").toBool(), true);
        type("#33cc99");
        QCOMPARE(m_cfg->color("text"), QColor("#33cc99")); // live
        key(Qt::Key_Return);
        QTest::qWait(20);
        act("pick_text_color");
        type("ff0000");
        QCOMPARE(m_cfg->color("text"), QColor("#ff0000"));
        key(Qt::Key_Escape);
        QCOMPARE(m_cfg->color("text"), QColor("#33cc99")); // put back
        act("look:neon-cyan");
        QCOMPARE(m_cfg->color("text"), QColor("#52f7ff"));
    }

    void cancelledColorLeavesNoTrace()
    {
        js("settings.show()");
        js("pickOption('cursor-color', 'Cursor', '#ffffff')");
        type("#33cc99");
        QCOMPARE(m_cfg->colorOption("cursor-color"), QColor("#33cc99"));
        key(Qt::Key_Escape);
        QVERIFY(!m_cfg->isSet("cursor-color"));
        js("pickOption('cursor-color', 'Cursor', '#ffffff')");
        type("#33cc99");
        key(Qt::Key_Return);
        QCOMPARE(m_cfg->colorOption("cursor-color"), QColor("#33cc99"));
        m_cfg->unset("cursor-color");
        js("settings.hide()");
    }
    void contextMenu()
    {
        QTest::mouseClick(m_win, Qt::RightButton, {}, {400, 300});
        QCOMPARE(js("menu.open").toBool(), true);
        QTest::mouseClick(m_win, Qt::LeftButton, {}, {5, 595});
        QCOMPARE(js("menu.open").toBool(), false);
        // By keys. The program hears nothing of it, not even that the keyboard was away
        print("\x1b[?1004h");
        const auto open = [&] { QTest::mouseClick(m_win, Qt::RightButton, {}, {400, 300}); return js("menu.open").toBool() && term()->hasActiveFocus(); };
        const auto chosen = [&] { return js("menu.marked < 0 ? '' : menu.items[menu.marked][0]").toString(); };
        const QString before = term()->screenText();
        moveMouse({700, 20});
        QVERIFY(open());
        moveMouse({700, 20});
        key(Qt::Key_Shift);
        QCOMPARE(js("menu.open").toBool(), true);
        key(Qt::Key_Down);
        QCOMPARE(chosen(), QString("Paste")); // there is nothing to copy
        key(Qt::Key_Up);
        QCOMPARE(chosen(), QString("Close pane"));
        key(Qt::Key_Home);
        QCOMPARE(chosen(), QString("Paste"));
        key(Qt::Key_Escape);
        QCOMPARE(js("menu.open").toBool(), false);
        QVERIFY(open());
        for (int i = 0; i < 30 && chosen() != "New tab"; ++i) key(Qt::Key_Down);
        QCOMPARE(term()->screenText(), before);
        key(Qt::Key_Return);
        QTRY_COMPARE(tabs(), 2);
        QCOMPARE(js("menu.open").toBool(), false);
        act("close_tab");
        // Whoever goes on typing goes on typing, and a shortcut does what it always does
        QVERIFY(open());
        type("x");
        QCOMPARE(js("menu.open").toBool(), false);
        QTRY_VERIFY(term()->screenText().contains("x"));
        QVERIFY(open());
        act("command_palette");
        QCOMPARE(js("menu.open").toBool(), false);
        key(Qt::Key_Escape);
        // In a flat window what is chosen comes into sight
        m_win->resize(700, 200);
        QTest::qWait(100);
        js("menu.popup(20, 20)");
        QTest::qWait(100);
        key(Qt::Key_End);
        QVERIFY(js("(() => { const f = menu.children[1].children[0], y = f.contentY, i = menu.items.length; return y > 0 && y + f.height >= f.contentHeight - 1 })()").toBool());
        key(Qt::Key_Escape);
    }

    void closingAsksWhenBusy()
    {
        set("confirm-close", true);
        js("newTab('', 'bash --norc --noprofile -i')");
        QTest::qWait(300);
        QCOMPARE(term()->busyProcess(), QString()); // a shell at its prompt is not busy
        term()->sendBytes("sleep 60\r");
        QTRY_COMPARE(term()->busyProcess(), QString("sleep"));
        act("close_pane");
        QCOMPARE(js("dialog.open").toBool(), true);
        key(Qt::Key_Escape);
        QCOMPARE(tabs(), 2);
        QTRY_VERIFY(term()->hasActiveFocus());
        // Suspended is not over
        term()->sendBytes("\x1a");
        QTRY_COMPARE(term()->busyProcess(), QString());
        for (const char *what : {"close_pane", "close_tab", "close_other_tabs", "restart"}) {
            if (what == QByteArray("close_other_tabs")) act("goto_tab:1");
            act(what);
            QVERIFY2(js("dialog.open").toBool(), what);
            QVERIFY(js("dialog.body").toString().contains("sleep (suspended)"));
            key(Qt::Key_Escape);
            QCOMPARE(tabs(), 2);
            act("goto_tab:2");
        }
        QCOMPARE(js("busyList(null).filter(n => n.includes('suspended')).length").toInt(), 1); // the window
        QTRY_VERIFY(term()->hasActiveFocus());
        act("close_pane");
        key(Qt::Key_Return);
        QTRY_COMPARE(tabs(), 1);
        // Without a shell the program itself is what would be lost, and it is not told to change folders either
        js("newTab('', 'sleep 60')");
        QTRY_COMPARE(term()->busyProcess(), QString("sleep"));
        act("close_pane");
        QCOMPARE(js("dialog.open").toBool(), true);
        key(Qt::Key_Escape);
        js("enter('/tmp')");
        QCOMPARE(tabs(), 3);
        act("close_tab");
        act("close_tab");
        if (js("dialog.open").toBool()) key(Qt::Key_Return);
        set("confirm-close", false);
        while (tabs() > 1) { act("close_tab"); QTest::qWait(20); }
    }

    void sessionRoundTrip()
    {
        act("split_right");
        act("split_down");
        act("new_tab");
        const QVariant state = js("JSON.parse(JSON.stringify(state()))").value<QJSValue>().toVariant();
        m_app->newWindow({}, {}, state);
        QQuickWindow *first = m_win;
        m_win = qobject_cast<QQuickWindow *>(QGuiApplication::topLevelWindows().last());
        QVERIFY(m_win != first);
        QCOMPARE(tabs(), 2);
        QCOMPARE(current(), 1);
        act("goto_tab:1");
        QCOMPARE(panes(), 3);
        m_win->setProperty("closing", true);
        m_win->close();
        m_win = first;
    }

    void rapidTabChurn()
    {
        for (int i = 0; i < 25; ++i) {
            act("new_tab");
            act("split_right");
            act(i % 2 ? "previous_tab" : "split_down");
            if (i % 3 == 0) js("closeTab(0)");
        }
        QTest::qWait(100);
        while (tabs() > 1) { js("closeTab(0)"); QCoreApplication::processEvents(); }
        QTRY_VERIFY(term() && term()->hasActiveFocus());
    }
};

QTEST_MAIN(TestUi)
#include "test_ui.moc"
