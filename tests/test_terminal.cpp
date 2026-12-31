// axeTerm - behaviour tests against real child processes. GPL-3.0-or-later.
#include "alone.h"
#include "ai.h"
#include "bidi.h"
#include "config.h"
#include "fonts.h"
#include "glyphs.h"
#include "platform.h"
#include "terminalview.h"
#include "writer.h"
#include <QAccessible>
#include <QBuffer>
#include <QClipboard>
#include <QDirIterator>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QRawFont>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStyleHints>
#include <QTemporaryDir>
#include <atomic>
#include <csignal>
#include <dlfcn.h>
#include <fcntl.h>
#include <future>
#include <langinfo.h>
#include <locale.h>
#include <thread>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>
#include <langinfo.h>
#include <locale.h>
#include <QtTest>
#ifdef Q_OS_LINUX
#include <pty.h>
#include <sys/syscall.h>

// These two stand in front of those of the system, which may be told here that a signal came in between.
static int g_interruptions = 0;
static constexpr const char *kSlowFolder = "/a/folder/that/does/not/answer";
extern "C" int chdir(const char *path) noexcept
{
    if (strcmp(path, kSlowFolder) == 0) { usleep(2'500'000); errno = EIO; return -1; }
    return int(syscall(SYS_chdir, path));
}
extern "C" int openpty(int *master, int *slave, char *name, const termios *t, const winsize *size) noexcept
{
    if (g_interruptions % 100 > 0) { --g_interruptions; errno = EINTR; return -1; }
    static const auto real = reinterpret_cast<int (*)(int *, int *, char *, const termios *, const winsize *)>(dlsym(RTLD_NEXT, "openpty"));
    return real(master, slave, name, t, size);
}
extern "C" int execve(const char *path, char *const argv[], char *const env[]) noexcept
{
    if (g_interruptions >= 100) { g_interruptions -= 100; errno = EINTR; return -1; }
    return int(syscall(SYS_execve, path, argv, env));
}
#endif

// Qt swaps the two on a Mac: there its Control is the command key.
#ifdef Q_OS_MACOS
static constexpr auto kCtrl = Qt::MetaModifier;
#else
static constexpr auto kCtrl = Qt::ControlModifier;
#endif

// Keeps the thread that writes busy until it is let go. Without room, nothing longer than a few bytes can be written then.
struct Busy {
    std::shared_ptr<std::promise<void>> go = std::make_shared<std::promise<void>>();
    rlimit usual{};
    void (*before)(int) = signal(SIGXFSZ, SIG_IGN);
    Busy() { getrlimit(RLIMIT_FSIZE, &usual); Writer::disk().start([f = go->get_future().share()]() -> Writer::Then { f.wait(); return {}; }, "something else"); }
    void end(Config &c, bool room)
    {
        rlimit none = usual;
        none.rlim_cur = 5;
        if (!room) setrlimit(RLIMIT_FSIZE, &none);
        go->set_value();
        c.flush();
        setrlimit(RLIMIT_FSIZE, &usual);
        signal(SIGXFSZ, before);
    }
};

class TestTerminal : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    std::unique_ptr<Config> m_cfg;
    std::unique_ptr<QQuickWindow> m_win;
    QStringList m_touched; // options to put back

    void setOption(const char *key, const QVariant &v) { m_cfg->set(key, v); m_touched << key; }
    QString file(const QString &name, const QByteArray &data)
    {
        Writer::disk().waitForDone(); // or what an earlier test has changed comes after this
        QFile f(m_dir.filePath(name));
        if (!f.open(QIODevice::WriteOnly)) qFatal("cannot write test file");
        f.write(data);
        return f.fileName();
    }
    TerminalView *open(const QString &command, QSize size = {800, 480})
    {
        m_win = std::make_unique<QQuickWindow>();
        m_win->resize(size);
        auto *t = new TerminalView;
        t->setProperty("command", command);
        t->setParentItem(m_win->contentItem());
        QQmlEngine::setObjectOwnership(t, QQmlEngine::CppOwnership);
        static_cast<QQmlParserStatus *>(t)->classBegin();
        t->setSize(size);
        static_cast<QQmlParserStatus *>(t)->componentComplete();
        m_win->show();
        m_win->requestActivate();
        t->forceActiveFocus();
        if (!QTest::qWaitForWindowExposed(m_win.get())) qWarning("window was not exposed");
        return t;
    }
    // Prints a file, then waits, so that the screen can be inspected.
    TerminalView *show(const QByteArray &data) { return open("sh -c \"cat " + file("in", data) + "; sleep 60\""); }
    // Records raw input after optionally switching a mode on.
    TerminalView *record(const QByteArray &enable)
    {
        QFile::remove(m_dir.filePath("keys"));
        file("on", enable);
        auto *t = open(QString("sh -c \"stty raw -echo; cat %1/on; echo READY; exec cat > %1/keys\"").arg(m_dir.path()));
        [&] { QTRY_VERIFY(t->screenText().contains("READY")); }();
        return t;
    }
    QByteArray keys()
    {
        QFile f(m_dir.filePath("keys"));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    // With the left button down
    void mouse(TerminalView *, QPointF to, Qt::KeyboardModifiers mods)
    {
        QMouseEvent e(QEvent::MouseMove, to, m_win->mapToGlobal(to), Qt::NoButton, Qt::LeftButton, mods);
        QCoreApplication::sendEvent(m_win.get(), &e);
    }
    QPoint cell(TerminalView *t, double x, double y)
    {
        const double pad = m_cfg->value("window-padding").toDouble();
        return QPointF(pad + x * t->cellSize().width(), pad + y * t->cellSize().height()).toPoint();
    }

private slots:
    void initTestCase()
    {
        m_cfg = std::make_unique<Config>(file("config", "look = ibm-3278\nconfirm-close = false\n"));
        QVERIFY2(m_cfg->errors().isEmpty(), qPrintable(m_cfg->errors().join('\n')));
    }
    void cleanup()
    {
        m_win.reset();
        for (const QString &k : std::exchange(m_touched, {})) m_cfg->unset(k);
    }

    // ---- options after Ghostty and iTerm2
    void triggersWatchOutput()
    {
        Config *c = m_cfg.get();
        file("config", "look = ibm-3278\nconfirm-close = false\ntrigger = notify ^Build (done|failed)$\ntrigger = highlight:#ff0000 Build\n");
        c->reload();
        file("in", "nothing\r\n\x1b[31mBuild\x1b[0m \x1b]0;t\x07" "done\r\n");
        file("run.sh", "sleep 0.3; cat " + m_dir.path().toUtf8() + "/in; sleep 60");
        auto *t = open("sh " + m_dir.filePath("run.sh"));
        QSignalSpy told(t, &TerminalView::notification);
        QTRY_COMPARE(told.size(), 1);
        QCOMPARE(told[0][1].toString(), QString("Build done"));
        QTest::qWait(50); // draws the highlight as well
        file("config", "look = ibm-3278\nconfirm-close = false\n");
        c->reload();
        QVERIFY(c->triggers().isEmpty());
    }
    void agentFollowsTheHooks()
    {
        Agent a;
        auto on = [&](const char *json) { return a.hook(QJsonDocument::fromJson(json).object()); };
        QVERIFY(on(R"({"hook_event_name":"SessionStart","source":"startup"})"));
        QCOMPARE(a.state, QString("idle"));
        QVERIFY(on(R"({"hook_event_name":"UserPromptSubmit","prompt":"Fix the login page\nplease"})"));
        QCOMPARE(a.state, QString("working"));
        QCOMPARE(a.task(), QString("Fix the login page please"));
        on(R"({"hook_event_name":"PreToolUse","tool_name":"Edit","tool_input":{"file_path":"/x/login.ts"}})");
        QCOMPARE(a.detail, QString("Edits login.ts"));
        on(R"({"hook_event_name":"SubagentStart","agent_id":"1"})");
        on(R"({"hook_event_name":"PreToolUse","agent_id":"1","tool_name":"Read","tool_input":{"file_path":"/x/y"}})");
        QCOMPARE(a.detail, QString("Edits login.ts")); // a helper's steps are not the main thing
        QCOMPARE(a.helpers, 1);
        on(R"({"hook_event_name":"PermissionRequest","tool_name":"Bash","tool_input":{"command":"rm -r build"}})");
        QCOMPARE(a.state, QString("waiting"));
        QVERIFY(a.unseen && a.message.contains("rm -r build"));
        on(R"({"hook_event_name":"PostToolUse","tool_name":"Bash"})");
        QCOMPARE(a.state, QString("working"));
        QVERIFY(!a.unseen);
        on(R"({"hook_event_name":"UserPromptSubmit","prompt":"/compact"})");
        QCOMPARE(a.task(), QString("Fix the login page please")); // commands do not name the work
        on(R"({"hook_event_name":"Stop","last_assistant_message":"All fixed.","background_tasks":[{}]})");
        QCOMPARE(a.state, QString("working")); // something still runs
        on(R"({"hook_event_name":"Stop","last_assistant_message":"All fixed.","background_tasks":[]})");
        QCOMPARE(a.state, QString("done"));
        QCOMPARE(a.message, QString("All fixed."));
        on(R"({"hook_event_name":"Notification","notification_type":"idle_prompt","message":"Claude is waiting for your input"})");
        QCOMPARE(a.state, QString("done"));
        on(R"({"hook_event_name":"StopFailure","error":"rate_limit"})");
        QCOMPARE(a.state, QString("failed"));
        on(R"({"hook_event_name":"UserPromptSubmit","prompt":"again","session_title":"Login"})");
        QCOMPARE(a.task(), QString("Login"));
        on(R"({"hook_event_name":"SessionEnd","reason":"clear"})");
        QVERIFY(!a.name.isEmpty());
        on(R"({"hook_event_name":"SessionStart","source":"clear"})");
        QCOMPARE(a.task(), QString());
        on(R"({"hook_event_name":"SessionEnd","reason":"prompt_input_exit"})");
        QVERIFY(a.name.isEmpty());

        QString rest;
        QCOMPARE(Agent::fromTitle(QString::fromUtf8("\u2802 Fix the tabs"), &rest), QString("working"));
        QCOMPARE(rest, QString("Fix the tabs"));
        QCOMPARE(Agent::fromTitle(QString::fromUtf8("\u2733 Fix the tabs"), &rest), QString("idle"));
        QCOMPARE(Agent::fromTitle(QString::fromUtf8("\u25d0 Fix the tabs"), &rest), QString("working")); // newer versions
        QCOMPARE(Agent::fromTitle(QString::fromUtf8("\u25d1 Fix the tabs"), &rest), QString("working"));
        QCOMPARE(rest, QString("Fix the tabs"));
        QCOMPARE(Agent::fromTitle("~/work", &rest), QString());
        QCOMPARE(rest, QString("~/work"));
    }
    // What Claude Code 2.1.355 sent, recorded, once a terminal had answered its question.
    void programsReportTheirStatus()
    {
        auto *t = show("ready");
        QTRY_VERIFY(t->screenText().contains("ready"));
        auto say = [&](const char *what) { t->printForTest("\x1b]7501;" + QByteArray(what) + "\x07"); QCoreApplication::processEvents(); };
        auto is = [&](const char *key) { return t->agent()[key].toString(); };
        say("state=idle:app=claude-code");
        QCOMPARE(is("name"), QString("claude"));
        QCOMPARE(is("state"), QString("idle"));
        t->printForTest("\x1b]0;Claude Code\x07");
        QCOMPARE(is("task"), QString());
        say("state=working:app=claude-code");
        QCOMPARE(is("state"), QString("working"));
        t->printForTest("\x1b]0;Touch the file\x07"); // no sign in front any more
        QCOMPARE(is("state"), QString("working"));
        QCOMPARE(is("task"), QString("Touch the file"));
        QCOMPARE(t->title(), QString("Touch the file"));
        say("state=blocked:app=claude-code:kind=permission:msg=YXBwcm92ZSBCYXNoOiBscw==");
        QCOMPARE(is("state"), QString("waiting"));
        QCOMPARE(is("message"), QString("approve Bash: ls"));
        say("state=working:app=claude-code");
        say("state=working:app=claude-code:id=x1:title=V2FpdA==");
        QCOMPARE(t->agent()["helpers"].toInt(), 1);
        say("state=working:app=claude-code:msg=MSBzaGVsbCBzdGlsbCBydW5uaW5n");
        QCOMPARE(is("detail"), QString("1 shell still running"));
        // The plugin adds words, and does not contradict.
        t->agentHook("claude", {{"hook_event_name", "Stop"}, {"last_assistant_message", "All there."}});
        QCOMPARE(is("state"), QString("working"));
        say("state=clear:id=x1");
        say("state=done:app=claude-code");
        QCOMPARE(is("state"), QString("done"));
        QCOMPARE(is("message"), QString("All there."));
        QCOMPARE(t->agent()["helpers"].toInt(), 0);
        t->printForTest("quiet output"); // guessing from output is over
        t->watchForTest();
        QCOMPARE(is("state"), QString("done"));
        say("state=clear");
        QCOMPARE(is("name"), QString());
        // A deploy to two places: what needs you comes first.
        say("state=working:app=deploy:progress=40");
        QCOMPARE(is("detail"), QString("40%"));
        say("state=blocked:id=eu/db:kind=auth");
        QCOMPARE(is("state"), QString("waiting"));
        QCOMPARE(is("name"), QString("deploy"));
        QCOMPARE(is("message"), QString("needs you to log in"));
        QSignalSpy turned(t, &TerminalView::agentTurned);
        t->agentSeen();
        say("state=blocked:id=us/db:kind=question:title=VVM="); // another one asks
        QCOMPARE(turned.size(), 1);
        QCOMPARE(t->agent()["unseen"].toBool(), true);
        QCOMPARE(is("task"), QString("US"));
        say("state=blocked:id=us/db:kind=question:title=VVM=");
        QCOMPARE(turned.size(), 1); // the same again
        say("state=clear:id=us");
        say("state=clear:id=eu");
        QCOMPARE(is("state"), QString("working"));
        QCOMPARE(is("task"), QString()); // that belonged to those who asked
        QCOMPARE(is("message"), QString());
        QCOMPARE(is("detail"), QString("40%"));
    }
    void everyFontIsKnownByItsName()
    {
        int n = 0;
        QVERIFY(Fonts::pack());
        for (QDirIterator it(":/axeterm/fonts", QDir::Files); it.hasNext(); ++n) {
            const QString file = it.next(), family = QRawFont(file, 12).familyName();
            Fonts::need(family);
            QVERIFY2(QFontDatabase::hasFamily(family), qPrintable(file + " is " + family));
        }
        QVERIFY(n > 20);
    }
    void silenceIsNoEndForWhoReports()
    {
        setOption("ai-agents", "cat");
        auto *t = open("cat");
        QTest::qWait(300);
        t->sendBytes("before\r");
        QTest::qWait(1500);
        t->printForTest("after");
        t->watchForTest();
        t->printForTest("\x1b]7501;state=working:app=deploy:progress=40\x07");
        QTest::qWait(4300);
        QCOMPARE(t->agent()["state"].toString(), QString("working"));
    }
    void smartSelectionIsCopied()
    {
        setOption("double-click", "smart");
        setOption("copy-on-select", true);
        auto *t = show("https://example.org/path and more");
        QTRY_VERIFY(t->screenText().contains("example.org"));
        QGuiApplication::clipboard()->setText("BEFORE");
        QTest::mouseDClick(m_win.get(), Qt::LeftButton, {}, cell(t, 10.5, .5));
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), QString("https://example.org/path"));
        QCOMPARE(t->selectedText(), QString("https://example.org/path"));
    }
    void logsKeepTheirFormatAndTheirEnd()
    {
        auto *t = open("cat");
        setOption("log-directory", m_dir.path());
        auto read = [](const QString &path) { QFile f(path); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("?"); };
        setOption("log-format", "plain");
        QString path = t->toggleLog();
        t->printForTest("first\r\nold\r\x1b[32mfi");
        t->printForTest("nal\x1b[0m");
        t->toggleLog();
        QCOMPARE(read(path), QByteArray("first\nfinal\n"));
        setOption("log-format", "raw");
        path = t->toggleLog();
        t->printForTest("one\r\n");
        setOption("log-format", "asciinema"); // for the next one
        t->printForTest("two\r\n");
        t->toggleLog();
        QCOMPARE(read(path), QByteArray("one\r\ntwo\r\n"));
        path = t->toggleLog();
        QVERIFY(path.endsWith(".cast"));
        t->toggleLog();
        QVERIFY(read(path).startsWith("{"));
    }
    void findingGoesOn()
    {
        auto *t = show("START\\r\\n"); // cat needs no more than that
        QTRY_VERIFY(t->screenText().contains("START"));
        t->search("keyword");
        QTRY_COMPARE(t->searchTotal(), 0);
        QTest::qWait(60);
        t->printForTest("keyword is here\r\n");
        QTRY_COMPARE(t->searchTotal(), 1);
        QCOMPARE(t->searchIndex(), 1);
        t->printForTest("\x1b[2J\x1b[3J\x1b[1;1Hgone");
        QTRY_COMPARE(t->searchTotal(), 0);
        // Far back, so that it takes several looks
        QByteArray much = "needle TOP\r\n";
        for (int i = 0; i < 60000; ++i) much += "0123456789012345678901234567890123456789\r\n";
        t->printForTest(much + "BOTTOM");
        t->search("needle");
        QTRY_COMPARE(t->searchIndex(), 1);
        QTRY_VERIFY(t->visibleRows().join('\n').contains("needle TOP"));
        t->endSearch();
    }
    void manyMatchesAreAllShown()
    {
        auto *t = open("cat", {1200, 700});
        QTest::qWait(100);
        const int n = 1500;
        QVERIFY(t->gridSize().width() * t->gridSize().height() > n);
        t->printForTest("\x1b[2J\x1b[H" + QByteArray(n, 'x'));
        t->search("x");
        QTRY_COMPARE(t->searchTotal(), n);
        QTRY_COMPARE(t->property("matchesShown").toInt() >= n, true);
        t->endSearch();
    }
    void screensReadAsTheyAre()
    {
        auto *t = show("A\xf0\x9f\x98\x80" "B\nC e\xcc\x81 D\n\xe6\x96\xb0\xe5\xae\xb6\nEND");
        QTRY_VERIFY(t->screenText().contains("END"));
        QCOMPARE(t->visibleRows().mid(0, 4).join('\n'), t->screenText().trimmed());
    }
    void commandsKeepTheirAccents()
    {
        auto *t = show("ready\n");
        QTRY_VERIFY(t->screenText().contains("ready"));
        const QByteArray typed = "echo cafe\xcc\x81 \xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb";
        t->printForTest("\x1b]133;A\x07$ \x1b]133;B\x07" + typed + "\r\n\x1b]133;C\x07" "end\r\n\x1b]133;D;3\x07\x1b]133;A\x07$ \x1b]133;B\x07");
        QCOMPARE(t->lastRun()["command"].toString().toUtf8(), typed);
        // A note at the prompt takes nothing away from the commands
        t->addMark("note");
        QCOMPARE(t->lastRun()["output"].toString(), QString("end"));
        t->printForTest("again\r\n\x1b]133;C\x07three\r\n");
        t->addMark("in between");
        t->printForTest("\x1b]133;D;4\x07\x1b]133;A\x07$ \x1b]133;B\x07");
        QCOMPARE(t->lastRun()["command"].toString(), QString("again"));
        QCOMPARE(t->lastRun()["output"].toString(), QString("three"));
        QCOMPARE(t->lastRun()["exit_code"].toInt(), 4);
    }
    void imagesInPiecesArriveWhole()
    {
        QImage image(10, 10, QImage::Format_ARGB32);
        image.fill(Qt::red);
        QByteArray png;
        QBuffer buffer(&png);
        QVERIFY(buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "PNG"));
        const QByteArray all = "\x1b]1337;MultipartFile=inline=1;width=4;height=2;preserveAspectRatio=0\x07\x1b]1337;FilePart=" + png.toBase64() + "\x07\x1b]1337;FileEnd\x1b\\below";
        auto *t = open("cat");
        QTest::qWait(60);
        auto at = [&] { return t->inspect()["cursor"].toString(); };
        t->printForTest("\x1b[2J\x1b[H" + all);
        const QString whole = at();
        QVERIFY(whole != "column 6, row 1");
        for (qsizetype cut = all.indexOf("FileEnd") - 8; cut < all.size(); ++cut) {
            t->printForTest("\x1b[2J\x1b[H" + all.left(cut));
            t->printForTest(all.mid(cut));
            QCOMPARE(at(), whole);
        }
    }
    void slowPastesEndWithTheirProgram()
    {
        auto *t = open("sh -c \"stty raw -echo; echo READY; exec cat > " + m_dir.filePath("keys") + "\"");
        auto keys = [&] { QFile f(m_dir.filePath("keys")); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("?"); };
        QTRY_VERIFY(t->screenText().contains("READY"));
        t->sendBytes("orig");
        QTRY_COMPARE(keys(), QByteArray("orig"));
        QGuiApplication::clipboard()->setText("slow payload");
        t->pasteSlowly();
        t->restart();
        QTRY_COMPARE(t->screenText().count("READY"), 2);
        QTest::qWait(150);
        QCOMPARE(keys(), QByteArray());
        t->pasteSlowly();
        QTRY_COMPARE(keys(), QByteArray("slow payload"));
    }
    void questionsAreAnsweredInTime()
    {
        QFile f(m_dir.filePath("config"));
        QVERIFY(f.open(QIODevice::ReadWrite));
        const QByteArray before = f.readAll();
        f.write("\ntrigger = send:y\\r ^Continue\\?\ntrigger = mark:\"tests\" ^== RUN\n");
        f.close();
        m_cfg->reload();
        QCOMPARE(m_cfg->triggers().size(), 2);
        auto *t = open("sh -c \"printf 'Conti'; sleep 0.05; printf 'nue? '; read -r a; echo GOT-$a; read -r b; echo THEN-$b; sleep 60\"");
        QTRY_VERIFY(t->screenText().contains("GOT-y"));
        QTest::qWait(400);
        QVERIFY2(!t->screenText().contains("THEN"), qPrintable(t->screenText())); // one answer, not two
        t->printForTest("\r\nnothing\r\n== RUN ok\r\nunrelated\r\nlast");
        QCOMPARE(t->marks().size(), 1);
        QCOMPARE(t->marks()[0].toMap()["text"].toString(), QString("== RUN ok"));
        QTest::qWait(1050); // once a second is enough for it
        t->printForTest("\r\n== RUN 10%\r10%\r20%\r\nxx\r== RUN late\r\nend"); // the first is painted over, the second paints over
        QCOMPARE(t->marks().size(), 2);
        QCOMPARE(t->marks()[0].toMap()["text"].toString(), QString("== RUN late")); // the latest first
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(before);
        f.close();
        m_cfg->reload();
    }
    void openedFromTheFinder()
    {
#ifndef Q_OS_MACOS
        QSKIP("only a Mac starts programs without these");
#else
        // No language: shells took every letter beyond English apart, and what tmux copied had _ for the ends of its lines (29 December 2026).
        QHash<const char *, QByteArray> was;
        for (const char *k : {"LC_ALL", "LC_CTYPE", "LANG", "PATH"}) { was[k] = qgetenv(k); qunsetenv(k); }
        const auto back = qScopeGuard([&] { for (auto it = was.cbegin(); it != was.cend(); ++it) it->isNull() ? qunsetenv(it.key()) : qputenv(it.key(), *it); });
        qputenv("PATH", "/usr/bin:/bin:/usr/sbin:/sbin");
        Platform::completeEnvironment();
        QProcess p;
        p.start("/usr/bin/locale", {"charmap"});
        QVERIFY(p.waitForFinished());
        QCOMPARE(p.readAll().trimmed().replace('"', ""), QByteArray("UTF-8"));
        for (const char *dir : {"/usr/local/bin", "/usr/bin"}) QVERIFY2(qgetenv("PATH").split(':').contains(dir), qgetenv("PATH"));
        QCOMPARE(qgetenv("PATH").split(':').contains("/opt/homebrew/bin"), QFile::exists("/opt/homebrew/bin"));
        qputenv("PATH", "/mine:/bin"); // what somebody has chosen stays
        qputenv("LANG", "de_DE.UTF-8");
        Platform::completeEnvironment();
        QCOMPARE(qgetenv("PATH"), QByteArray("/mine:/bin"));
        QCOMPARE(qgetenv("LANG"), QByteArray("de_DE.UTF-8"));
#endif
    }
    void languagesWithoutTheirCharacters()
    {
#ifdef Q_OS_MACOS
        QSKIP("names of languages are complete there");
#else
        // "en_IN" is UTF-8 without saying so, and tmux goes by the name: _ for every letter beyond English and for the ends of copied lines (31 December 2026).
        QHash<const char *, QByteArray> was;
        for (const char *k : {"LC_ALL", "LC_CTYPE", "LANG"}) { was[k] = qgetenv(k); qunsetenv(k); }
        const auto back = qScopeGuard([&] { for (auto it = was.cbegin(); it != was.cend(); ++it) it->isNull() ? qunsetenv(it.key()) : qputenv(it.key(), *it); });
        const auto after = [&](const char *key, const QByteArray &name) {
            for (const char *k : {"LC_ALL", "LC_CTYPE", "LANG"}) qunsetenv(k);
            qputenv(key, name);
            Platform::completeEnvironment();
            return QByteArray(qgetenv("LC_ALL") + '|' + qgetenv("LC_CTYPE") + '|' + qgetenv("LANG"));
        };
        QCOMPARE(after("LANG", "C.UTF-8"), QByteArray("||C.UTF-8")); // it says so already
        QCOMPARE(after("LANG", "C"), QByteArray("||C")); // somebody wants no more than that
        QCOMPARE(after("LANG", "xx_YY"), QByteArray("||xx_YY")); // nobody knows it
        QByteArray name;
        for (const char *n : {"en_IN", "hi_IN", "en_US", "de_DE"})
            if (const locale_t l = newlocale(LC_CTYPE_MASK, n, nullptr)) {
                const bool wide = !qstrcmp(nl_langinfo_l(CODESET, l), "UTF-8"), full = [&] { const locale_t f = newlocale(LC_CTYPE_MASK, (QByteArray(n) + ".UTF-8").constData(), nullptr); if (f) freelocale(f); return f != nullptr; }();
                freelocale(l);
                if (wide && full) { name = n; break; }
            }
        if (name.isEmpty()) QSKIP("no such language here");
        QCOMPARE(after("LANG", name), QByteArray("|" + name + ".UTF-8|" + name)); // only the letters: dates and words stay with what was chosen
        QCOMPARE(after("LC_CTYPE", name), QByteArray("|" + name + ".UTF-8|"));
        QCOMPARE(after("LC_ALL", name), QByteArray(name + ".UTF-8||")); // that one outdoes the others
#endif
    }
    void foldersEndWithoutASlash()
    {
        // The script that comes with systems for another terminal says "/usr/" for "/usr": the same folder twice in lists, and "//" before the names of files.
        auto *t = record("");
        const QByteArray host = QSysInfo::machineHostName().toUtf8();
        for (const auto &[said, meant] : {std::pair<QByteArray, QString>{"file://" + host + "/usr/", "/usr"}, {"file:///usr/lib//", "/usr/lib"}, {"/usr/", "/usr"}, {"file:///", "/"}}) {
            t->printForTest("\x1b]7;" + said + "\x07");
            QTRY_COMPARE(t->cwd(), meant);
        }
        t->setSsh("server", {});
        t->printForTest("\x1b]7;file://server/srv/\x07");
        QTRY_COMPARE(t->cwd(), QString("/srv"));
    }
    void whatIsRecorded()
    {
        // What was about to be taken down when somebody emptied it does not come afterwards
        auto *t = open("sh -c \"echo EARLY; sleep 0.8; echo LATEST; exec sleep 30\"");
        QTRY_VERIFY(t->screenText().contains("LATEST"));
        t->forgetFrames();
        QTest::qWait(500);
        QCOMPARE(t->frames(), 0);
        // Another size is another picture, though nothing is printed
        t = open("sleep 30");
        t->printForTest("HELLO");
        t->remember();
        QCOMPARE(t->frames(), 1);
        t->setSize({540, 480});
        QTRY_COMPARE(t->frames(), 2);
        QCOMPARE(t->frame(1)["grid"].toSize(), t->gridSize());
        QTest::qWait(400);
        QCOMPARE(t->frames(), 2); // and only once
        t->setSize({700, 480});
        const QString file = t->saveRecording(m_dir.filePath("sizes.cast")); // at once: with the size it has now
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray all = f.readAll();
        QVERIFY2(all.contains(QString("\"r\",\"%1x%2\"").arg(t->gridSize().width()).arg(t->gridSize().height()).toUtf8()), all);
    }
    void typedBelowALongPrompt()
    {
        // With a prompt of two lines there was an empty line before what is typed: "ask-before" and the suggestions did not know it (31 December 2026).
        auto *t = record("");
        for (const QByteArray &above : {QByteArray("~/work main\r\n"), QByteArray("\r\n~/work\r\nmain\r\n")}) {
            t->printForTest("\x1b[2J\x1b[H\x1b]133;A\x07" + above + "> \x1b]133;B\x07");
            QCOMPARE(t->typedNow(), QString());
            t->printForTest("git push");
            QCOMPARE(t->typedNow(), QString("git push"));
            t->printForTest(" \\\r\n\x1b]133;P;k=s\x07. \x1b]133;B\x07--all"); // and it may go on below
            QCOMPARE(t->typedNow(), QString("git push \\\n--all"));
            t->printForTest("\r\n\x1b]133;C\x07" "done\r\n\x1b]133;D;0\x07");
        }
    }
    void finishedFramesAreSeen()
    {
        // A program that draws without a pause asks us to wait again right after it is done with a frame. If we never got to draw in between, nothing
        // was seen for half a second, however fast one typed (29 December 2026). What it had finished has to be there, and nothing of the next one.
        file("config", "look = plain\nconfirm-close = false\ntrigger = highlight:#ff0000 RED\n");
        m_cfg->reload();
        auto *t = record("");
        t->printForTest("\x1b[2J\x1b[3;1HA B C\x1b[1;1HA");
        const auto glyph = [&](int x, int y) { return t->drawnForTest(x, y)["glyph"].toRectF(); };
        const QRectF a = glyph(0, 2), b = glyph(2, 2), c = glyph(4, 2);
        QVERIFY(!a.isEmpty() && a != b && b != c);
        QCOMPARE(glyph(0, 0), a);
        t->printForTest("\x1b[?2026h\x1b[1;1HB\x1b[?2026l\x1b[?2026h\x1b[1;1HC");
        QCOMPARE(glyph(0, 0), b);
        t->printForTest("\x1b[?2026l\x1b[?2026h\x1b[2J"); // and so on; colors and the order of letters belong to the same frame
        QCOMPARE(glyph(0, 0), c);
        const QString hebrew = QString::fromUtf8("\u05d0\u05d1\u05d2");
        t->printForTest("\x1b[1;1HRED " + hebrew.toUtf8() + "\x1b[5;1H\u05d0 \u05d1 \u05d2\x1b[?2026l\x1b[?2026h\x1b[2J\x1b[1;1Hnothing");
        QCOMPARE(t->drawnForTest(1, 0)["back"].value<QColor>(), QColor("#ff0000"));
        QVERIFY(t->drawnForTest(4, 0)["back"].value<QColor>() != QColor("#ff0000"));
        QVERIFY(!glyph(4, 0).isEmpty() && glyph(4, 0) != glyph(6, 0));
        QCOMPARE(glyph(4, 0), glyph(0, 4)); // from right to left: the last letter comes first
        QCOMPARE(glyph(6, 0), glyph(4, 4));
        t->printForTest("\x1b[?2026l");
        QVERIFY(t->drawnForTest(1, 0)["back"].value<QColor>() != QColor("#ff0000"));
        t->printForTest("\x1b[?2026h\x1b[1;1HA"); // one that never ends is given up
        QTRY_COMPARE_WITH_TIMEOUT(glyph(0, 0), a, 1500);
        t->printForTest("\x1b[?2026l");
    }
    void searchPathOfALoginShell()
    {
        // An app that is opened from the Finder gets four folders: no Homebrew, so neither claude nor tmux was found (29 December 2026).
        QTemporaryDir d;
        QVERIFY(QDir(d.path()).mkpath("paths.d") && QDir(d.path()).mkpath("there"));
        const auto write = [&](const QString &name, const QByteArray &data) { QFile f(d.filePath(name)); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(data); };
        write("paths", "/usr/local/bin\n/usr/bin\n/bin\n");
        write("paths.d/homebrew", "/opt/homebrew/bin\n");
        write("paths.d/10-mine", "  /opt/mine/bin  \n\nnot/a/whole/path\n/usr/bin"); // without an end of the line, and one that is there already
        QCOMPARE(Platform::searchPath("/usr/bin:/bin:/usr/sbin:/sbin", d.path(), {d.filePath("there"), d.filePath("nowhere"), "/usr/bin"}),
                 "/usr/local/bin:/usr/bin:/bin:/opt/mine/bin:/opt/homebrew/bin:/usr/sbin:/sbin:" + d.filePath("there"));
        QCOMPARE(Platform::searchPath("", d.filePath("nowhere"), {}), QString());
    }
    void wordsStayWords()
    {
        for (const QStringList &l : {QStringList{"hello", "", "two words", "x\"y", "final"}, {"", "a", ""}, {"", "", ""}, {"\"", "\"\"", "\"\"\"", "a\"", "\"a", " ", "a \" b"}})
            QCOMPARE(Platform::splitWords(Platform::joinWords(l)), l);
        for (const QString &c : {QString("vim  +3 \"my file\" "), QString("a\"b c\"d"), QString("sh -c \"echo \"\"\"hi\"\"\" there\""), QString("  "), QString()})
            QCOMPARE(Platform::splitWords(c), QProcess::splitCommand(c));
    }
    void screenReadersFindTheirPlace()
    {
        TerminalView::installAccess();
        auto *t = show("alpha beta gamma\nagain beta here\n\xe6\x96\xb0 \xf0\x9f\x98\x80 beta\nEND");
        QTRY_VERIFY(t->screenText().contains("END"));
        auto *a = QAccessible::queryAccessibleInterface(t)->textInterface();
        auto chosen = [&] { int from = -1, to = -1; a->selection(0, &from, &to); return QPair(from, to); };
        const QString all = a->text(0, a->characterCount());
        t->clearSelection();
        QCOMPARE(a->selectionCount(), 0);
        qsizetype at = -1;
        for (const QPointF &where : {QPointF(7.5, 0.5), QPointF(7.5, 1.5), QPointF(7.5, 2.5)}) {
            QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
            const QPoint p = cell(t, where.x(), where.y());
            QTest::mouseClick(m_win.get(), Qt::LeftButton, {}, p);
            QTest::mouseClick(m_win.get(), Qt::LeftButton, {}, p);
            QCOMPARE(t->selectedText(), QString("beta"));
            at = all.indexOf("beta", at + 1);
            QCOMPARE(chosen(), QPair(int(at), int(at + 4)));
            QCOMPARE(a->selectionCount(), 1);
        }
        t->clearSelection();
        // The cursor in the middle of a line, at its end, below the text, and far down
        t->printForTest("\x1b[2J\x1b[Hstart here\x1b[6D");
        QTRY_COMPARE(a->characterCount(), 10);
        QCOMPARE(a->cursorPosition(), 4);
        t->printForTest("\x1b[2C");
        QCOMPARE(a->cursorPosition(), 6);
        t->printForTest("\x1b[1;11H");
        QCOMPARE(a->cursorPosition(), 10);
        t->printForTest("\x1b[3;1Hthird\x1b[1;3H");
        QTRY_VERIFY(a->text(0, 99).endsWith("third"));
        QCOMPARE(a->cursorPosition(), 2);
        t->printForTest("\x1b[5;1H");
        QCOMPARE(a->cursorPosition(), a->characterCount());
        QByteArray much;
        for (int i = 0; i < 3000; ++i) much += "line " + QByteArray::number(i) + "\r\n";
        t->printForTest(much + "prompt$ ab\x1b[D");
        QTRY_VERIFY(a->text(0, a->characterCount()).endsWith("prompt$ ab"));
        QCOMPARE(a->cursorPosition(), a->characterCount() - 1);
        t->selectAll(); // only its end is shown
        QCOMPARE(chosen(), QPair(0, a->characterCount()));
    }
    void resettingIsForTheScreen()
    {
        auto *t = record("");
        t->setProperty("readOnly", true);
        t->printForTest("example");
        t->selectAll();
        QVERIFY(t->hasSelection());
        QGuiApplication::clipboard()->setText("precious");
        t->resetTerminal();
        QVERIFY(!t->hasSelection());
        t->copy();
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("precious"));
        QTest::qWait(150);
        QCOMPARE(keys(), QByteArray()); // the program hears nothing of it
        QVERIFY(!t->sendBytes("x"));
        QVERIFY(!t->pasteText("x", true));
        t->setProperty("readOnly", false);
        t->resetTerminal();
        QTRY_COMPARE(keys(), QByteArray("\x0c"));
    }
    void answersArriveWhole()
    {
        const QByteArray text = "caf\xc3\xa9 \xe4\xbd\xa0\xe5\xa5\xbd \x1b[31mred\x1b[0m \xf0\x9f\x98\x80\nend \x1b]0;t\x1b\\ok \xe5\xa5\xbd";
        const QString right = QString::fromUtf8("caf\xc3\xa9 \xe4\xbd\xa0\xe5\xa5\xbd red \xf0\x9f\x98\x80\nend ok \xe5\xa5\xbd");
        // A byte at a time is every way to cut it
        file("slow-ai.py", "import sys, time\nfor b in open(sys.argv[1], 'rb').read():\n    sys.stdout.buffer.write(bytes([b])); sys.stdout.flush(); time.sleep(.004)\n");
        file("answer", text);
        const QVariant was = m_cfg->value("ai-command");
        m_cfg->set("ai-command", "python3 " + m_dir.filePath("slow-ai.py") + ' ' + m_dir.filePath("answer"));
        Ai ai;
        QString got;
        QStringList ends;
        connect(&ai, &Ai::text, this, [&](const QString &t) { got += t; });
        connect(&ai, &Ai::finished, this, [&](const QString &e) { ends << e; });
        ai.ask("ok");
        QTRY_COMPARE(ends.size(), 1);
        QCOMPARE(ends[0], QString());
        QCOMPARE(got, right);
        got.clear();
        file("half.sh", "cat >/dev/null; printf 'first half'; echo 'backend ended' >&2; exit 3");
        m_cfg->set("ai-command", "sh " + m_dir.filePath("half.sh"));
        ai.ask("ok");
        QTRY_COMPARE(ends.size(), 2);
        QCOMPARE(got, QString("first half"));
        QCOMPARE(ends[1], QString("backend ended"));
        m_cfg->set("ai-command", was);
        m_cfg->unset("ai-command");
    }
    void eachCommandHasItsOwnEnd()
    {
        auto *t = show("ready");
        QTRY_VERIFY(t->screenText().contains("ready"));
        QSignalSpy done(t, &TerminalView::commandFinished);
        auto run = [](const QByteArray &name, int code) { return "\x1b]133;A\x07$ \x1b]133;B\x07" + name + "\r\n\x1b]133;C\x07out\r\n\x1b]133;D;" + QByteArray::number(code) + "\x07"; };
        t->printForTest(run("first", 3) + run("second", 7));
        QTRY_COMPARE(done.size(), 2);
        QCOMPARE(done[0][2].toString(), QString("first"));
        QCOMPARE(done[0][0].toInt(), 3);
        QCOMPARE(done[1][2].toString(), QString("second"));
        QCOMPARE(done[1][0].toInt(), 7);
    }
    void helpersDoNotAnswerForOthers()
    {
        Agent a;
        auto on = [&](const char *json) { return a.hook(QJsonDocument::fromJson(json).object()); };
        on(R"({"hook_event_name":"UserPromptSubmit","prompt":"x"})");
        on(R"({"hook_event_name":"PermissionRequest","tool_name":"Bash","tool_input":{"description":"Parent"}})");
        on(R"({"hook_event_name":"Notification","notification_type":"permission_prompt","message":"needs you"})");
        on(R"({"hook_event_name":"PreToolUse","agent_id":"helper","tool_name":"Read"})");
        on(R"({"hook_event_name":"PostToolUse","agent_id":"helper","tool_name":"Read"})");
        QCOMPARE(a.state, QString("waiting"));
        QVERIFY(a.unseen && a.message.contains("Parent"));
        on(R"({"hook_event_name":"PermissionRequest","agent_id":"helper","tool_name":"Bash","tool_input":{"description":"Child"}})");
        on(R"({"hook_event_name":"PostToolUse","tool_name":"Bash"})");
        QCOMPARE(a.state, QString("waiting")); // now for the helper
        on(R"({"hook_event_name":"PostToolUse","agent_id":"helper","tool_name":"Bash"})");
        QCOMPARE(a.state, QString("working"));
        on(R"({"hook_event_name":"Notification","notification_type":"permission_prompt","message":"needs you"})");
        QCOMPARE(a.state, QString("waiting"));
        on(R"({"hook_event_name":"PostToolUse","agent_id":"helper","tool_name":"Bash"})"); // nobody said whose it was
        QCOMPARE(a.state, QString("working"));
        on(R"({"hook_event_name":"PermissionRequest","tool_name":"Bash"})");
        on(R"({"hook_event_name":"UserPromptSubmit","prompt":"never mind"})");
        QCOMPARE(a.state, QString("working"));
        on(R"({"hook_event_name":"PostToolUse","agent_id":"helper","tool_name":"Read"})");
        QCOMPARE(a.state, QString("working"));
    }
    void whatRunsInAPipe()
    {
        auto *t = open("bash --norc --noprofile -i");
        QTRY_VERIFY(t->screenText().contains("$"));
        QTRY_COMPARE(t->busyProcess(), QString()); // a Mac's bash is still at it when the prompt is there
        t->sendBytes("true | sleep 60\r"); // the first of the two is gone at once
        QTRY_COMPARE(t->busyProcess(), QString("sleep"));
        QTRY_COMPARE(t->process(), QString("sleep"));
        t->sendBytes("\x03");
        QTRY_COMPARE(t->busyProcess(), QString());
        t->sendBytes("true | cat | (sleep 60; true)\r"); // and a group in which none has the name of the group
        QTRY_COMPARE(t->busyProcess(), QString("sleep")); // before that, parts of it could begin after Ctrl+C and go on
        t->sendBytes("\x03");
        QTRY_COMPARE(t->busyProcess(), QString());
    }
    void shellsWithSomethingToDo()
    {
        for (const char *line : {"bash", "-zsh", "/bin/bash --norc --noprofile -i", "bash -l", "zsh -o vi", "bash --rcfile some/file -i", "fish -C ls", "sh -", "elvish -norc", "bash -s one two"})
            QVERIFY2(Platform::isPrompt(Platform::splitWords(line)), line);
        for (const char *line : {"bash -c make", "bash -lc make", "sh build.sh", "/usr/bin/zsh -f build.sh one", "fish --command=ls", "vim", "", "bash -- build.sh", "bash -o vi build.sh"})
            QVERIFY2(!Platform::isPrompt(Platform::splitWords(line)), line);
        // Closing such a pane would end it, although nothing runs in the shell.
        const QString waits = file("waits.sh", "echo begun; read -r x\n");
        for (const QString &line : {"bash " + waits, QString("bash -lc \"echo begun; read -r x\"")}) {
            auto *t = open(line);
            if (!QTest::qWaitFor([&] { return t->screenText().contains("begun"); }, 20000)) QFAIL(qPrintable(line + ": " + t->screenText() + " | " + t->process() + (t->running() ? " runs" : ""))); // once in four on GitHub's Mac, 31 December 2026
            QCOMPARE(t->busyProcess(), QString("bash"));
        }
        auto *t = open("bash --norc --noprofile -i");
        QTRY_VERIFY(t->screenText().contains("$"));
        QCOMPARE(t->busyProcess(), QString());
    }
    void jobsOutOfSight()
    {
        setOption("shell-integration", false); // a suspended one is seen without any help
        auto *t = open("bash --norc --noprofile -i");
        QTRY_VERIFY(t->screenText().contains("$"));
        QCOMPARE(t->unfinished(), QStringList());
        t->sendBytes("sleep 60\r");
        QTRY_COMPARE(t->unfinished(), QStringList("sleep"));
        t->sendBytes("\x1a");
        QTRY_COMPARE(t->unfinished(), QStringList("sleep (suspended)"));
        QCOMPARE(t->busyProcess(), QString()); // the shell is at its prompt
        t->sendBytes("true | sleep 61\r");
        QTRY_COMPARE(t->unfinished(), QStringList({"sleep", "sleep (suspended)"}));
        t->sendBytes("\x03");
        t->sendBytes("fg\r");
        QTRY_COMPARE(t->unfinished(), QStringList("sleep"));
        t->sendBytes("\x03");
        QTRY_COMPARE(t->unfinished(), QStringList());
        t->sendBytes("sleep 62 &\r"); // whether this is a job or the helper of a prompt nobody has told
        QTest::qWait(400);
        QCOMPARE(t->unfinished(), QStringList());
        t->sendBytes("kill %1\r");
    }
    void silentProgramsHaveAName()
    {
        auto *t = open("sleep 60");
        QTRY_COMPARE_WITH_TIMEOUT(t->process(), QString("sleep"), 2000);
        QCOMPARE(t->title(), QString("sleep"));
    }
    void aNewPaneIsWhereItBelongs()
    {
        // Asked at once: not our own folder and name, which the process has before the program starts.
        // Signals come in between, as when another program ends.
        struct sigaction ring{}, before{};
        ring.sa_handler = [](int) {};
        ring.sa_flags = SA_RESTART;
        sigaction(SIGALRM, &ring, &before);
        const auto quiet = qScopeGuard([&] { const itimerval off{}; setitimer(ITIMER_REAL, &off, nullptr); sigaction(SIGALRM, &before, nullptr); });
#ifdef Q_OS_MACOS
        const int rounds = 200; // on 28 December 2026 one of them failed there, once in some twenty runs; since we try again 1000 were fine
#else
        const int rounds = 50;
#endif
        QStringList failed;
        for (int i = 0; i < rounds; ++i) {
            const itimerval often{{0, i < 25 ? 0 : 300}, {0, i < 25 ? 0 : 300}};
            setitimer(ITIMER_REAL, &often, nullptr);
            PtyOptions o;
            o.program = "/bin/sleep";
            o.argv = {"sleep", "5"};
            o.cwd = "/usr";
            std::string error;
            auto p = Pty::spawn(o, [](int) {}, error);
            if (!p) { failed << QString("%1: %2").arg(i).arg(QString::fromStdString(error)); continue; }
            QCOMPARE(QString::fromStdString(Pty::processCwd(p->pid())), QString("/usr"));
            QCOMPARE(QString::fromStdString(Pty::processName(p->pid())), QString("sleep"));
        }
        QVERIFY2(failed.isEmpty(), qPrintable(failed.join(", ")));
    }
    void startsAlthoughSignalsCome()
    {
#ifndef Q_OS_LINUX
        QSKIP("nothing can stand in front of the system's functions there");
#else
        // A Mac gives up when a signal comes while it opens the terminal, or while the program starts. Neither is a reason not to start.
        const auto start = [](std::string *error) {
            PtyOptions o;
            o.program = "/bin/sleep";
            o.argv = {"sleep", "5"};
            return Pty::spawn(o, [](int) {}, *error);
        };
        for (const int interruptions : {3, 300, 303, 0}) {
            g_interruptions = interruptions;
            std::string error;
            const auto p = start(&error);
            g_interruptions = 0;
            QVERIFY2(p, error.c_str());
            QCOMPARE(QString::fromStdString(Pty::processName(p->pid())), QString("sleep"));
        }
        g_interruptions = 2'000'000'000 / 100 * 100; // but if there is no end to it, it says so
        std::string error;
        QVERIFY(!start(&error));
        g_interruptions = 0;
        QVERIFY2(error.find("Interrupted") != std::string::npos, error.c_str());
#endif
    }
    void endsWhileSomebodyLooks()
    {
        // Programs end at any moment, also between two steps of looking at them. That ended all of axeTerm (28 December 2026).
        QVector<pid_t> all;
        for (int i = 0; i < 100; ++i) {
            PtyOptions o;
            o.program = QFile::exists("/bin/true") ? "/bin/true" : "/usr/bin/true";
            o.argv = {"true"};
            std::string error;
            auto p = Pty::spawn(o, [](int) {}, error);
            QVERIFY2(p, error.c_str());
            const pid_t pid = p->pid();
            while (kill(pid, 0) == 0) { // until it has gone for good
                Pty::foregroundOf(pid);
                Pty::processName(pid);
                Pty::processCwd(pid);
                Pty::commandLine(pid);
            }
            all << pid;
        }
        // And all at once, as when something is closed while a build runs
        std::atomic<bool> enough = false;
        std::thread busy([&] {
            while (!enough) if (const pid_t c = fork(); c == 0) _exit(0); else if (c > 0) waitpid(c, nullptr, 0);
        });
        for (int i = 0; i < 25; ++i) { Pty::jobsOf(getpid()); Pty::jobName(all[i]); }
        enough = true;
        busy.join();
    }
    void noRoomForOneMore()
    {
#ifndef Q_OS_LINUX
        QSKIP("counts threads as Linux does");
#endif
        if (geteuid() == 0) QSKIP("there is no limit for root");
        // The system may have room for a new program, but not for the thread that waits for its end. A pane that does not open is enough then.
        const auto count = [] {
            int n = 0;
            for (const QString &p : QDir("/proc").entryList(QDir::Dirs))
                if (const QFileInfo i("/proc/" + p); p[0].isDigit() && i.ownerId() == geteuid()) n += int(QDir("/proc/" + p + "/task").entryList(QDir::Dirs | QDir::NoDotAndDotDot).size());
            return n;
        };
        rlimit was{};
        QCOMPARE(getrlimit(RLIMIT_NPROC, &was), 0);
        const auto back = qScopeGuard([&] { setrlimit(RLIMIT_NPROC, &was); });
        int opened = 0, refused = 0;
        for (int round = 0; round < 3; ++round) {
            const int now = count();
            for (int more = -3; more < 12; ++more) {
                rlimit tight = was;
                tight.rlim_cur = rlim_t(qMax(1, now + more));
                QCOMPARE(setrlimit(RLIMIT_NPROC, &tight), 0);
                PtyOptions o;
                o.program = "/bin/sleep";
                o.argv = {"sleep", "5"};
                std::string error;
                if (Pty::spawn(o, [](int) {}, error)) ++opened;
                else { ++refused; QVERIFY(!error.empty()); }
                setrlimit(RLIMIT_NPROC, &was);
            }
        }
        qInfo("%d opened, %d refused", opened, refused);
        QVERIFY(refused > 0);
    }
    void codesInTheMiddleOfCodes()
    {
        TerminalView *t = nullptr;
        bool alternate = false;
        // Programs are read in pieces. What we do in between leaves a code that has only half arrived as it is.
        const std::pair<const char *, std::function<void()>> all[] = {
            {"clear", [&] { t->clearScreen(); }},
            {"mode", [&] { t->setMode("bracketed paste", true); t->setMode("bracketed paste", false); }},
            {"above", [&] { QVERIFY(t->clearAbove("prompt") > 0); }},
            {"fold", [&] { QVERIFY(t->fold("all") > 0); }}};
        for (const auto &[name, act] : all) {
            const auto until = [&](const QByteArray &half) {
                t = record(""); // nothing that is typed is echoed into it
                t->printForTest("\x1b[2J\x1b[Habove\r\n\r\n\x1b]133;A\x07$ \x1b]133;B\x07" "first\r\n\x1b]133;C\x07" "1\r\n2\r\n3\r\n\x1b]133;D;0\x07\x1b]133;A\x07$ \x1b]133;B\x07make\r\n\x1b]133;C\x07" + half);
                act();
            };
            until("one\x1b[38;2;10;20");
            t->printForTest("0;30mtwo\x1b[0m");
            QVERIFY2(t->screenText().contains("onetwo"), qPrintable(QString("%1: %2").arg(name, t->screenText())));
            QVERIFY2(t->contents(&alternate).contains("38;2;10;200;30mtwo"), name);
            until("\x1b]0;half a ");
            t->printForTest("title\x07");
            QCOMPARE(t->title(), QString("half a title"));
        }
        // A shell may end its marks with ESC \. When it takes the mouse back from a program that died, nothing shows of that.
        t->resetTerminal();
        t->printForTest("\x1b[?1000h\x1b]133;A\x1b\\$ ");
        QCOMPARE(t->screenText().trimmed(), QString("$"));
        // Half a character waits for its other half
        t = open("bash -c \"stty raw -echo; printf 'caf\\303'; read -n1 x; printf '\\251 done'; sleep 60\"");
        QTRY_VERIFY(t->screenText().contains("caf"));
        t->sendBytes("x");
        t->clearScreen();
        QTRY_VERIFY(t->screenText().contains("done"));
        QCOMPARE(t->screenText().trimmed(), QString::fromUtf8("caf\xc3\xa9 done"));
    }
    void resetEndsWhatHasBegun()
    {
        // As after a binary file: all that follows would be the rest of something that never ends
        auto *t = show("ready");
        QTRY_VERIFY(t->screenText().contains("ready"));
        for (const char *begun : {"\x1bXa string", "\x1bP1$rand so on", "\x1b_Ga=T,f=100;AAAA", "\x1b]0;a title", "\x1b]1337;File=inline=1:AAAA", "\x1b[38;2", "\x1b]13"}) {
            t->printForTest(begun);
            t->resetTerminal();
            t->printForTest("visible");
            QVERIFY2(t->screenText().contains("visible"), begun + 1);
        }
    }
    void timesOfAPageThatBeganAgain()
    {
        // A program may go back up. As here so after a restart: nothing is older than what is above it.
        auto *t = open("sh -c \"printf 'a\\nb\\nc\\n'; sleep 1.1; printf 'd\\ne\\n'; sleep 1.1; printf '\\033[Hf\\n'; sleep 1.1; printf 'k\\n'; sleep 60\"");
        QTRY_VERIFY(t->screenText().contains("k"));
        bool alternate = false;
        const QByteArray all = t->contents(&alternate);
        const QJsonArray times = QJsonDocument::fromJson(all.left(all.indexOf('\n'))).object().value("times").toArray();
        QVERIFY(!times.isEmpty());
        for (qsizetype i = 1; i < times.size(); ++i) QVERIFY2(times[i][1].toDouble() >= times[i - 1][1].toDouble(), QJsonDocument(times).toJson(QJsonDocument::Compact).constData());
    }
    void timesGoWithTheirLines()
    {
        // Folding, opening and clearing move lines. When each was printed goes along.
        const QString one = "printf '\\033]133;A\\007$ \\033]133;B\\007%1\\n\\033]133;C\\0071\\n2\\n3\\n\\033]133;D;0\\007'; ";
        file("steps.sh", (one.arg("a") + "sleep 1.1; " + one.arg("b") + "sleep 1.1; " + one.arg("c") + "printf '\\033]133;A\\007$ end'; sleep 60").toUtf8());
        auto *t = open("sh " + m_dir.filePath("steps.sh"));
        QTRY_VERIFY(t->screenText().contains("end"));
        const auto times = [&] { // of each line
            bool alternate = false;
            const QByteArray all = t->contents(&alternate);
            const QJsonArray l = QJsonDocument::fromJson(all.left(all.indexOf('\n'))).object().value("times").toArray();
            QList<qint64> of;
            for (int line = 0; line < t->screenText().trimmed().count('\n') + 1; ++line) {
                of << 0;
                for (const QJsonValue &v : l) if (v[0].toInt() <= line) of.last() = qint64(v[1].toDouble());
            }
            return of;
        };
        const auto before = times();
        QCOMPARE(before.size(), 13);
        QVERIFY(before[0] > 0 && before[0] < before[4] && before[4] < before[8] && before[3] == before[0]);
        QCOMPARE(t->fold("all"), 9);
        QCOMPARE(times(), (QList<qint64>{before[0], before[0], before[4], before[4], before[8], before[8], before[8]}));
        QVERIFY(t->unfold(-1));
        QCOMPARE(times(), before);
        QVERIFY(t->fold("output") > 0); // the last one only
        QCOMPARE(times().mid(0, 9), before.mid(0, 9));
        QVERIFY(t->unfold(-1));
        QCOMPARE(times(), before);
        QVERIFY(t->clearAbove("prompt") > 0);
        QCOMPARE(times(), QList<qint64>{before[12]});
    }
    void marksGoWithTheirRows()
    {
        // Development servers, among others, begin a new page where the old one is. Prompts that were there are gone, and what
        // is printed in their rows is not the output of theirs.
        auto *t = record("");
        const auto run = [&](const QByteArray &command, const QByteArray &output, const QByteArray &code = "0") {
            t->printForTest("\x1b]133;A\x07$ \x1b]133;B\x07" + command + "\r\n\x1b]133;C\x07" + output + "\x1b]133;D;" + code + "\x07");
        };
        const auto marked = [&] {
            bool alternate = false;
            QStringList l;
            const QByteArray all = t->contents(&alternate);
            for (const QJsonValue &m : QJsonDocument::fromJson(all.left(all.indexOf('\n'))).object().value("marks").toArray()) l << QString("%1 %2").arg(m["l"].toInt()).arg(m["command"].toString());
            return l;
        };
        t->printForTest("\x1b[2J\x1b[H");
        run("one", "1\r\n2\r\n3\r\n");
        run("two", "4\r\n5\r\n6\r\n");
        QCOMPARE(marked(), (QStringList{"0 one", "4 two"}));
        QCOMPARE(t->fold("output"), 3); // a line stands for these now, with a mark of its own
        run("serve", "begin\r\n\x1b[2J\x1b[Ha\r\nb\r\nc\r\nd\r\ne\r\nf\r\ng\r\nh\r\ni\r\nj\r\n", "7");
        t->printForTest("\x1b]133;A\x07$ ");
        QCOMPARE(marked(), (QStringList{"10 "}));
        QCOMPARE(t->runs(false), QVariantList());
        // What ran last is known all the same
        QCOMPARE(t->lastRun()["command"].toString(), QString("serve"));
        QCOMPARE(t->lastRun()["exit_code"].toInt(), 7);
        // Rows that only move keep theirs
        t->printForTest("\r\n");
        run("three", "x\r\ny\r\n");
        for (int i = 0; i < 40; ++i) run("many" + QByteArray::number(i), "z\r\n");
        QVERIFY(marked().contains("12 three") || marked().contains("11 three"));
        QCOMPARE(t->runs(false).size(), 41);
        QCOMPARE(t->runs(false).at(0).toMap()["output"].toString().trimmed(), QString("x\ny"));
        // As does an empty line that a prompt begins with
        t->printForTest("\x1b]133;A\x07\r\n$ \x1b]133;B\x07last\r\n\x1b]133;C\x07" "9\r\n\x1b]133;D;0\x07\x1b]133;A\x07\r\n$ ");
        QCOMPARE(t->runs(false).size(), 42);
        QCOMPARE(t->runs(false).last().toMap()["command"].toString(), QString("last"));
    }
    // The first prompt after "clear" is in the row where "clear" was typed, and that row is its own from then on.
    void clearLeavesNoMark()
    {
        auto *t = record("");
        const auto run = [&](const QByteArray &command, const QByteArray &output, const QByteArray &code) {
            t->printForTest("\x1b]133;A\x07$ \x1b]133;B\x07" + command + "\r\n\x1b]133;C\x07" + output + "\x1b]133;D;" + code + "\x07");
        };
        const auto marked = [&] {
            bool alternate = false;
            QStringList l;
            const QByteArray all = t->contents(&alternate);
            for (const QJsonValue &m : QJsonDocument::fromJson(all.left(all.indexOf('\n'))).object().value("marks").toArray()) l << QString("%1 %2 %3").arg(m["l"].toInt()).arg(m["command"].toString()).arg(m["exit"].toInt());
            return l;
        };
        t->printForTest("\x1b[2J\x1b[H");
        run("first", "1\r\n2\r\n", "0");
        run("clear", "\x1b[H\x1b[2J", "0");
        run("clear", "\x1b[H\x1b[2J", "0");
        run("make", "3\r\n4\r\n", "2");
        t->printForTest("\x1b]133;A\x07$ \x1b]133;B\x07");
        QCOMPARE(marked(), (QStringList{"0 make 2", "3  -1"}));
        // A note in the row stays, and so does the order when the text is put back
        t->addMark("look here");
        const QStringList before = marked();
        QVERIFY(t->fold("all") > 0);
        QVERIFY(t->unfold(-1));
        QCOMPARE(marked(), before);
        QCOMPARE(t->runs(false).size(), 1);
        QCOMPARE(t->runs(false).at(0).toMap()["exit_code"].toInt(), 2);
    }
    // After folding, and in a new window after a restart, the text is put back. What is typed at the prompt has to be known as that
    // afterwards: suggestions go by it, and the question before a command one does not want to run by accident.
    void whatIsTypedStaysKnown()
    {
        auto *t = record("");
        const QByteArray prompt = "\x1b]133;A\x07\x1b[1m$ \x1b[0m\x1b]133;B\x07";
        const auto last = [&] { return t->runs(false).value(0).toMap(); };
        t->printForTest("\x1b[2J\x1b[H" + prompt + "make\r\n\x1b]133;C\x07\r\none\r\n\r\ntwo\r\n\x1b]133;D;3\x07" + prompt);
        QCOMPARE(t->typedNow(), QString());
        QCOMPARE(t->fold("all"), 4); // with the empty line it begins with
        QCOMPARE(t->screenText().trimmed(), QString::fromUtf8("$ make\n▸ 4 lines\n$"));
        QCOMPARE(last()["exit_code"].toInt(), 3);
        t->printForTest("git ");
        QCOMPARE(t->typedNow(), QString("git "));
        QVERIFY(t->unfold(-1));
        QCOMPARE(last()["exit_code"].toInt(), 3);
        QCOMPARE(last()["output"].toString(), QString("one\n\ntwo"));
        QCOMPARE(t->typedNow(), QString("git "));
        // The time at the right edge was not typed
        t->printForTest("\x1b[s\x1b[40G\x1b]133;P;k=r\x07" "12:30\x1b[u\x1b]133;B\x07" "pull");
        QVERIFY(t->fold("all") > 0);
        t->printForTest("\r\n\x1b]133;C\x07" "done\r\n\x1b]133;D;0\x07" + prompt);
        QCOMPARE(t->lastRun()["command"].toString(), QString("git pull"));
        // Colors, wide letters, a line that wraps, and a second one
        t->printForTest(QString::fromUtf8("\u001b[32mcommit\u001b[0m -m '界e\u0301' && echo ").toUtf8() + QByteArray(150, 'x') + "\r\n\x1b]133;A;k=s\x07> \x1b]133;B\x07" "y ");
        const QString typed = t->typedNow(), shown = t->screenText();
        QVERIFY2(typed.startsWith(QString::fromUtf8("commit -m '界e\u0301' && echo xxx")) && typed.endsWith("xxx\ny "), qPrintable(typed));
        bool alternate = false;
        const auto text = [&] { const QByteArray all = t->contents(&alternate); return all.mid(all.indexOf('\n')); };
        QVERIFY(t->unfold(-1));
        const QByteArray colored = text();
        QVERIFY(t->fold("all") > 0);
        QCOMPARE(t->typedNow(), typed);
        QCOMPARE(t->screenText(), shown);
        QVERIFY(t->unfold(-1));
        QCOMPARE(t->typedNow(), typed);
        QCOMPARE(text(), colored);
        t->printForTest("z");
        QCOMPARE(t->typedNow(), typed + 'z');
        // A command that has printed nothing so far: what comes is its output
        t->printForTest("\r\n\x1b]133;C\x07");
        QVERIFY(t->fold("all") > 0);
        t->printForTest("late\r\n\x1b]133;D;0\x07" + prompt);
        QCOMPARE(t->runs(false).last().toMap()["output"].toString().trimmed(), QString("late"));
    }
    void partsOfACharacterStayTogether()
    {
        // Characters of several parts, from another font than the main one: each part was put into the middle by itself.
        Fonts::need("unscii"); // says it has some of them, but cannot put them together: without a better font only boxes are left
        GlyphCache::Key k;
        k.family = m_cfg->value("font-family").toString();
        k.pixelSize = 60;
        GlyphCache cache(k);
        const double cw = cache.cellWidth();
        const auto parts = [&](const QString &text, bool wide) { return cache.shape(text, QList<quint16>(text.size(), 0), 0, wide); };
        const auto has = [](QFontDatabase::WritingSystem s) { const QStringList l = QFontDatabase::families(s); return std::any_of(l.cbegin(), l.cend(), [](const QString &f) { return !f.startsWith("unscii"); }); };
        const auto left = [](const ShapedGlyph &g) { return g.dx + g.rect.dx; };
        const auto right = [&](const ShapedGlyph &g) { return left(g) + g.rect.w; };
        int looked = 0;
        if (has(QFontDatabase::Devanagari)) {
            ++looked;
            const auto hi = parts(QString::fromUtf8("\u0939\u093f"), true); // the vowel stands before its letter
            QCOMPARE(hi.size(), 2);
            QVERIFY2(hi[1].dx - hi[0].dx > cw * 0.35, qPrintable(QString("%1 after %2, a cell is %3").arg(hi[1].dx).arg(hi[0].dx).arg(cw)));
            const auto ka = parts(QString::fromUtf8("\u0915"), false); // wider than its cell: narrower then, but as high
            QVERIFY2(right(ka[0]) < cw * 1.1, qPrintable(QString("%1 of %2").arg(right(ka[0])).arg(cw)));
            const auto na = parts(QString::fromUtf8("\u0928"), false);
            QVERIFY2(std::abs(ka[0].rect.dy - na[0].rect.dy) <= 2, qPrintable(QString("%1 and %2").arg(ka[0].rect.dy).arg(na[0].rect.dy))); // the line on top goes on
            QVERIFY(left(na[0]) < cw * 0.08 && right(na[0]) > cw * 0.92); // and has no gaps
        }
        if (has(QFontDatabase::Tamil)) {
            ++looked;
            for (const auto &g : parts(QString::fromUtf8("\u0bae\u0bca"), true)) QVERIFY2(left(g) > -cw * 0.1 && right(g) < cw * 2.1, qPrintable(QString("%1 to %2 of %3").arg(left(g)).arg(right(g)).arg(2 * cw)));
        }
        if (has(QFontDatabase::Thai)) {
            ++looked;
            const auto thi = parts(QString::fromUtf8("\u0e17\u0e35\u0e48"), false); // two signs, one above the other
            QCOMPARE(thi.size(), 3);
            const auto top = [](const ShapedGlyph &g) { return g.dy + g.rect.dy; };
            QVERIFY2(top(thi[2]) + thi[2].rect.h <= top(thi[1]) + 3, qPrintable(QString("%1 high at %2, and the one below at %3").arg(thi[2].rect.h).arg(top(thi[2])).arg(top(thi[1]))));
        }
        // An accent that only another font has goes to its letter, not to the one before
        const QRawFont main = QRawFont::fromFont(QFont(k.family));
        for (const char32_t accent : {U'\u20d7', U'\u20db', U'\u20f0', U'\u1dc4', U'\u0363'}) {
            const auto x = parts("x" + QString::fromUcs4(&accent, 1), false);
            for (const ShapedGlyph &g : x) QVERIFY2(right(g) < cw * 1.3, qPrintable(QString("U+%1 is on the next one").arg(uint(accent), 4, 16))); // not even if no font has it
            if (main.supportsCharacter(accent) || x.size() != 2) continue;
            ++looked;
            const double middle = (left(x[1]) + right(x[1])) / 2;
            QVERIFY2(middle > cw * 0.2 && middle < cw * 0.9, qPrintable(QString("U+%1 at %2 of %3").arg(uint(accent), 4, 16).arg(middle).arg(cw)));
        }
        if (!looked) QSKIP("no fonts for these here");
    }
    void orderOfMixedText_data()
    {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("shown");
        const auto row = [](const char *name, const char16_t *typed, const char16_t *shown) { QTest::newRow(name) << QString::fromUtf16(typed) << QString::fromUtf16(shown); };
        row("none", u"abc def", u"abc def");
        row("a word", u"abc \u05d0\u05d1\u05d2 def", u"abc \u05d2\u05d1\u05d0 def");
        row("two words", u"\u05d0\u05d1 \u05d2\u05d3", u"\u05d3\u05d2 \u05d1\u05d0");
        row("a number", u"\u05d0\u05d1 12.5 \u05d2", u"\u05d2 12.5 \u05d1\u05d0");
        row("percent", u"\u05d0 50% \u05d1", u"\u05d1 50% \u05d0");
        row("arabic numbers", u"\u0627 \u0661\u0662 \u0628", u"\u0628 \u0661\u0662 \u0627");
        row("brackets", u"\u0645 (\u062a\u0647) \u0634", u"\u0634 (\u0647\u062a) \u0645"); // each faces its text
        row("brackets around latin", u"\u0645 (Go) \u0634", u"\u0645 (Go) \u0634"); // they are latin as well, and part the two words
        row("quotes at the edge", u"\u00ab\u0645\u062a\u00bb", u"\u00ab\u062a\u0645\u00bb");
        row("end of a sentence", u"\u05d0\u05d1.", u"\u05d1\u05d0.");
        row("a table", u"\u2502 \u05d0\u05d1 \u2502 \u05d2\u05d3 \u2502", u"\u2502 \u05d1\u05d0 \u2502 \u05d3\u05d2 \u2502"); // its columns stay
        row("two columns", u"\u05d0\u05d1  \u05d2\u05d3", u"\u05d1\u05d0  \u05d3\u05d2");
        row("a wide one", u"\u05d0\u6f22\u05d1", u"\u05d0\u6f22\u05d1"); // from left to right itself, so it parts them
        row("a face", u"\u05d0\u263a\u05d1", u"\u05d1\u263a\u05d0");
    }
    void orderOfMixedText()
    {
        QFETCH(QString, typed);
        QFETCH(QString, shown);
        QList<Bidi::Cell> row;
        QList<uint> chars;
        for (const uint c : typed.toUcs4()) {
            const int width = c == 0x6f22 || c == 0x263a ? 2 : 1;
            row << Bidi::Cell{char32_t(c), width};
            chars << c;
            if (width == 2) { row << Bidi::Cell{U' ', 0}; chars << 0; }
        }
        const Bidi b(row);
        QList<uint> out(row.size(), '?');
        for (int i = 0; i < row.size(); ++i) {
            out[b.shown(i)] = b.back(i) && QChar::hasMirrored(chars[i]) ? QChar::mirroredChar(chars[i]) : chars[i];
            QCOMPARE(b.meant(b.shown(i)), i);
        }
        out.removeAll(0);
        QCOMPARE(QString::fromUcs4(reinterpret_cast<const char32_t *>(out.constData()), out.size()), shown);
    }
    void textFromRightToLeft()
    {
        auto *t = record("");
        const QByteArray line = QString::fromUtf16(u"abc \u05d0\u05d1\u05d2 def").toUtf8();
        const auto print = [&](const QByteArray &b) { t->printForTest("\x1b[0m\x1b[2J\x1b[H" + b); QCoreApplication::processEvents(); t->drawnForTest(0, 0); };
        const auto glyph = [&](int x) { return t->drawnForTest(x, 0)["glyph"].toRectF(); };
        const auto back = [&](int x) { return t->drawnForTest(x, 0)["back"].value<QColor>(); };
        QList<QRectF> alone;
        for (const char16_t c : {u'\u05d0', u'\u05d1', u'\u05d2'}) { print(QString(QChar(c)).toUtf8()); alone << glyph(0); }
        QVERIFY(alone[0] != alone[1] && alone[1] != alone[2]);
        print(line + "\x1b[1;20H");
        QCOMPARE((QList<QRectF>{glyph(6), glyph(5), glyph(4)}), alone);
        // Its color goes with the letter
        print("abc \x1b[41m" + line.mid(4, 2) + "\x1b[0m" + line.mid(6) + "\x1b[1;20H");
        const QColor red = back(6);
        QVERIFY(red != back(4) && back(4) == back(5));
        // The cursor is on the letter that it stands before
        print(line + "\x1b[1;5H");
        const double cw = t->cellSize().width(), left = t->cursorRect().x();
        print("\x1b[1;1H");
        QCOMPARE(qRound((left - t->cursorRect().x()) / cw), 6);
        // What is marked is what was meant, in the order it was written
        print(line + "\x1b[1;20H");
        const auto at = [&](double column) { return cell(t, column, 0.5); };
        for (int i = 0; i < 2; ++i) QTest::mouseClick(m_win.get(), Qt::LeftButton, {}, at(5.5));
        QCOMPARE(t->selectedText(), QString::fromUtf16(u"\u05d0\u05d1\u05d2"));
        QVERIFY(back(4) != back(1) && back(4) == back(6));
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        QTest::mousePress(m_win.get(), Qt::LeftButton, {}, at(6.9));
        QTest::mouseMove(m_win.get(), at(6.5));
        QTest::mouseMove(m_win.get(), at(5.1));
        QTest::mouseRelease(m_win.get(), Qt::LeftButton, {}, at(5.1));
        QCOMPARE(t->selectedText(), QString::fromUtf16(u"\u05d0\u05d1"));
        // A program is told of its own columns
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        t->clearSelection();
        QFile::resize(m_dir.filePath("keys"), 0);
        t->printForTest("\x1b[?1000h\x1b[?1006h");
        QTest::mouseClick(m_win.get(), Qt::LeftButton, {}, at(6.5));
        QTRY_VERIFY(keys().contains("\x1b[<0;5;1M"));
        // And it can be switched off
        m_cfg->set("right-to-left", false);
        print(line + "\x1b[1;20H");
        QCOMPARE((QList<QRectF>{glyph(4), glyph(5), glyph(6)}), alone);
        m_cfg->unset("right-to-left");
    }
    void joinedLettersReachEachOther()
    {
        if (QFontDatabase::families(QFontDatabase::Arabic).isEmpty()) QSKIP("no font for it here");
        GlyphCache::Key k;
        k.family = m_cfg->value("font-family").toString();
        k.pixelSize = 60;
        GlyphCache cache(k);
        const double cw = cache.cellWidth();
        const auto word = [&](const QString &s) { QList<quint16> cells; for (int i = 0; i < s.size(); ++i) cells << quint16(i); return cache.shape(s, cells, 0, false, true); };
        // From the left edge of the whole word to its right one there is no gap where letters join
        const QString s = QString::fromUtf16(u"\u0628\u0633\u0645"); // three that all join
        QList<std::pair<double, double>> parts;
        for (const ShapedGlyph &g : word(s)) { const double x = (2 - g.cell) * cw + g.dx + g.rect.dx; if (g.rect.h > 4) parts << std::pair(x + 1, x + g.rect.w - 1); } // cells are counted from the right
        std::sort(parts.begin(), parts.end());
        QVERIFY(!parts.isEmpty());
        double reached = parts[0].second;
        for (const auto &p : std::as_const(parts)) { QVERIFY2(p.first <= reached + 1.5, qPrintable(QString("a gap from %1 to %2").arg(reached).arg(p.first))); reached = qMax(reached, p.second); }
        QVERIFY2(parts[0].first > -cw * 0.3 && reached < cw * 3.3, qPrintable(QString("from %1 to %2 of %3").arg(parts[0].first).arg(reached).arg(3 * cw)));
        // Lam and alef are one sign for two cells
        const auto both = word(QString::fromUtf16(u"\u0644\u0627"));
        double from = 1e9, to = -1e9;
        for (const ShapedGlyph &g : both) { const double x = (1 - g.cell) * cw + g.dx + g.rect.dx; from = qMin(from, x); to = qMax(to, x + g.rect.w); }
        QVERIFY2(from > -cw * 0.3 && to < cw * 2.3 && to - from > cw * 0.7, qPrintable(QString("%1 to %2").arg(from).arg(to)));
    }
    void joinedCharactersTakeOnePlace()
    {
        auto *t = show("");
        auto column = [&](const QByteArray &s) { t->printForTest("\x1b[2J\x1b[H" + s); return t->inspect()["cursor"].toString().section(',', 0, 0); };
        const QByteArray woman = "\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb", flag = "\xf0\x9f\x87\xae\xf0\x9f\x87\xb3", heart = "\xe2\x9d\xa4\xef\xb8\x8f";
        for (const char *reset : {"", "\033c", "\033[!p"}) {
            t->printForTest(reset);
            QCOMPARE(column(woman), QString("column 3"));
            QCOMPARE(column(flag), QString("column 3"));
            QCOMPARE(column(heart), QString("column 3"));
            QCOMPARE(column("e\xcc\x81"), QString("column 2"));
        }
        m_cfg->set("grapheme-width-method", "legacy");
        QCOMPARE(column(woman), QString("column 5"));
        m_cfg->unset("grapheme-width-method");
        QCOMPARE(column(woman), QString("column 3"));
    }
    void inputMethodsFollowTheRules()
    {
        auto *t = record("");
        auto commit = [&](const char *s) { QInputMethodEvent e; e.setCommitString(QString::fromUtf8(s)); QCoreApplication::sendEvent(t, &e); };
        t->printForTest("some words");
        t->selectAll();
        commit("\xe6\x96\xb0");
        QTRY_COMPARE(keys(), QByteArray("\xe6\x96\xb0"));
        QVERIFY(!t->hasSelection()); // as when typing
        t->setProperty("copyMode", true);
        QVERIFY(t->property("copyMode").toBool());
        commit("no");
        t->setProperty("copyMode", false);
        t->setProperty("readOnly", true);
        t->selectAll();
        commit("no");
        QVERIFY(t->hasSelection());
        t->setProperty("readOnly", false);
        commit("y");
        QTRY_COMPARE(keys(), QByteArray("\xe6\x96\xb0y"));
    }
    void programsLearnThatWeListen()
    {
        file("ask.sh", "stty raw -echo; printf '\\033]7501;?\\007'; head -c 12 | od -An -c | tr -d ' \\n'; sleep 60");
        auto *t = open("sh " + m_dir.filePath("ask.sh"));
        QTRY_VERIFY(t->screenText().contains("]7501;?:sta"));
    }
    void everyLastWordArrives()
    {
        // More than one look at the pty takes in, printed right before the end. Nobody looks before it is over.
        file("flood.sh", "i=0; while [ $i -lt 40 ]; do head -c 1500 /dev/zero | tr '\\0' x; echo; i=$((i+1)); done; echo the-last-word");
        auto *t = open("sh " + m_dir.filePath("flood.sh"));
        t->setProperty("hold", true);
        QTest::qSleep(700); // as a busy computer would
        QTRY_VERIFY(t->screenText().contains("finished with code"));
        QVERIFY2(t->screenText().contains("the-last-word"), qPrintable(t->screenText().right(200)));
    }
    void agentAsTheProgramOfAPane()
    {
        auto *t = show("ready"); // no shell to go back to
        QTRY_VERIFY(t->screenText().contains("ready"));
        t->agentHook("claude", {{"hook_event_name", "UserPromptSubmit"}, {"prompt", "Stay"}});
        t->printForTest("more output");
        QTest::qWait(400);
        QCOMPARE(t->agent()["task"].toString(), QString("Stay"));
    }
    void tmuxLayouts()
    {
        const QVariantMap one = Tmux::parseLayout("b25d,80x24,0,0,7");
        QCOMPARE(one["pane"].toString(), QString("%7"));
        QCOMPARE(one["columns"].toInt(), 80);
        const QVariantMap m = Tmux::parseLayout("4f3a,120x40,0,0{40x40,0,0,1,79x40,41,0[79x20,41,0,2,79x9,41,21,3,79x9,41,31,4]}");
        QCOMPARE(m["across"].toBool(), true);
        QCOMPARE(m["a"].toMap()["pane"].toString(), QString("%1"));
        const QVariantMap right = m["b"].toMap();
        QCOMPARE(right["across"].toBool(), false);
        QCOMPARE(right["a"].toMap()["pane"].toString(), QString("%2"));
        QCOMPARE(right["b"].toMap()["b"].toMap()["pane"].toString(), QString("%4"));
        QCOMPARE(right["b"].toMap()["a"].toMap()["rows"].toInt(), 9);
        for (const char *junk : {"", "x", "1,", "1,2x3,0,0{", "1,2x3,0,0{{{{", "1,9x9,0,0[1x1", "%%%", "1,80x24,0,0", "1,80x24,0,0{40x24,0,0,1,39x24,41,0}"}) QCOMPARE(Tmux::parseLayout(junk), QVariantMap());
        QCOMPARE(Tmux::unescape("a\\033[1mb\\134c\\012"), QByteArray("a\x1b[1mb\\c\n"));
    }
    void secretsStayHere()
    {
        const QString t = Ai::redact("export AWS=AKIAIOSFODNN7EXAMPLE\npassword: hunter22\nhttps://me:s3cret@host/x\n"
                                     "Authorization: Bearer abcdef123456\nghp_abcdefghijklmnopqrstuvwxyz0123456789\nnothing special here");
        for (const char *s : {"AKIAIOSFODNN7EXAMPLE", "hunter22", "s3cret", "abcdef123456", "ghp_abc"}) QVERIFY2(!t.contains(s), s);
        QVERIFY(t.contains("nothing special here") && t.contains("host/x"));
        QVERIFY(!Ai::redact("-----BEGIN OPENSSH PRIVATE KEY-----\nabc\n-----END OPENSSH PRIVATE KEY-----").contains("abc"));
        // Reads what others wrote, so it gets no tools.
        QVERIFY(Ai::commandFor("claude").join(' ').contains("--safe-mode --tools  --no-session"));
        QCOMPARE(Ai::commandFor("ollama run x"), QStringList({"ollama", "run", "x"}));
    }
    void knowsTheTypedCommand()
    {
        file("prompt", "\x1b]133;A\x07me@box $ \x1b]133;B\x07ls -la  | wc\r\n\x1b]133;C\x07" "out one\r\nout two\r\n\x1b]133;D;3\x07\x1b]133;A\x07me@box $ \x1b]133;B\x07");
        file("say.sh", "sleep 0.2; cat " + m_dir.path().toUtf8() + "/prompt; sleep 60");
        auto *t = open("sh " + m_dir.filePath("say.sh"));
        QSignalSpy started(t, &TerminalView::commandStarted);
        QTRY_COMPARE(started.size(), 1);
        QCOMPARE(started[0][0].toString(), QString("ls -la  | wc"));
        QTRY_VERIFY(t->screenText().contains("out two"));
        const QVariantMap r = t->lastRun();
        QCOMPARE(r["command"].toString(), QString("ls -la  | wc"));
        QCOMPARE(r["exit_code"].toInt(), 3);
        QCOMPARE(r["output"].toString().trimmed(), QString("out one\nout two"));
    }
    void otherAppsCanReadIt()
    {
        TerminalView::installAccess();
        auto *t = show("readable text");
        QTRY_VERIFY(t->screenText().contains("readable text"));
        auto *a = QAccessible::queryAccessibleInterface(t);
        QVERIFY(a && a->isValid());
        #ifdef Q_OS_MACOS
        QCOMPARE(a->role(), QAccessible::EditableText);
#else
        QCOMPARE(a->role(), QAccessible::Terminal);
#endif
        QVERIFY(a->textInterface());
        QTRY_VERIFY(a->textInterface()->text(0, a->textInterface()->characterCount()).contains("readable text"));
        t->selectAll();
        int from = -1, to = -1;
        a->textInterface()->selection(0, &from, &to);
        QVERIFY(to > from);
        QVERIFY(!a->rect().isEmpty());
    }
    void readOnlyPane()
    {
        auto *t = record("");
        t->setProperty("readOnly", true);
        QSignalSpy blocked(t, &TerminalView::inputBlocked);
        QTest::keyClick(m_win.get(), Qt::Key_A);
        t->pasteText("pasted");
        t->sendEscaped("sent");
        QCOMPARE(blocked.size(), 3);
        t->setProperty("readOnly", false);
        QTest::keyClick(m_win.get(), Qt::Key_B);
        QTRY_COMPARE(keys(), QByteArray("b"));
    }
    void clickMovesTheCursor()
    {
        QFile::remove(m_dir.filePath("keys"));
        file("prompt", "\x1b]133;A\x07$ \x1b]133;B\x07hello");
        file("ask.sh", QString("stty raw -echo; cat %1/prompt; exec cat > %1/keys").arg(m_dir.path()).toUtf8());
        auto *t = open("sh " + m_dir.filePath("ask.sh"));
        QTRY_VERIFY(t->screenText().contains("hello"));
        QTRY_VERIFY(QFile::exists(m_dir.filePath("keys")));
        QTest::qWait(50);
        QTest::mouseClick(m_win.get(), Qt::LeftButton, {}, cell(t, 4.5, 0.5));
        QTRY_COMPARE(keys(), QByteArray("\x1b[D").repeated(3));
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 20);
        QTest::mouseClick(m_win.get(), Qt::LeftButton, {}, cell(t, 30.5, 0.5)); // nothing there to go to
        QTest::qWait(50);
        QCOMPARE(keys(), QByteArray("\x1b[D").repeated(3));
    }
    void logsAndSavedOutput()
    {
        setOption("log-directory", m_dir.filePath("logs"));
        show("to the log\r\n");
        QTRY_VERIFY(!QDir(m_dir.filePath("logs")).isEmpty());
        const QFileInfo log = QDir(m_dir.filePath("logs")).entryInfoList(QDir::Files).value(0);
        QCOMPARE(log.permissions() & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
        auto *t = m_win->contentItem()->findChild<TerminalView *>();
        if (!t) t = qobject_cast<TerminalView *>(m_win->contentItem()->childItems().value(0));
        QTRY_VERIFY(t->screenText().contains("to the log"));
        QVERIFY(t->property("logging").toBool());
        QCOMPARE(t->toggleLog(), QString());
        QFile f(log.filePath());
        QVERIFY(f.open(QIODevice::ReadOnly) && f.readAll().contains("to the log"));
    }
    // One line of a log can be long, and goes to it in pieces.
    void longLinesInALog()
    {
        setOption("log-format", "plain");
        setOption("log-name", "long");
        auto *t = open("sleep 60");
        setOption("log-directory", m_dir.filePath("long"));
        const auto logged = [&](const QList<QByteArray> &pieces) {
            QFile f(t->toggleLog());
            for (const QByteArray &b : pieces) t->printForTest(b);
            t->toggleLog();
            const QByteArray all = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("cannot be read");
            f.remove();
            return all;
        };
        const QByteArray full(65536, 'Z');
        for (int more : {0, 1, 70000}) {
            QList<QByteArray> l;
            for (int i = 0; i < 16; ++i) l << full;
            l << QByteArray(more, 'Y');
            QByteArray want = l.join() + "DONE\n";
            QVERIFY(logged(l + QList<QByteArray>{"DONE\n"}) == want);
            l.last() += "DONE\n";
            QVERIFY(logged(l) == want);
        }
        // Neither a character nor a code is torn apart where a piece ends.
        for (const QByteArray &odd : {QByteArray("\xe6\x9d\xb1"), QByteArray("\x1b[31m"), QByteArray("\x1b]0;title\x07"), QByteArray("\x1b]0;title\x1b\\"), QByteArray("\r")})
            for (int cut = 1; cut < qMax(2, int(odd.size())); ++cut) {
                QList<QByteArray> l;
                for (int i = 0; i < 16; ++i) l << full;
                l << odd.first(cut) << odd.mid(cut) + "end\n";
                const QByteArray want = l.first(16).join() + (odd == "\r" ? QByteArray("\n") : odd[0] == '\x1b' ? QByteArray() : odd) + "end\n"; // what is in the file already stays
                const QByteArray got = logged(l);
                QVERIFY2(got == want, qPrintable(QString("%1 cut at %2: %3 for %4 bytes").arg(QString::fromLatin1(odd.toPercentEncoding())).arg(cut).arg(got.size()).arg(want.size())));
            }
        // A bar that is drawn again and again is one line, however long that goes on.
        QList<QByteArray> bar;
        for (int i = 0; i < 40; ++i) bar << ("\r" + QByteArray(60, char('a' + i % 26))).repeated(700); // one that has room in a row
        QCOMPARE(logged(bar + QList<QByteArray>{"\n"}), QByteArray(60, char('a' + 39 % 26)) + '\n');
    }
    void recordingsKnowTheSize()
    {
        setOption("log-format", "asciinema");
        setOption("log-name", "project");
        auto *t = open("sleep 60");
        setOption("log-directory", m_dir.filePath("casts"));
        const auto lines = [](const QString &path) {
            QFile f(path);
            QList<QByteArray> l = f.open(QIODevice::ReadOnly) ? f.readAll().trimmed().split('\n') : QList<QByteArray>();
            return l;
        };
        const QString one = t->toggleLog();
        t->printForTest("FIRST");
        t->setSize({285, 235});
        QTest::qWait(20);
        t->printForTest("SECOND");
        t->toggleLog();
        const QString grid = t->inspect()["grid"].toString().remove(' ').replace(QChar(0xd7), 'x');
        const QList<QByteArray> l = lines(one);
        QCOMPARE(l.size(), 4);
        QVERIFY(l[1].contains("FIRST") && l[3].contains("SECOND"));
        const QJsonArray r = QJsonDocument::fromJson(l[2]).array();
        QCOMPARE(r[1].toString(), QString("r"));
        QCOMPARE(r[2].toString(), grid);
        // The next one with this name is another recording.
        const QString two = t->toggleLog();
        t->printForTest("THIRD");
        t->toggleLog();
        QVERIFY(two != one && two.endsWith(".cast"));
        QCOMPARE(lines(one).size(), 4);
        QCOMPARE(lines(two).size(), 2);
        const QJsonObject head = QJsonDocument::fromJson(lines(two)[0]).object();
        QCOMPARE(QString("%1x%2").arg(head["width"].toInt()).arg(head["height"].toInt()), grid);
        // Text goes on where it was, and knows nothing of sizes.
        setOption("log-format", "plain");
        const QString text = t->toggleLog();
        t->printForTest("one\r\n");
        t->setSize({500, 300});
        t->toggleLog();
        QCOMPARE(t->toggleLog(), text);
        t->printForTest("two\r\n");
        t->toggleLog();
        QCOMPARE(lines(text), QList<QByteArray>({"one", "two"}));
    }
    void pastingIsAnAnswer()
    {
        Config *c = m_cfg.get();
        file("config", "look = ibm-3278\nconfirm-close = false\ntrigger = send:y\\r ^Continue\\?\n");
        c->reload();
        auto *t = record("");
        t->printForTest("\r\nContinue? ");
        QVERIFY(t->pasteText("n", true));
        QTest::qWait(400);
        QCOMPARE(keys(), QByteArray("n"));
        t->printForTest("\r\nContinue? "); // and the next question is another one
        QTRY_COMPARE(keys(), QByteArray("ny\r"));
        file("config", "look = ibm-3278\nconfirm-close = false\n");
        c->reload();
    }
    void answersDoNotReachTheNextProgram()
    {
        Config *c = m_cfg.get();
        file("config", "look = ibm-3278\nconfirm-close = false\ntrigger = send:AutoReply\\r ^Continue\\?\n");
        c->reload();
        for (bool restart : {true, false}) {
            auto *t = open("sleep 30");
            const QString next = "sh -c \"stty raw -echo; echo READY; exec cat > " + m_dir.filePath("next") + "\"";
            QFile::remove(m_dir.filePath("next"));
            if (!restart) { t->setProperty("command", next); t->restart(); QTRY_VERIFY(t->screenText().contains("READY")); }
            t->printForTest("Continue? \r\n");
            if (restart) { t->setProperty("command", next); t->restart(); QTRY_VERIFY(t->screenText().contains("READY")); }
            QTest::qWait(300);
            QFile f(m_dir.filePath("next"));
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), restart ? QByteArray() : QByteArray("AutoReply\r"));
        }
        file("config", "look = ibm-3278\nconfirm-close = false\n");
        c->reload();
    }
    void lastRunIsOfOneCommand()
    {
        auto *t = open("sleep 30");
        const QByteArray prompt = "\x1b]133;A\x07$ \x1b]133;B\x07";
        const auto last = [&] { const QVariantMap m = t->lastRun(); return m["command"].toString() + '|' + m["output"].toString().trimmed() + '|' + m["exit_code"].toString(); };
        t->printForTest(prompt + "earlier\r\n\x1b]133;C\x07" "FIRST\r\n\x1b]133;D;0\x07" + prompt);
        QCOMPARE(last(), QString("earlier|FIRST|0"));
        QString told;
        QObject here; // the last one may be told when this is over
        connect(t, &TerminalView::commandFinished, &here, [&] { told = last(); });
        t->printForTest("current\r\n\x1b]133;C\x07" "SECOND\r\n\x1b]133;D;7\x07");
        QCOMPARE(last(), QString("current|SECOND|7"));
        QTRY_COMPARE(told, QString("current|SECOND|7"));
        t->printForTest(prompt);
        QCOMPARE(last(), QString("current|SECOND|7"));
        t->printForTest("\r\n" + prompt + "\r\n" + prompt); // Return on its own
        QCOMPARE(last(), QString("current|SECOND|7"));
        t->printForTest("silent\r\n\x1b]133;C\x07\x1b]133;D;1\x07");
        QCOMPARE(last(), QString("silent||1"));
        t->printForTest(prompt);
        QCOMPARE(last(), QString("silent||1"));
        t->printForTest("exit\r\n\x1b]133;C\x07logout\r\n");
        QCOMPARE(last(), QString("exit|logout|-1"));
    }
    void longCommandsAreRead()
    {
        const QByteArray prompt = "\x1b]133;A\x07$ \x1b]133;B\x07";
        for (const QSize size : {QSize(800, 480), QSize(800, 1400)}) {
            auto *t = open("sleep 30", size);
            const int cols = t->gridSize().width(), rows = t->gridSize().height();
            for (int n : {1, rows - 2, rows - 1, rows, 37, 38, 39, 40, 41, 120}) {
                for (int less : {0, 7}) { // and where it ends just at the edge: "$ echo " are seven
                    QSignalSpy began(t, &TerminalView::commandStarted), ended(t, &TerminalView::commandFinished);
                    const QByteArray command = "echo " + QByteArray(n * cols - less, 'a');
                    t->printForTest("\x1b[2J\x1b[3J\x1b[H" + prompt + command + "\r\n\x1b]133;C\x07RESULT\r\n\x1b]133;D;0\x07" + prompt);
                    QCoreApplication::processEvents();
                    const QVariantMap m = t->lastRun();
                    const QByteArray at = QByteArray::number(rows) + " rows, " + QByteArray::number(n) + " of command, less " + QByteArray::number(less);
                    QVERIFY2(m["command"].toString().toUtf8() == command, at);
                    QVERIFY2(m["output"].toString().trimmed() == "RESULT", at);
                    QCOMPARE(began.size(), 1);
                    QCOMPARE(ended.size(), 1);
                }
            }
            // One that printed nothing does not take what the next one did.
            t->printForTest("\x1b[2J\x1b[3J\x1b[H" + prompt + "silent\r\n\x1b]133;C\x07\x1b]133;D;0\x07" + prompt + "loud\r\n\x1b]133;C\x07LOUD\r\n\x1b]133;D;0\x07" + prompt);
            QCOMPARE(t->runAt(0)["command"].toString(), QString("silent"));
            QCOMPARE(t->runAt(0)["output"].toString(), QString());
            QCOMPARE(t->runAt(1)["output"].toString().trimmed(), QString("LOUD"));
        }
        // A prompt that is gone for good says nothing, and breaks nothing.
        setOption("scrollback-lines", 100);
        auto *t = open("sleep 30");
        t->printForTest(prompt + "echo " + QByteArray(4000 * 1000, 'b') + "\r\n\x1b]133;C\x07RESULT\r\n\x1b]133;D;0\x07" + prompt);
        QCOMPARE(t->lastRun()["exit_code"].toInt(), 0);
    }
    void logsShowWhatWasSeen()
    {
        setOption("log-format", "plain");
        setOption("log-name", "seen");
        auto *t = open("sleep 60");
        setOption("log-directory", m_dir.filePath("seen"));
        const auto logged = [&](const QList<QByteArray> &pieces) {
            QFile f(t->toggleLog());
            t->printForTest("\x1b[2J\x1b[H");
            for (const QByteArray &b : pieces) t->printForTest(b);
            t->toggleLog();
            const QByteArray all = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("cannot be read");
            f.remove();
            return QString::fromUtf8(all).split('\n').value(0);
        };
        const QList<QByteArray> lines = {"Hello\b!", "OK\b\bNO", "Done\b\b\b\bNEW!", "\b\bfirst", "100%\rOK", "100%\r\x1b[KOK", "abc\r\x1b[C\x1b[CX", "lss\b\x1b[K -l", "one two\b\b\b\x1b[Pwo", "ac\b\x1b[@b",
            "\xe6\x9d\xb1\xe4\xba\xac\b\bx", "\xe6\x9d\xb1\xe4\xba\xac\b\b\bx", "caf" "e\xcc\x81\b!", "\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb ok\b\bno", "a\tb\b\bX", "a\tb\r12345", "\x1b[31mred\x1b[0m\b\bub",
            "%" + QByteArray(30, ' ') + "\r \r\r\x1b[0m\x1b[J$ ls", "12345678\x1b[4DX\x1b[2GY", "gone\x1b[2K\rhere", "abcdef\x1b[3G\x1b[2X", "far\x1b[5Capart"};
        for (const QByteArray &l : lines) {
            t->printForTest("\x1b[2J\x1b[H" + l);
            const QString seen = t->visibleRows().value(0);
            QVERIFY(!seen.isEmpty());
            const auto same = [&](QString got) {
                QString wide; // a tab in a log stands for blanks
                for (const QChar c : got) { if (c == '\t') do wide += ' '; while (wide.size() % 8); else wide += c; }
                while (wide.endsWith(' ')) wide.chop(1);
                return wide == seen;
            };
            const QString got = logged({l + "\r\n"});
            QVERIFY2(same(got), qPrintable(QString::fromLatin1(l.toPercentEncoding(" %!")) + ": " + got + " instead of " + seen));
            QList<QByteArray> single;
            for (const char c : l + "\r\n") single << QByteArray(1, c);
            QVERIFY(same(logged(single)));
        }
        QCOMPARE(logged({"a\tb  \r\n"}), QString("a\tb  ")); // nothing went over it, so it stays as it is
        QCOMPARE(logged({"x" + QByteArray("\x1b[9999C").repeated(3000) + "y\r\n"}).size(), t->gridSize().width()); // like the screen
        setOption("log-format", "raw");
        QCOMPARE(logged({"Hello\b!\r\n"}).section("\x1b[H", 1), QString("Hello\b!\r"));
    }
    void namesOfLogs()
    {
        setOption("log-format", "asciinema");
        setOption("log-name", "{title}");
        const QString dir = m_dir.filePath("names");
        auto *t = open("sleep 60");
        setOption("log-directory", dir);
        const QString cjk = QString::fromUtf8("\xe7\xb8\xae"), smile = QString::fromUtf8("\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb");
        for (const QString &title : {QString(96, 'a'), cjk.repeated(96), smile.repeated(40), "x" + cjk.repeated(90)})
            for (int again : {0, 1}) {
                t->printForTest("\x1b]0;" + title.toUtf8() + "\x07");
                const QString path = t->toggleLog();
                t->toggleLog();
                QVERIFY2(!path.isEmpty(), qPrintable(title.left(5)));
                const QString name = QFileInfo(path).completeBaseName();
                QVERIFY(QFile::encodeName(QFileInfo(path).fileName()).size() <= 255);
                const QString own = again ? name.chopped(2) : name;
                QVERIFY(title.startsWith(own) && own.size() > 60 && !name.contains(QChar::ReplacementCharacter));
                if (title.startsWith(smile)) QCOMPARE(own.size() % smile.size(), 0); // none is torn apart
            }
        // One that cannot be written is told
        QSignalSpy told(t, &TerminalView::said);
        setOption("log-directory", "/proc/none");
        QCOMPARE(t->toggleLog(), QString());
        QTRY_COMPARE(told.size(), 1);
        QVERIFY(told[0][0].toString().contains("/proc/none"));
        // By itself it begins before anybody can say what runs
        setOption("log-name", "{process}");
        const QString own = m_dir.filePath("own");
        setOption("log-directory", own);
        open("sleep 61");
        open("cat");
        QCOMPARE(QDir(own).entryList(QDir::Files, QDir::Name), QStringList({"cat.cast", "sleep.cast"}));
    }
    void aSecondQuestionAtOnce()
    {
        Config *c = m_cfg.get();
        file("config", "look = ibm-3278\nconfirm-close = false\ntrigger = send:y\\r ^Continue\\?\n");
        c->reload();
        file("ask.sh", "printf 'Continue? '\nread -r a\necho \"GOT-$a\"\nsleep $1\nprintf 'Continue? '\nread -r b\necho \"THEN-$b\"\nsleep 60\n");
        for (const char *pause : {"0", "0.3"}) {
            auto *t = open("sh " + m_dir.filePath("ask.sh") + " " + pause);
            QTRY_VERIFY(t->screenText().contains("THEN-y"));
        }
        // By hand in the meantime: nothing is added to that.
        auto *t = record("");
        t->printForTest("\r\nContinue? ");
        QTRY_COMPARE(keys(), QByteArray("y\r"));
        t->printForTest("\r\nContinue? ");
        QTest::qWait(160);
        const bool still = keys() == "y\r"; // a slow computer may be through already
        QVERIFY(t->pasteText("n", true));
        QTest::qWait(400);
        QCOMPARE(keys(), still ? QByteArray("y\rn") : QByteArray("y\ry\rn"));
        file("config", "look = ibm-3278\nconfirm-close = false\n");
        c->reload();
    }
    void everyQuestionHasItsOwner()
    {
        const auto begin = [](Agent &a) {
            for (const char *e : {R"({"hook_event_name":"SessionStart","source":"startup"})", R"({"hook_event_name":"SubagentStart","agent_id":"1"})",
                     R"({"hook_event_name":"PermissionRequest","tool_name":"Bash","tool_input":{"command":"make test"}})",
                     R"({"hook_event_name":"PermissionRequest","agent_id":"1","tool_name":"Read","tool_input":{"file_path":"/tmp/config"}})"}) a.hook(QJsonDocument::fromJson(e).object());
        };
        const auto on = [](Agent &a, const char *e) { a.hook(QJsonDocument::fromJson(e).object()); };
        {
            Agent a;
            begin(a);
            QCOMPARE(a.message, QString("May I? Reads config"));
            on(a, R"({"hook_event_name":"PostToolUse","agent_id":"1","tool_name":"Read"})");
            QCOMPARE(a.state, QString("waiting"));
            QCOMPARE(a.message, QString("May I? Runs make test"));
            on(a, R"({"hook_event_name":"PostToolUse","tool_name":"Bash"})");
            QCOMPARE(a.state, QString("working"));
            QCOMPARE(a.message, QString());
        }
        {
            Agent a;
            begin(a);
            on(a, R"({"hook_event_name":"PostToolUse","tool_name":"Bash"})");
            QCOMPARE(a.message, QString("May I? Reads config"));
            on(a, R"({"hook_event_name":"SubagentStop","agent_id":"1"})");
            QCOMPARE(a.state, QString("working"));
        }
        {
            Agent a;
            begin(a);
            on(a, R"({"hook_event_name":"SubagentStop","agent_id":"1"})"); // it gave up
            QCOMPARE(a.message, QString("May I? Runs make test"));
            on(a, R"({"hook_event_name":"Notification","notification_type":"permission_prompt","message":"Claude needs your permission"})");
            QCOMPARE(a.message, QString("May I? Runs make test")); // says less
        }
        {
            Agent a;
            on(a, R"({"hook_event_name":"PreToolUse","tool_name":"AskUserQuestion","tool_input":{"questions":[{"question":"Which color?"}]}})");
            QCOMPARE(a.message, QString("Which color?"));
            on(a, R"({"hook_event_name":"PreToolUse","tool_name":"ExitPlanMode"})");
            QCOMPARE(a.message, QString());
            on(a, R"({"hook_event_name":"Notification","notification_type":"permission_prompt","message":"Claude Code needs your approval for the plan"})");
            QCOMPARE(a.message, QString("Claude Code needs your approval for the plan"));
        }
    }
    void seeThroughCursor()
    {
        file("config", "look = plain\nconfirm-close = false\n");
        m_cfg->reload();
        setOption("cursor-style", "block");
        setOption("cursor-blink", false);
        setOption("cursor-color", "#00ff00");
        auto *t = show("\x1b[48;2;255;0;0mAB\xe6\x9d\xb1\x1b[0mC\r");
        QTRY_VERIFY(t->screenText().contains("AB"));
        QTRY_VERIFY(t->hasActiveFocus());
        const auto back = [&](int x) { QCoreApplication::processEvents(); return t->drawnForTest(x, 0)["back"].value<QColor>(); };
        const QColor red("#ff0000");
        for (const auto &[at, column, under] : {std::tuple<const char *, int, QColor>("\x1b[1;1H", 0, red), {"\x1b[1;3H", 2, red}, {"\x1b[1;3H", 3, red}, {"\x1b[1;5H", 4, m_cfg->background()}}) {
            t->printForTest(at);
            setOption("cursor-opacity", 0);
            QCOMPARE(back(column), under);
            setOption("cursor-opacity", 0.5);
            const QColor half = back(column);
            QVERIFY2(std::abs(half.red() - under.red() / 2) < 3 && std::abs(half.green() - (under.green() + 255) / 2) < 3, qPrintable(half.name()));
            setOption("cursor-opacity", 1);
            QCOMPARE(back(column), QColor("#00ff00"));
        }
        QCOMPARE(back(1), red);
        t->selectAll();
        const QColor chosen = back(1);
        t->printForTest("\x1b[1;1H");
        t->selectAll();
        setOption("cursor-opacity", 0);
        QCOMPARE(back(0), chosen);
        cleanup();
        file("config", "look = ibm-3278\nconfirm-close = false\n");
        m_cfg->reload();
    }
    void ownFontForBoxes()
    {
        QString family;
        for (const char *f : {"DejaVu Serif", "DejaVu Sans", "Noto Sans Mono", "Liberation Mono", "Menlo", "Courier New"})
            if (family.isEmpty() && QFontDatabase::hasFamily(f) && QRawFont::fromFont(QFont(f)).supportsCharacter(char32_t(0x2500))) family = f;
        if (family.isEmpty()) QSKIP("no font with lines");
        auto *t = show("A\xe2\x94\x80\xe2\x96\x88");
        QTRY_VERIFY(t->screenText().contains("A"));
        const auto glyph = [&](int x) { QCoreApplication::processEvents(); return t->drawnForTest(x, 0)["glyph"].toRectF().size(); };
        const QSizeF own = glyph(1), block = glyph(2);
        QVERIFY(!own.isEmpty());
        setOption("font-codepoint-map", "U+2500-U+257F=" + family);
        const QSizeF theirs = glyph(1);
        QVERIFY(!theirs.isEmpty() && theirs != own);
        QCOMPARE(glyph(2), block); // not among them
        setOption("font-codepoint-map", "U+2500-U+257F=No Such Font");
        QCOMPARE(glyph(1), own);
        m_cfg->unset("font-codepoint-map");
        QCOMPARE(glyph(1), own);
    }
    void highlightsToTheEnd()
    {
        Config *c = m_cfg.get();
        for (const bool whole : {false, true}) {
            file("config", "look = ibm-3278\nconfirm-close = false\ntrigger = highlight" + QByteArray(whole ? "-line" : "") + ":#ff0000 ^(Build|\xe6\x9d\xb1 e\xcc\x81) done$\n");
            c->reload();
            for (const QSize size : {QSize(800, 480), QSize(400, 300)}) {
                auto *t = open("sleep 60", size);
                const auto red = [&](const QByteArray &line, int x) { t->printForTest("\x1b[2J\x1b[H" + line + "\r\n"); QCoreApplication::processEvents(); return t->drawnForTest(x, 0)["back"].value<QColor>() == QColor("#ff0000"); };
                QVERIFY(red("Build done", 0));
                QVERIFY(red("Build done", 9));
                QCOMPARE(red("Build done", 10), whole);
                QVERIFY(red("\xe6\x9d\xb1 e\xcc\x81 done", 8));
                QVERIFY(!red("Build done ", 0)); // a blank that was written
                QVERIFY(!red("Build  done", 0));
            }
        }
        // As wide as the window
        auto *t = open("sleep 60");
        const QByteArray full(t->gridSize().width(), 'z');
        file("config", "look = ibm-3278\nconfirm-close = false\ntrigger = highlight:#ff0000 ^z+$\n");
        c->reload();
        t->printForTest("\x1b[2J\x1b[H" + full);
        QCOMPARE(t->drawnForTest(int(full.size()) - 2, 0)["back"].value<QColor>(), QColor("#ff0000")); // the cursor is on the last one;
        file("config", "look = ibm-3278\nconfirm-close = false\n");
        c->reload();
    }
    void inputMethodsLikeKeys()
    {
        setOption("scroll-on-keystroke", false);
        QByteArray many = "MARK\r\n";
        for (int i = 0; i < 65; ++i) many += "filler\r\n";
        auto *t = record(many);
        const auto commit = [&](const QString &text) {
            QInputMethodEvent e(text.isEmpty() ? "pre" : "", {});
            e.setCommitString(text);
            QCoreApplication::sendEvent(t, &e);
            QTest::qWait(60);
        };
        const auto top = [&] { return t->visibleRows().value(0); };
        t->scrollToEdge(true);
        QTRY_COMPARE(top(), QString("MARK"));
        commit("a");
        QTRY_COMPARE(keys(), QByteArray("a"));
        QCOMPARE(top(), QString("MARK"));
        setOption("scroll-on-keystroke", true);
        t->setProperty("readOnly", true);
        QSignalSpy blocked(t, &TerminalView::inputBlocked);
        commit("b");
        QCOMPARE(top(), QString("MARK"));
        QCOMPARE(blocked.size(), 1);
        t->setProperty("readOnly", false);
        commit(""); // not decided yet
        QCOMPARE(top(), QString("MARK"));
        commit("c");
        QTRY_COMPARE(keys(), QByteArray("ac"));
        QVERIFY(top() != "MARK");
    }
    void quotesComeInPairs()
    {
        setOption("double-click", "smart");
        for (const char q : {'"', '\'', '`'}) {
            const QByteArray line = QByteArray("before 'first one' middle two 'second' 'third' it").replace('\'', q) + (q == '\'' ? "'s so, isn't it" : "s end");
            auto *t = show("\x1b[2J\x1b[H" + line);
            QTRY_VERIFY(t->screenText().contains("third"));
            const auto at = [&](const char *what) {
                t->clearSelection();
                if (!t->smartSelect(int(line.indexOf(what)) + 1, 0)) return QString("a word");
                return t->selectedText();
            };
            QCOMPARE(at("first"), QString("first one"));
            QCOMPARE(at("second"), QString("second"));
            QCOMPARE(at("third"), QString("third"));
            QCOMPARE(at("middle"), QString("a word"));
            QCOMPARE(at("two"), QString("a word"));
            QCOMPARE(at("before"), QString("a word"));
            QCOMPARE(at(q == '\'' ? "so" : "end"), QString("a word"));
        }
    }
    void linksInAnyScript()
    {
        setOption("double-click", "smart");
        const auto hover = [&](TerminalView *t, double x, double y) {
            QTest::mouseMove(m_win.get(), cell(t, 0.5, 9.5));
            QTest::keyPress(m_win.get(), Qt::Key_Control, Qt::ControlModifier);
            QTest::mouseMove(m_win.get(), cell(t, x, y), 5);
            QTest::keyClick(m_win.get(), Qt::Key_Control, Qt::ControlModifier);
            QTest::keyPress(m_win.get(), Qt::Key_Control, Qt::ControlModifier);
            const QString l = t->hoveredLink();
            QTest::keyRelease(m_win.get(), Qt::Key_Control);
            return l;
        };
        for (const QString &path : {QString::fromUtf8("/\u6771\u4eac/report"), QString::fromUtf8("/cafe\u0301/blanc"), QString::fromUtf8("/\U0001f600/red")}) {
            const QString url = "https://example.org" + path;
            for (const QString &before : {QString(), QString::fromUtf8("\U0001f600 \u6771 ")}) {
                auto *t = show((before + url + " and more\r\nend").toUtf8());
                QTRY_VERIFY(t->screenText().contains("end"));
                const int from = before.isEmpty() ? 0 : 6;
                for (int x : {from + 4, from + 20, from + 21, from + 22}) { // both halves of what is wide
                    QCOMPARE(hover(t, x + 0.5, 0.5), url);
                    t->clearSelection();
                    QVERIFY(t->smartSelect(x, 0));
                    QCOMPARE(t->selectedText(), url);
                }
                QCOMPARE(hover(t, from + 35.5, 0.5), QString());
            }
            // Over the end of a row, where something wide may not have fitted
            for (int pad : {0, 1}) {
                auto *t = show(QByteArray());
                const int cols = t->inspect()["grid"].toString().section(' ', 0, 0).toInt();
                const QByteArray filler(cols - 20 - pad, '.');
                t->printForTest("\x1b[2J\x1b[H" + filler + ' ' + url.toUtf8() + " more");
                QCOMPARE(hover(t, cols - 5.5, 0.5), url);
                QCOMPARE(hover(t, 4.5, 1.5), url);
                t->clearSelection();
                QVERIFY(t->smartSelect(4, 1));
                QCOMPARE(t->selectedText(), url);
            }
        }
        // The buttons of a command, wherever the row is on which it stands
        {
            auto *t = open("sleep 60");
            const QString command = QString::fromUtf8("echo \u6771\u4eac");
            t->printForTest("\x1b]133;A\x07two\r\nlines $ \x1b]133;B\x07" + command.toUtf8() + "\r\n\x1b]133;C\x07ok\r\n\x1b]133;D;0\x07");
            QCOMPARE(t->runAt(1)["command"].toString(), command);
        }
        // A file
        QDir(m_dir.path()).mkpath(QString::fromUtf8("\u6771\u4eac"));
        file(QString::fromUtf8("\u6771\u4eac/b\u00fccher.txt"), "x");
        setOption("working-directory", m_dir.path());
        auto *t = show(QString::fromUtf8("\u6771\u4eac/b\u00fccher.txt\r\nend").toUtf8());
        QTRY_VERIFY(t->screenText().contains("end"));
        for (double x : {0.5, 1.5, 6.5}) QVERIFY2(QUrl(hover(t, x, 0.5)).toLocalFile().endsWith(QString::fromUtf8("/\u6771\u4eac/b\u00fccher.txt")), qPrintable(t->hoveredLink()));
        setOption("working-directory", "");
    }
    void clipboardReadIsAsked_data()
    {
        QTest::addColumn<bool>("allowed");
        QTest::newRow("denied") << false;
        QTest::newRow("allowed") << true;
    }
    void clipboardReadIsAsked()
    {
        QFETCH(bool, allowed);
        setOption("clipboard-read", allowed);
        QGuiApplication::clipboard()->setText("secret");
        record("\x1b]52;c;?\x07");
        const QByteArray text = QByteArray("secret").toBase64();
        if (allowed) QTRY_VERIFY(keys().contains(text));
        else { QTest::qWait(200); QVERIFY(!keys().contains(text)); }
    }
    void filesOpenAtTheirLine()
    {
        const QString src = file("main.c", "x"), out = m_dir.filePath("opened");
        file("editor.sh", "echo \"$1 $2\" > " + out.toUtf8());
        setOption("open-with", "sh " + m_dir.filePath("editor.sh") + " {file} {line}");
        auto *t = show(src.toUtf8() + ":12: error\r\n");
        QTRY_VERIFY(t->screenText().contains("error"));
        QTest::mouseClick(m_win.get(), Qt::LeftButton, Qt::ControlModifier, cell(t, 5.5, 0.5));
        QFile f(out);
        QTRY_VERIFY(f.exists() && f.size() > 0);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(f.readAll()).trimmed(), src + " 12");
        f.close();
        // Names as compilers print them, seen from where the program is
        QDir(m_dir.path()).mkpath("sub/deep");
        file("sub/deep/util.c", "x");
        QFile::remove(out);
        setOption("working-directory", m_dir.path());
        t = show("sub/deep/util.c:3:1: warning\r\nmain.c:4: note\r\nnope/none.c:5: gone\r\n");
        QTRY_VERIFY(t->screenText().contains("gone"));
        for (const auto &[row, want] : {std::pair(0.5, QFileInfo(m_dir.filePath("sub/deep/util.c")).canonicalFilePath() + " 3"), std::pair(1.5, QFileInfo(src).canonicalFilePath() + " 4")}) {
            QFile::remove(out);
            QTest::mouseClick(m_win.get(), Qt::LeftButton, Qt::ControlModifier, cell(t, 4.5, row));
            QTRY_VERIFY(f.exists() && f.size() > 0);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(QString::fromUtf8(f.readAll()).trimmed(), want);
            f.close();
        }
        QFile::remove(out);
        QTest::mouseClick(m_win.get(), Qt::LeftButton, Qt::ControlModifier, cell(t, 4.5, 2.5));
        QTest::qWait(150);
        QVERIFY(!f.exists());
        setOption("working-directory", "");
        // A link comes from anybody. Behind the plus of vim, this would be run.
        for (const auto &[line, want] : {std::pair("L:!touch x", "1"), std::pair("L7:!touch x", "7"), std::pair("L30-L40", "30"), std::pair("L99999999999", "1"), std::pair("top", "1")}) {
            QFile::remove(out);
            QUrl url = QUrl::fromLocalFile(src);
            url.setFragment(line);
            t->follow(url.toString());
            QTRY_VERIFY(f.exists() && f.size() > 0);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(QString::fromUtf8(f.readAll()).trimmed(), src + ' ' + want);
            f.close();
        }
    }
    void linksAreWhole()
    {
        setOption("double-click", "smart");
        const std::pair<const char *, const char *> all[] = {{"http://[::1]", "http://[::1]"}, {"http://[::1]:80/a", "http://[::1]:80/a"}, {"see [http://[fe80::1]/x].", "http://[fe80::1]/x"},
            {"(http://a.b/c_(d)).", "http://a.b/c_(d)"}, {"[http://a.b/c], and", "http://a.b/c"}, {"go to http://a.b/c?d=1!", "http://a.b/c?d=1"}};
        for (const auto &[text, want] : all) {
            auto *t = show(QByteArray(text) + "\r\nend");
            QTRY_VERIFY(t->screenText().contains("end"));
            const int at = int(QByteArray(text).indexOf("http")) + 4;
            QCOMPARE(t->links().value(0), QString(want));
            QVERIFY(t->smartSelect(at, 0));
            QCOMPARE(t->selectedText(), QString(want));
            t->clearSelection();
            QTest::mouseMove(m_win.get(), cell(t, 1.5, 3.5));
            QTest::mouseMove(m_win.get(), cell(t, at + 0.5, 0.5));
            QTest::keyPress(m_win.get(), Qt::Key_Control, Qt::ControlModifier);
            QTRY_COMPARE(t->hoveredLink(), QString(want));
            QTest::keyRelease(m_win.get(), Qt::Key_Control);
        }
        // The same address twice: the line is under the one that is pointed at
        auto *t = show("https://example.org/  https://example.org/\r\nhttps://example.org/\r\nend");
        QTRY_VERIFY(t->screenText().contains("end"));
        QTest::mouseMove(m_win.get(), cell(t, 5.5, 0.5));
        QTest::keyPress(m_win.get(), Qt::Key_Control, Qt::ControlModifier);
        QTRY_COMPARE(t->linkCells(), QRect(0, 0, 20, 1));
        for (const auto &[p, where] : {std::pair(QPointF(26.5, 0.5), QRect(22, 0, 20, 1)), std::pair(QPointF(3.5, 1.5), QRect(0, 1, 20, 1)), std::pair(QPointF(5.5, 0.5), QRect(0, 0, 20, 1))}) {
            QTest::mouseEvent(QTest::MouseMove, m_win.get(), Qt::NoButton, Qt::ControlModifier, cell(t, p.x(), p.y()));
            QTRY_COMPARE(t->linkCells(), where);
        }
        QTest::keyRelease(m_win.get(), Qt::Key_Control);
        setOption("double-click", "word");
    }
    void copyModeSelectsWithKeys()
    {
        auto *t = record("");
        t->startCopyMode();
        QVERIFY(t->property("copyMode").toBool());
        for (auto k : {Qt::Key_G, Qt::Key_V}) QTest::keyClick(m_win.get(), k); // to the top, and hold
        QTest::keyClick(m_win.get(), Qt::Key_Dollar, Qt::ShiftModifier);
        QVERIFY(t->selectedText().startsWith("READY"));
        QSignalSpy copied(t, &TerminalView::copied);
        QTest::keyClick(m_win.get(), Qt::Key_Y);
        QCOMPARE(copied.size(), 1);
        QVERIFY(QGuiApplication::clipboard()->text().startsWith("READY"));
        QVERIFY(!t->property("copyMode").toBool() && !t->hasSelection());
        QCOMPARE(keys(), QByteArray()); // the program saw none of it
    }
    void marksAreFoundAgain()
    {
        auto *t = open("sh -c \"seq 1 40; sleep 0.4; seq 41 200; sleep 60\"");
        QTRY_VERIFY(t->screenText().contains("40"));
        t->setMark();
        QTRY_VERIFY(t->screenText().contains("200"));
        QTest::qWait(50);
        const double end = t->property("scrollPosition").toDouble();
        QVERIFY(t->jumpMark(-1));
        QTRY_VERIFY(t->property("scrollPosition").toDouble() < end - 0.2);
        QVERIFY(!t->jumpMark(-1)); // the only one
    }
    void completesFromTheScreen()
    {
        auto *t = show("deployment-staging deployment-prod other\r\ndeploy");
        QTRY_COMPARE(t->wordAtCursor(), QString("deploy"));
        QCOMPARE(t->completions(), QStringList({"deployment-staging", "deployment-prod"}));
        QCOMPARE(t->find("STAGING", 10).size(), 1);
        // In any script, behind something wide, and with accents of their own
        t = show(QString::fromUtf8("\u00fcbersicht-2 \u6771\u4eac\u30bf\u30ef\u30fc cafe\u0301-noir\r\n\U0001f600 \u00fcber").toUtf8());
        QTRY_COMPARE(t->wordAtCursor(), QString::fromUtf8("\u00fcber"));
        QCOMPARE(t->completions(), QStringList(QString::fromUtf8("\u00fcbersicht-2")));
        t->printForTest(QString::fromUtf8("\r\n\u6771\u4eac").toUtf8());
        QTRY_COMPARE(t->wordAtCursor(), QString::fromUtf8("\u6771\u4eac"));
        QCOMPARE(t->completions(), QStringList(QString::fromUtf8("\u6771\u4eac\u30bf\u30ef\u30fc")));
        t->printForTest(QString::fromUtf8("\r\ncafe\u0301").toUtf8());
        QTRY_COMPARE(t->wordAtCursor(), QString::fromUtf8("cafe\u0301"));
        QCOMPARE(t->completions(), QStringList(QString::fromUtf8("cafe\u0301-noir")));
    }
    void pastesSlowly()
    {
        auto *t = record("");
        const QString text = QString("line one\nzwei \u00e4\u00f6\u00fc ").append(QString("x").repeated(300));
        QGuiApplication::clipboard()->setText(text);
        t->pasteSlowly();
        QTRY_COMPARE(keys(), QString(text).replace('\n', '\r').toUtf8());
    }
    void edgesTakeTheColorOfWholeRows()
    {
        // The margin above and below takes the color of a row that has one from end to end, as that of a full-screen program. Below the round
        // end of a status line, or a colored word, a block stuck out.
        setOption("window-padding", 6);
        auto *t = show("ready");
        QTRY_VERIFY(t->screenText().contains("ready"));
        const int cols = t->gridSize().width(), rows = t->gridSize().height();
        const auto block = [&](int x, int y) { return t->drawnForTest(x, y)["block"].toRectF(); };
        const double cell = t->cellSize().height(), first = t->rowTop(0), last = t->rowTop(rows - 1);
        const auto fill = [&](const QByteArray &what) {
            t->printForTest("\x1b[0m\x1b[2J\x1b[1;1H" + what + "\x1b[0m\x1b[" + QByteArray::number(rows) + ";1H" + what + "\x1b[0m\x1b[5;1H");
        };
        const QByteArray blank(cols, ' ');
        const auto reaches = [&](int x) { return QList<bool>{block(x, 0).top() < first - 1, block(x, rows - 1).bottom() > last + cell + 1}; };
        fill("\x1b[44m" + blank);
        QCOMPARE(reaches(3), QList<bool>({true, true}));
        QVERIFY(block(0, 0).left() <= 0);
        fill("\x1b[44m" + blank.left(cols / 2) + "\x1b[42m" + blank.left(cols - cols / 2)); // two colors, but no gap
        QCOMPARE(reaches(3), QList<bool>({true, true}));
        fill("\x1b[44m word \x1b[0m and the rest");
        QCOMPARE(reaches(3), QList<bool>({false, false}));
        QVERIFY(block(0, 0).left() <= 0); // to the side it always does
        QVERIFY(qAbs(block(3, 0).top() - first) < 1 && qAbs(block(3, rows - 1).bottom() - last - cell) < 1);
        fill("\x1b[44m" + blank.left(4) + "\xee\x82\xb4" + blank.left(cols - 5)); // U+E0B4, round
        QCOMPARE(reaches(3), QList<bool>({false, false}));
        t->printForTest("\x1b[2J\x1b[3;1H\x1b[44m" + blank); // rows in the middle have no edge
        QVERIFY(qAbs(block(3, 2).height() - cell) < 1);
        setOption("window-padding-color", "background");
        fill("\x1b[44m" + blank);
        QTRY_COMPARE(reaches(3), QList<bool>({false, false}));
    }
    void paddingOnTwoAxes()
    {
        setOption("window-padding", 10);
        auto *t = show("x");
        QTRY_VERIFY(t->cursorRect().x() > 11); // it is there
        const QSize both = t->gridSize();
        setOption("window-padding-x", 100);
        QTRY_VERIFY(t->gridSize().width() < both.width());
        QCOMPARE(t->gridSize().height(), both.height());
        QCOMPARE(int(t->cursorRect().x()), int(100 + t->cellSize().width()));
        setOption("window-padding-balance", true);
        QTRY_VERIFY(t->cursorRect().x() >= 100);
    }
    void waitsAfterCommand()
    {
        setOption("wait-after-command", true);
        auto *t = open("sh -c \"echo bye\"");
        QSignalSpy gone(t, &TerminalView::finished);
        QTRY_VERIFY(t->screenText().contains("press any key"));
        QCOMPARE(gone.size(), 0);
        QTest::keyClick(m_win.get(), Qt::Key_Space);
        QCOMPARE(gone.size(), 1);
    }

    void shiftEnterLegacy()
    {
        record("");
        QTest::keyClick(m_win.get(), Qt::Key_Return);
        QTest::keyClick(m_win.get(), Qt::Key_Return, Qt::ShiftModifier);
        QTRY_COMPARE(keys(), QByteArray("\r\x1b\r"));
    }
    void shiftEnterKitty()
    {
        record("\x1b[>1u");
        QTest::keyClick(m_win.get(), Qt::Key_Return);
        QTest::keyClick(m_win.get(), Qt::Key_Return, Qt::ShiftModifier);
        QTRY_COMPARE(keys(), QByteArray("\r\x1b[13;2u"));
    }
    void applicationCursorKeys()
    {
        record("\x1b[?1h");
        QTest::keyClick(m_win.get(), Qt::Key_Up);
        QTRY_COMPARE(keys(), QByteArray("\x1bOA"));
    }

    void dragSelects()
    {
        auto *t = show("hello brave new world\r\nsecond line\r\n");
        QTRY_VERIFY(t->screenText().contains("second"));
        QTest::mousePress(m_win.get(), Qt::LeftButton, {}, cell(t, 6.1, 0.5));
        QTest::mouseMove(m_win.get(), cell(t, 8.5, 0.5));
        QTest::mouseMove(m_win.get(), cell(t, 10.9, 0.5));
        QTest::mouseRelease(m_win.get(), Qt::LeftButton, {}, cell(t, 10.9, 0.5));
        QVERIFY(t->hasSelection());
        t->copy();
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("brave"));
    }
    void doubleClickSelectsWord()
    {
        auto *t = show("alpha beta gamma\r\n");
        QTRY_VERIFY(t->screenText().contains("gamma"));
        const QPoint at = cell(t, 7.5, 0.5);
        for (int i = 0; i < 2; ++i) QTest::mouseClick(m_win.get(), Qt::LeftButton, {}, at);
        QVERIFY(t->hasSelection());
        t->copy();
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("beta"));
        // Other ends of a word, and the usual ones again
        for (const QString &stops : {QString(","), QString()}) {
            if (stops.isEmpty()) m_cfg->unset("selection-word-chars");
            else m_cfg->set("selection-word-chars", stops);
            t->clearSelection();
            QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
            for (int i = 0; i < 2; ++i) QTest::mouseClick(m_win.get(), Qt::LeftButton, {}, at);
            QCOMPARE(t->selectedText(), stops.isEmpty() ? QString("beta") : QString("alpha beta gamma"));
        }
    }
    void mouseReporting()
    {
        auto *t = record("\x1b[?1002h\x1b[?1006h");
        QTest::mouseClick(m_win.get(), Qt::LeftButton, {}, cell(t, 3.5, 2.5));
        QTRY_COMPARE(keys(), QByteArray("\x1b[<0;4;3M\x1b[<0;4;3m"));
        QVERIFY(!t->hasSelection());
        // Shift in the middle: what was pressed is let go, too
        QTest::mousePress(m_win.get(), Qt::LeftButton, {}, cell(t, 3.5, 2.5));
        QTest::mouseRelease(m_win.get(), Qt::LeftButton, Qt::ShiftModifier, cell(t, 3.5, 2.5));
        QTRY_VERIFY(keys().size() > 18 && keys().endsWith('m'));
        const QByteArray soFar = keys();
        // Shift overrides the program.
        QTest::mousePress(m_win.get(), Qt::LeftButton, Qt::ShiftModifier, cell(t, 0.1, 0.5));
        QTest::mouseRelease(m_win.get(), Qt::LeftButton, Qt::ShiftModifier, cell(t, 0.1, 0.5));
        QTest::qWait(50);
        QCOMPARE(keys(), soFar);
    }

    void programsMayNot()
    {
        // on the other screen, with the mouse, focus reports, marked pastes, a title and a thin cursor
        auto *t = record("\x1b[?1049h\x1b[?1002h\x1b[?1006h\x1b[?1004h\x1b[?2004h\x1b[?1007h\x1b]0;mine\x07\x1b[6 q");
        QTRY_COMPARE(t->title(), QString("mine"));
        const auto wheel = [&] {
            const QPointF at = cell(t, 3.5, 2.5);
            QWheelEvent e(at, t->mapToGlobal(at), {}, {0, 120}, {}, {}, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(m_win.get(), &e);
        };
        const auto fresh = [&](const std::function<void()> &f) { const auto n = keys().size(); f(); QTest::qWait(80); return keys().mid(n); };
        const auto click = [&] { QTest::mouseClick(m_win.get(), Qt::LeftButton, {}, cell(t, 3.5, 2.5)); };
        const auto away = [&] { t->setFocus(false); t->forceActiveFocus(); };
        QVERIFY(fresh(click).startsWith("\x1b[<0;"));
        QVERIFY(fresh(wheel).startsWith("\x1b[<64;"));
        QCOMPARE(fresh(away), QByteArray("\x1b[O\x1b[I"));
        QSignalSpy named(t, &TerminalView::titleChanged);
        setOption("programs-may-not", "title, clicks focus");
        QVERIFY(t->title() != "mine");
        QCOMPARE(named.count(), 1);
        QCOMPARE(fresh(click), QByteArray());
        QVERIFY(fresh(wheel).startsWith("\x1b[<64;"));
        QCOMPARE(fresh(away), QByteArray());
        setOption("programs-may-not", "wheel");
        QCOMPARE(t->title(), QString("mine"));
        QVERIFY(fresh(click).startsWith("\x1b[<0;"));
        QVERIFY(fresh(wheel).startsWith("\x1b[A")); // as for a program without the mouse
        setOption("programs-may-not", "wheel scroll brackets");
        QCOMPARE(fresh(wheel), QByteArray());
        QCOMPARE(fresh([&] { t->pasteText("x", true); }), QByteArray("x"));
        setOption("programs-may-not", "");
        QCOMPARE(fresh([&] { t->pasteText("x", true); }), QByteArray("\x1b[200~x\x1b[201~"));
        t->printForTest("\x1b[2J\x1b[H");
        const auto under = [&] { QCoreApplication::processEvents(); return t->drawnForTest(0, 0)["back"].value<QColor>(); };
        const QColor thin = under();
        setOption("programs-may-not", "cursor");
        QVERIFY(under() != thin); // a block again
    }

    void searchCountsAndMoves()
    {
        QByteArray d;
        for (int i = 0; i < 3000; ++i) d += "line " + QByteArray::number(i) + (i % 100 ? "\r\n" : " needle\r\n");
        auto *t = show(d);
        QTRY_VERIFY(t->screenText().contains("line 2999"));
        t->search("NEEDLE");
        QTRY_COMPARE(t->searchTotal(), 30);
        QCOMPARE(t->searchIndex(), 1);
        t->searchNext(true);
        QCOMPARE(t->searchIndex(), 2);
        t->endSearch();
        QCOMPARE(t->searchTotal(), 0);
    }

    void pasteIsProtected()
    {
        auto *t = record("");
        QSignalSpy asks(t, &TerminalView::pasteNeedsConfirmation);
        t->pasteText("one\ntwo\n");
        QCOMPARE(asks.count(), 1);
        QTest::qWait(50);
        QCOMPARE(keys(), QByteArray());
        t->pasteText("one\ntwo", true);
        QTRY_COMPARE(keys(), QByteArray("one\rtwo"));
    }
    void bracketedPasteCannotEscape()
    {
        auto *t = record("\x1b[?2004h");
        t->pasteText("a\x1b[201~evil");
        QTRY_VERIFY(keys().endsWith("\x1b[201~"));
        QVERIFY(keys().startsWith("\x1b[200~"));
        QCOMPARE(keys().count("\x1b[201~"), 1);
    }

    void itermImageAdvancesCursor()
    {
        QImage img(40, 40, QImage::Format_RGB32);
        img.fill(Qt::red);
        QByteArray png;
        QBuffer b(&png);
        b.open(QIODevice::WriteOnly);
        img.save(&b, "PNG");
        // Two rows tall, and the payload itself must never reach the screen.
        auto *t = show("top\r\n\x1b]1337;File=inline=1;width=4;height=2;preserveAspectRatio=0:" + png.toBase64() + "\x07\r\nbelow\r\n");
        QTRY_VERIFY(t->screenText().contains("below"));
        const QStringList l = t->screenText().split('\n');
        QCOMPARE(l.value(0), QString("top"));
        QCOMPARE(l.indexOf("below"), 3);
        QVERIFY(!t->screenText().contains("1337"));
    }

    void shellIntegration_data()
    {
        QTest::addColumn<QString>("shell");
        for (const char *s : {"bash", "zsh", "fish"})
            // Apple's own bash ignores the setting that loads the integration.
            if (const QString p = QStandardPaths::findExecutable(s); !p.isEmpty() && (p != "/bin/bash" || QSysInfo::kernelType() != "darwin")) QTest::newRow(s) << QStandardPaths::findExecutable(s);
    }
    void shellIntegration()
    {
        QFETCH(QString, shell);
        qputenv("HOME", m_dir.path().toUtf8()); // no personal prompt or history
        // Ubuntu runs compinit globally, and with loose folder permissions, as on CI
        // machines, that stops to ask a question which swallows a key.
        file(".zshenv", "skip_global_compinit=1\n");
        file(".zshrc", "PS1='% '\n");
        file(".bashrc", "PS1='$ '\n");
        auto *t = open(shell);
        QSignalSpy done(t, &TerminalView::commandFinished), begun(t, &TerminalView::commandStarted);
        // Typing before the line editor is up loses characters: wait for quiet.
        QString seen;
        for (int calm = 0, turns = 0; calm < 6 && turns < 40; ++turns) {
            QTest::qWait(150);
            const QString now = t->screenText();
            calm = now == seen && turns > 6 ? calm + 1 : 0;
            seen = now;
        }
        t->sendBytes("echo out-one; echo out-two; sh -c 'exit 3'\r");
        if (!QTest::qWaitFor([&] { return done.count() == 1; }, 8000)) qWarning().noquote() << "screen:\n" + t->screenText();
        QCOMPARE(done.count(), 1);
        QCOMPARE(done[0][0].toInt(), 3);
        QTest::qWait(300);
        QCOMPARE(begun.count(), 1); // some say it twice
        QCOMPARE(begun[0][0].toString(), QString("echo out-one; echo out-two; sh -c 'exit 3'"));
        QVERIFY(t->copyLastOutput());
        QCOMPARE(QGuiApplication::clipboard()->text().trimmed(), QString("out-one\nout-two"));
        // What comes with axeTerm is found, also where it is inside an app
        t->sendBytes("env | grep -c '^PATH=.*:" + QCoreApplication::applicationDirPath().toUtf8() + "'\r");
        QTRY_VERIFY(t->lastRun()["command"].toString().startsWith("env") && !t->lastRun()["running"].toBool());
        QCOMPARE(t->lastRun()["output"].toString().trimmed(), QString("1"));
        // What is typed is known before it runs: "ask-before" goes by that
        t->sendBytes("echo half");
        QTRY_COMPARE(t->typedNow(), QString("echo half"));
        t->sendBytes("\x15");
        QTRY_COMPARE(t->typedNow(), QString());
        t->sendBytes("cd /usr\r");
        QTRY_COMPARE(t->cwd(), QString("/usr"));
        // It tells which jobs are its own. What it let go, or what goes on without a terminal, is not lost with it.
        QCOMPARE(t->unfinished(), QStringList());
        t->sendBytes("sleep 60 &\r");
        QTRY_COMPARE(t->unfinished(), QStringList("sleep (in the background)"));
        t->sendBytes("sleep 8 & disown\r"); // these two end by themselves
        t->sendBytes("nohup sleep 8 >/dev/null 2>&1 &\r");
        t->sendBytes("cd /\r");
        QTRY_COMPARE(t->cwd(), QString("/"));
        QTRY_COMPARE(t->unfinished(), QStringList("sleep (in the background)")); // nohup takes a moment to get there
        t->sendBytes("kill %1\r");
        // Fish starts a program for that. While it does, what is in front changes from one look to the next, and QTRY_COMPARE takes two
        QVERIFY(QTest::qWaitFor([&] { return t->unfinished().isEmpty(); }, 20000));
        QTest::qWait(300);
        QCOMPARE(t->unfinished(), QStringList());
    }

    void aLogThatCannotGoOnSaysSo_data() { QTest::addColumn<QString>("format"); for (const char *f : {"raw", "plain", "asciinema"}) QTest::newRow(f) << f; }
    void aLogThatCannotGoOnSaysSo()
    {
        QFETCH(QString, format);
        file("config", "look = plain\nconfirm-close = false\nlog-name = full-" + format.toUtf8() + "\nlog-format = " + format.toUtf8() + "\n");
        m_cfg->reload();
        const auto back = qScopeGuard([&] { file("config", "look = plain\nconfirm-close = false\n"); m_cfg->reload(); });
        auto *t = open("sleep 30");
        setOption("log-directory", m_dir.path()); // now: or every pane would have a log from the beginning
        const QString path = t->toggleLog();
        QVERIFY(t->logging());
        t->printForTest("BEFORE\r\n");
        const qint64 size = QFileInfo(path).size();
        QVERIFY(size > 0);
        QSignalSpy said(t, &TerminalView::said), flags(t, &TerminalView::flagsChanged);
        rlimit usual{};
        getrlimit(RLIMIT_FSIZE, &usual);
        rlimit none = usual;
        none.rlim_cur = rlim_t(size);
        const auto before = signal(SIGXFSZ, SIG_IGN);
        setrlimit(RLIMIT_FSIZE, &none);
        t->printForTest("GONE\r\n");
        t->printForTest("GONE TOO\r\n");
        const bool logging = t->logging();
        setrlimit(RLIMIT_FSIZE, &usual);
        signal(SIGXFSZ, before);
        QVERIFY(!logging);
        QTRY_COMPARE(said.count(), 1); // once
        QVERIFY2(said[0][0].toString().contains(QFileInfo(path).fileName()), qPrintable(said[0][0].toString()));
        QVERIFY(flags.count() >= 1);
        QVERIFY(textOf(path).contains("BEFORE") && !textOf(path).contains("GONE"));
        // And there can be another one
        const QString next = t->toggleLog();
        t->printForTest("AGAIN\r\n");
        t->toggleLog();
        QVERIFY(textOf(next).contains("AGAIN"));
        QCOMPARE(said.count(), 1);
    }
    void logsKnowTheirRows()
    {
        file("config", "look = plain\nconfirm-close = false\nlog-name = rows-{id}\nlog-format = plain\n");
        m_cfg->reload();
        const auto back = qScopeGuard([&] { file("config", "look = plain\nconfirm-close = false\n"); m_cfg->reload(); });
        auto *t = open("sleep 30");
        setOption("log-directory", m_dir.path()); // now: or every pane would have a log from the beginning
        for (const QSize size : {QSize(800, 480), QSize(540, 480)}) {
            t->setSize(size);
            QTest::qWait(60);
            const int w = t->gridSize().width();
            const QByteArray full(w, 'A');
            for (const QByteArray &tail : {QByteArray("12\r\x1b[2KOK"), QByteArray("12\r\x1b[KOK"), QByteArray("12\rY"), QByteArray("12\x1b[1GY"), QByteArray("12\bZ"), QByteArray("\rB"), QByteArray("\r\x1b[2KB"), QByteArray("\bB"), QByteArray("12\x1b[9DY"), QByteArray("12\x1b[99CY"),
                                           QByteArray("1234\r\x1b[2PY"), QByteArray("12\r\x1b[@Y"), QByteArray("12\r\x1b[XY"), QByteArray("12\x1b[1K3"), full + "12\r\x1b[2KOK", full + "12\rY", QByteArray("\x1b[1GB\x1b[2P"), QByteArray("\x1b[1G\x1b[@B"), QByteArray("\x1b[3G\x1b[KB")})
                for (const int cut : {0, 1, 3, 5}) { // however it arrives
                    t->printForTest("\x1b[2J\x1b[H");
                    const QString path = t->toggleLog();
                    const QByteArray all = full + tail + "\r\n";
                    t->printForTest(all.first(all.size() - 2 - qMin<qsizetype>(cut, tail.size())));
                    t->printForTest(all.last(2 + qMin<qsizetype>(cut, tail.size())));
                    t->toggleLog();
                    QString seen;
                    const QStringList rows = t->visibleRows();
                    for (int y = 0; y < 4; ++y) seen += y < 3 && !rows.value(y + 1).isEmpty() ? rows.value(y).leftJustified(w) : rows.value(y);
                    QCOMPARE(QString(textOf(path)).trimmed(), seen.trimmed());
                }
        }
    }
    void everyRowOfACommand()
    {
        auto *t = open("sleep 30");
        const int w = t->gridSize().width();
        const QByteArray prompt = "\x1b]133;A\x07$ \x1b]133;B\x07";
        QVERIFY(!t->selectCommand());
        t->printForTest(prompt);
        QVERIFY(!t->selectCommand());
        for (const int n : {1, 499, 500, 700}) {
            const QByteArray command = "echo " + QByteArray(w * n, 'a') + " xyz";
            t->printForTest("\x1b[2J\x1b[3J\x1b[H" + prompt + command + "\r\n\x1b]133;C\x07RESULT\r\n\x1b]133;D;0\x07" + prompt);
            for (int blank = 0; blank < 5; ++blank) { // Return, and nothing else
                t->clearSelection();
                QVERIFY(t->selectCommand());
                QCOMPARE(t->selectedText(), QString(command));
                t->printForTest("\r\n" + prompt);
            }
            t->printForTest("half");
            QVERIFY(t->selectCommand());
            QCOMPARE(t->selectedText(), QString("half")); // what is typed now comes first
        }
    }
    void marksInPieces()
    {
        const QByteArray p = "\x1b]133;A\x07$ \x1b]133;B\x07";
        for (const QByteArray &mark : {QByteArray("\x1b]133;C\x07"), QByteArray("\x1b]133;C\x1b\\"), QByteArray("\x1b]133;C;cmdline_url=clear\x07")}) for (int cut = 0; cut <= mark.size(); ++cut) {
            auto *t = open("sleep 30");
            QSignalSpy began(t, &TerminalView::commandStarted), ended(t, &TerminalView::commandFinished);
            t->printForTest(p + "clear\r\n" + mark.first(cut));
            t->printForTest(mark.sliced(cut) + "\x1b[H\x1b[2J");
            t->printForTest("\x1b]133;D;0\x07" + p);
            QCoreApplication::processEvents();
            QVERIFY2(began.size() == 1 && ended.size() == 1 && t->lastRun()["command"] == "clear", qPrintable(QString("%1 of %2: %3 %4 %5").arg(cut).arg(mark.size()).arg(began.size()).arg(ended.size()).arg(t->lastRun()["command"].toString())));
        }
    }
    void startingCopiesNothing()
    {
#ifndef Q_OS_LINUX
        QSKIP("a Mac has only fork() for this");
#else
        // fork() copies the list of all our memory, and whatever we write to afterwards has to be copied as well: many ms for a new tab, more with every open one.
        constexpr size_t size = 64 << 20, page = 4096;
        char *const room = static_cast<char *>(mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        QVERIFY(room != MAP_FAILED);
        const auto back = qScopeGuard([&] { munmap(room, size); });
        madvise(room, size, MADV_NOHUGEPAGE);
        const auto touch = [&] {
            rusage a{}, b{};
            getrusage(RUSAGE_THREAD, &a);
            for (size_t i = 0; i < size; i += page) const_cast<volatile char *>(room)[i] = char(i / page);
            getrusage(RUSAGE_THREAD, &b);
            return b.ru_minflt - a.ru_minflt;
        };
        QVERIFY(touch() > 10000);
        QVERIFY(touch() < 1000);
        PtyOptions o;
        o.program = "/bin/sleep";
        o.argv = {"sleep", "5"};
        std::string error;
        const auto p = Pty::spawn(o, [](int) {}, error);
        QVERIFY2(p, error.c_str());
        const long copied = touch();
        QVERIFY2(copied < 1000, qPrintable(QString("%1 pages").arg(copied)));
#endif
    }
    void aFolderThatDoesNotAnswer()
    {
#ifndef Q_OS_LINUX
        QSKIP("nothing can stand in front of the system's functions there");
#else
        // As on a network disk whose server is gone. axeTerm goes on meanwhile, and the program starts when there is an answer.
        PtyOptions o;
        o.program = "/bin/sleep";
        o.argv = {"sleep", "5"};
        o.cwd = kSlowFolder;
        std::string error;
        QElapsedTimer t;
        t.start();
        const auto p = Pty::spawn(o, [](int) {}, error);
        QVERIFY2(p, error.c_str());
        QVERIFY2(t.elapsed() < 1500, qPrintable(QString::number(t.elapsed())));
        QVERIFY(p->pid() > 0);
        QVERIFY(Pty::processName(p->pid()) != "sleep");
        QTRY_COMPARE(QString::fromStdString(Pty::processName(p->pid())), QString("sleep"));
#endif
    }
    void programsStartClean()
    {
#ifndef Q_OS_LINUX
        QSKIP("looks into /proc");
#else
        // Nothing of ours goes along: no open files, no signals that are blocked, ignored or caught. It leads its session, and has the terminal.
        const int extra = ::open("/dev/null", O_RDONLY); // on purpose not closed by itself
        const int far = fcntl(extra, F_DUPFD, 1500);
        const auto back = qScopeGuard([&] { close(extra); if (far >= 0) close(far); signal(SIGUSR2, SIG_DFL); });
        signal(SIGUSR2, SIG_IGN);
        PtyOptions o;
        o.program = "/bin/sleep";
        o.argv = {"sleep", "5"};
        std::string error;
        const auto p = Pty::spawn(o, [](int) {}, error);
        QVERIFY2(p, error.c_str());
        const QString proc = QString("/proc/%1/").arg(p->pid());
        QTRY_COMPARE(QString::fromStdString(Pty::processName(p->pid())), QString("sleep"));
        const auto held = [](const QString &of) {
            QMap<int, QString> l;
            for (const QString &n : QDir("/proc/" + of + "/fd").entryList(QDir::Files | QDir::System | QDir::NoDotAndDotDot)) {
                char to[512];
                const ssize_t size = readlink(QFile::encodeName("/proc/" + of + "/fd/" + n).constData(), to, sizeof to);
                if (size > 0) l[n.toInt()] = QString::fromLocal8Bit(to, size);
            }
            return l;
        };
        const auto theirs = held(QString::number(p->pid())), ours = held("self");
        QVERIFY(theirs.contains(0) && theirs[0].startsWith("/dev/pts/") && theirs.value(1) == theirs[0] && theirs.value(2) == theirs[0]);
        for (auto it = theirs.cbegin(); it != theirs.cend(); ++it) if (it.key() > 2) { // on GitHub's Ubuntu it has a fourth one, from wherever
            qInfo() << "it has also" << it.key() << it.value();
            QVERIFY2(it.key() < 1000 && it.value() != "/dev/null" && !ours.values().contains(it.value()), qPrintable(QString("%1 %2").arg(it.key()).arg(it.value())));
        }
        QFile f(proc + "status");
        QVERIFY(f.open(QFile::ReadOnly));
        const QString all = f.readAll();
        for (const char *what : {"SigBlk", "SigIgn", "SigCgt"}) QVERIFY2(all.contains(QRegularExpression(QString("%1:\\s*0+\n").arg(what))), qPrintable(all));
        QCOMPARE(getsid(p->pid()), p->pid());
        QCOMPARE(p->foregroundPid(), p->pid());
#endif
    }
    void aStartThatFails()
    {
        // Nobody hears of the end of a program that never was, and one that is over at once is heard of
        PtyOptions o;
        o.program = "/no/such/program";
        o.argv = {"x"};
        std::string error;
        std::atomic<int> ended = 0;
        for (int i = 0; i < 20; ++i) QVERIFY(!Pty::spawn(o, [&](int) { ++ended; }, error));
        QVERIFY(error.find("No such file") != std::string::npos);
        o.program = "/bin/sh";
        o.argv = {"sh", "-c", "exit 7"};
        std::vector<std::unique_ptr<Pty>> all;
        for (int i = 0; i < 20; ++i) { all.push_back(Pty::spawn(o, [&](int code) { if (code == 7) ++ended; }, error)); QVERIFY(all.back()); }
        QTRY_COMPARE(ended.load(), 20);
        QTest::qWait(50);
        QCOMPARE(ended.load(), 20);
    }
    void readersKnowWhereABlockIs()
    {
        TerminalView::installAccess();
        auto *t = show("one AB cat\ntwo CD dog\nend");
        QTRY_VERIFY(t->screenText().contains("end"));
        auto *a = QAccessible::queryAccessibleInterface(t)->textInterface();
        const auto told = [&] { QStringList l; for (int i = 0; i < a->selectionCount(); ++i) { int from = 0, to = 0; a->selection(i, &from, &to); l << QString("%1-%2 %3").arg(from).arg(to).arg(a->text(from, to)); } return l.join('|'); };
        const auto drag = [&](QPointF from, QPointF to, Qt::KeyboardModifiers mods) {
            QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
            QTest::mousePress(m_win.get(), Qt::LeftButton, mods, from.toPoint());
            mouse(t, to, mods);
            QTest::mouseRelease(m_win.get(), Qt::LeftButton, mods, to.toPoint());
        };
        drag(cell(t, 4.1, 0.5), cell(t, 5.9, 1.5), Qt::AltModifier);
        QCOMPARE(t->selectedText(), QString("AB\nCD"));
        QCOMPARE(told(), QString("4-6 AB|15-17 CD"));
        drag(cell(t, 5.9, 1.5), cell(t, 4.1, 0.5), Qt::AltModifier); // the other way
        QCOMPARE(told(), QString("4-6 AB|15-17 CD"));
        drag(cell(t, 4.1, 0.5), cell(t, 5.9, 1.5), Qt::NoModifier);
        QCOMPARE(told(), QString("4-17 AB cat\ntwo CD"));
        t->clearSelection();
        QCOMPARE(told(), QString());
    }
    void anotherScreenTakesTheSelection()
    {
        auto *t = show("hello world");
        QTRY_VERIFY(t->screenText().contains("hello world"));
        QSignalSpy changed(t, &TerminalView::selectionChanged);
        t->selectAll();
        t->copy();
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("hello world"));
        t->printForTest("\x1b[?1049h\x1b[2J\x1b[Halternate");
        QTRY_COMPARE(changed.count(), 2);
        QVERIFY(!t->hasSelection());
        t->copy();
        t->printForTest("\x1b[?1049l");
        t->copy();
        QVERIFY(!t->hasSelection());
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("hello world")); // what is there stays
        t->selectAll();
        t->copy();
        QVERIFY(t->hasSelection());
        // In copy mode the keyboard goes on from the cursor
        t->clearSelection();
        t->startCopyMode();
        t->printForTest("\x1b[?1049h\x1b[2J\x1b[Hanother");
        QGuiApplication::clipboard()->setText("before");
        QTest::keyClick(m_win.get(), Qt::Key_G);
        QTest::keyClick(m_win.get(), Qt::Key_V);
        QTest::keyClick(m_win.get(), Qt::Key_Right);
        QCOMPARE(t->selectedText(), QString("an"));
        QTest::keyClick(m_win.get(), Qt::Key_Escape);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("before"));
        t->printForTest("\x1b[?1049l");
    }
    void copyModeGoesOnAfterACopy()
    {
        file("config", "look = plain\nconfirm-close = false\nselection-clear-on-copy = true\n");
        m_cfg->reload();
        const auto back = qScopeGuard([&] { file("config", "look = plain\nconfirm-close = false\n"); m_cfg->reload(); });
        auto *t = record("");
        const auto press = [&](std::initializer_list<Qt::Key> keys) { for (Qt::Key k : keys) QTest::keyClick(m_win.get(), k); };
        t->startCopyMode();
        press({Qt::Key_G, Qt::Key_V, Qt::Key_Right});
        t->copy();
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("RE"));
        press({Qt::Key_Right, Qt::Key_V, Qt::Key_Right});
        QCOMPARE(t->selectedText(), QString("AD"));
        press({Qt::Key_Y});
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("AD"));
        QCOMPARE(keys(), QByteArray());
    }
    void smartSelectionKnowsLines()
    {
        file("config", "look = plain\nconfirm-close = false\nsmart-select = ^TICKET-[0-9]+$\nsmart-select = ^end +$\n");
        m_cfg->reload();
        const auto back = qScopeGuard([&] { file("config", "look = plain\nconfirm-close = false\n"); m_cfg->reload(); });
        auto *t = record("");
        const int width = t->gridSize().width();
        for (const QString &ticket : {QString("TICKET-123"), QString("TICKET-").leftJustified(width, '7'), QString("TICKET-").leftJustified(width + 9, '7')}) {
            t->printForTest("\x1b[2J\x1b[H" + ticket.toUtf8() + "\r\nbelow");
            QVERIFY2(t->smartSelect(4, 0), qPrintable(ticket));
            QCOMPARE(t->selectedText(), ticket);
        }
        t->printForTest("\x1b[2J\x1b[Hend  "); // two that were written
        QVERIFY(t->smartSelect(1, 0));
        const auto hovered = [&](int column) {
            QTest::mouseMove(m_win.get(), cell(t, 60.5, 5.5)); // Control is the command key there, as it should be
            QTest::keyPress(m_win.get(), Qt::Key_Control, Qt::ControlModifier);
            QMouseEvent e(QEvent::MouseMove, cell(t, column + 0.5, 0.5), m_win->mapToGlobal(cell(t, column + 0.5, 0.5)), Qt::NoButton, Qt::NoButton, Qt::ControlModifier);
            QCoreApplication::sendEvent(m_win.get(), &e);
            const QString link = t->hoveredLink();
            QTest::keyRelease(m_win.get(), Qt::Key_Control);
            return link;
        };
        // Addresses, however they are spelled, and only they
        for (const char *link : {"https://example.org/Path", "Https://example.org/Path", "HTTPS://example.org/Path"}) for (const char *after : {"", "\u2502total", "\u2503total", "\u2551total", " total"}) {
            t->printForTest("\x1b[2J\x1b[H" + QByteArray(link) + after + "\r\n");
            for (const int column : {0, 11}) {
                QVERIFY(t->smartSelect(column, 0));
                QCOMPARE(t->selectedText(), QString(link));
            }
            QCOMPARE(t->links(), QStringList(link));
            QCOMPARE(hovered(11), QString(link));
            t->clearSelection();
            if (*after) QVERIFY(!t->smartSelect(26, 0) || !t->selectedText().contains("example"));
        }
        t->printForTest("\x1b[2J\x1b[HMailto:a@example.org\r\n");
        QCOMPARE(hovered(3), QString("Mailto:a@example.org"));
    }
    void wordsAcrossTheEdge()
    {
        auto *t = record("");
        const int width = t->gridSize().width();
        const auto typed = [&](int before, const char *text) { t->printForTest("\x1b[2J\x1b[Hdeployment-staging deployment-prod loyalist\r\n" + QByteArray(before, ' ') + text); t->drawnForTest(0, 0); return t->wordAtCursor(); }; // where the cursor is belongs to a frame
        QCOMPARE(typed(width - 20, "deploy"), QString("deploy"));
        QCOMPARE(typed(width - 3, "deploy"), QString("deploy")); // goes on in the next row
        QCOMPARE(t->completions(), QStringList({"deployment-staging", "deployment-prod"}));
        QCOMPARE(typed(width - 6, "deploy"), QString("deploy")); // ends with the row
        QCOMPARE(t->completions(), QStringList({"deployment-staging", "deployment-prod"}));
        QCOMPARE(typed(width - 6, "deploy\x1b[D\x1b[C"), QString("deplo")); // the cursor is on the last letter, not behind it
        QCOMPARE(typed(width - 3, "dep\r\nloy"), QString("loy")); // a line of its own
        QCOMPARE(typed(width - 3, "de\u6f22loy"), QString("de\u6f22loy")); // no room for both cells of it
        QCOMPARE(typed(0, QByteArray(width * 2 + 5, 'x').constData()).size(), width * 2 + 5);
    }
    void blocksFromRightToLeft()
    {
        auto *t = show("XXabcdefYY\nXX\u05d0\u05d1\u05d2\u05d3\u05d4\u05d5YY\nXX123456YY\nend");
        QTRY_VERIFY(t->screenText().contains("end"));
        const auto drag = [&](QPointF from, QPointF to, Qt::KeyboardModifiers mods) {
            QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
            QTest::mousePress(m_win.get(), Qt::LeftButton, mods, from.toPoint());
            mouse(t, to, mods);
            QTest::mouseRelease(m_win.get(), Qt::LeftButton, mods, to.toPoint());
            return t->selectedText();
        };
        // What is under the block on the screen, in each row in the order in which it is read
        const QString all = "ab\n\u05d4\u05d5\n12";
        QCOMPARE(drag(cell(t, 2.1, 0.5), cell(t, 3.9, 2.5), Qt::AltModifier), all);
        for (int row = 0; row < 3; ++row) {
            QList<int> lit;
            for (int x = 0; x < 10; ++x) if (t->drawnForTest(x, row)["back"].value<QColor>() != t->drawnForTest(12, 3)["back"].value<QColor>()) lit << x;
            QCOMPARE(lit, QList<int>({2, 3}));
        }
        QCOMPARE(drag(cell(t, 3.9, 2.5), cell(t, 2.1, 0.5), Qt::AltModifier), all);
        QCOMPARE(drag(cell(t, 2.1, 0.5), cell(t, 3.9, 1.5), Qt::AltModifier), QString("ab\n\u05d4\u05d5")); // it ends in that row
        QCOMPARE(drag(cell(t, 1.1, 1.5), cell(t, 8.9, 1.5), Qt::AltModifier), QString("X\u05d0\u05d1\u05d2\u05d3\u05d4\u05d5Y"));
        QCOMPARE(drag(cell(t, 7.9, 1.5), cell(t, 6.1, 1.5), Qt::NoModifier), QString("\u05d0\u05d1")); // not a block
    }
    void emojiBetweenHebrewLetters()
    {
        auto *t = show("ab\u05d0\U0001f600\u05d1cd\nabX\U0001f600Ycd\nab\u05d0\u6f22\u05d1cd\nend");
        QTRY_VERIFY(t->screenText().contains("end"));
        for (int row = 0; row < 3; ++row) for (const bool backwards : {false, true}) {
            QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
            const QPointF a = cell(t, 3.1, row + 0.5), b = cell(t, 4.9, row + 0.5);
            QTest::mousePress(m_win.get(), Qt::LeftButton, Qt::NoModifier, (backwards ? b : a).toPoint());
            for (int i = 1; i <= 9; ++i) mouse(t, backwards ? b + (a - b) * i / 9 : a + (b - a) * i / 9, Qt::NoModifier);
            QTest::mouseRelease(m_win.get(), Qt::LeftButton, Qt::NoModifier, (backwards ? a : b).toPoint());
            QCOMPARE(t->selectedText(), row == 2 ? QString("\u6f22") : QString::fromUcs4(U"\U0001f600"));
        }
    }
    void theTrailEndsAtTheCursor()
    {
        file("config", "look = plain\nconfirm-close = false\ncursor-trail = true\n");
        m_cfg->reload();
        const auto back = qScopeGuard([&] { file("config", "look = plain\nconfirm-close = false\n"); m_cfg->reload(); });
        auto *t = record("");
        QSignalSpy jumped(t, &TerminalView::cursorJumped);
        const auto frame = [&](const QByteArray &text, int column) { t->printForTest("\x1b[2J\x1b[H" + text + "\x1b[1;" + QByteArray::number(column + 1) + "H"); t->drawnForTest(0, 0); };
        const QByteArray latin = "abcdefgh", hebrew = "\u05d0\u05d1\u05d2\u05d3\u05d4\u05d5\u05d6\u05d7";
        frame(latin, 18);
        for (const auto &[text, column] : {std::pair{hebrew, 0}, {hebrew, 7}, {latin, 0}, {hebrew, 0}, {latin, 0}, {latin, 7}, {latin, 6}}) {
            const QRectF before = t->cursorRect();
            jumped.clear();
            frame(text, column);
            const QRectF now = t->cursorRect();
            const bool far = std::abs(now.x() - before.x()) > 2.5 * now.width();
            QCOMPARE(jumped.count(), far ? 1 : 0);
            if (far) { QCOMPARE(jumped[0][0].toRectF(), before); QCOMPARE(jumped[0][1].toRectF(), now); }
        }
    }
    // A shell with our scripts and with these lines in its startup file, at its first prompt
    TerminalView *shellWith(const QString &shell, const QByteArray &rc)
    {
        const QString path = QStandardPaths::findExecutable(shell);
        if (path.isEmpty() || (path == "/bin/bash" && QSysInfo::kernelType() == "darwin")) return nullptr;
        static int count = 0;
        const QString home = m_dir.filePath("shell-" + QString::number(++count));
        QDir().mkpath(home + "/.config/fish");
        qputenv("HOME", home.toUtf8());
        qunsetenv("HISTFILE");
        const auto put = [&](const char *name, const QByteArray &text) { QFile f(home + '/' + name); if (f.open(QIODevice::WriteOnly)) f.write(text); };
        put(".zshenv", "skip_global_compinit=1\n");
        put(".zshrc", "PS1='box> '\nPS2='more> '\n" + rc);
        put(".bashrc", "PS1='box> '\nPS2='more> '\n" + rc);
        put(".config/fish/config.fish", "function fish_prompt; echo -n 'box> '; end\nfunction fish_greeting; end\nfunctions -e _autopair_key_bindings\n" + rc); // some systems have fish close quotes by itself
        auto *t = open(path);
        if (!QTest::qWaitFor([&] { return t->screenText().trimmed().endsWith("box>"); }, 15000)) qWarning().noquote() << "no prompt:\n" + t->screenText();
        QTest::qWait(200);
        return t;
    }
    // Types it, and waits until the shell has done it
    QVariantMap ran(TerminalView *t, const QByteArray &command)
    {
        QSignalSpy done(t, &TerminalView::commandFinished), begun(t, &TerminalView::commandStarted);
        t->sendBytes(QByteArray(command).replace('\n', '\r') + '\r');
        if (!QTest::qWaitFor([&] { return done.count() > 0; }, 20000)) return {{"command", "never ended"}, {"output", t->screenText()}};
        QTest::qWait(120);
        QVariantMap r = t->lastRun();
        r["counts"] = QString("%1 %2").arg(begun.count()).arg(done.count());
        r["said"] = begun.isEmpty() ? QString() : begun[0][0].toString();
        return r;
    }
    void bashWhateverItRemembers_data()
    {
        QTest::addColumn<QByteArray>("rc");
        QTest::newRow("as usual") << QByteArray();
        QTest::newRow("no history") << QByteArray("set +o history\n");
        QTest::newRow("none kept") << QByteArray("HISTSIZE=0\n");
        QTest::newRow("ignorespace") << QByteArray("HISTCONTROL=ignorespace\n");
        QTest::newRow("ignoredups") << QByteArray("HISTCONTROL=ignoredups\n");
        QTest::newRow("erasedups") << QByteArray("HISTCONTROL=erasedups\n");
        QTest::newRow("HISTIGNORE") << QByteArray("HISTIGNORE='*sleep*'\n");
        QTest::newRow("times") << QByteArray("HISTTIMEFORMAT='%F %T '\n");
        QTest::newRow("no promptvars") << QByteArray("shopt -u promptvars\n");
        QTest::newRow("prompt says something") << QByteArray("PROMPT_COMMAND='echo ready'\n");
        QTest::newRow("prompts say something") << QByteArray("PROMPT_COMMAND=('echo ready' 'echo steady')\n");
        QTest::newRow("prompt goes by the status") << QByteArray("PROMPT_COMMAND='(( $? )) && echo wrong'\n");
    }
    void bashWhateverItRemembers()
    {
        QFETCH(QByteArray, rc);
        auto *t = shellWith("bash", rc);
        if (!t) QSKIP("no bash that loads our script");
        for (int round = 0; round < 2; ++round) {
            for (const auto &[command, output, code] : {std::tuple<const char *, const char *, int>{"echo first", "first", 0}, {"false", "", 1}, {"false", "", 1}, {" echo ok", "ok", 0}, {"echo ready", "ready", 0}, {"echo a; (exit 5)", "a", 5}}) {
                const QVariantMap r = ran(t, command);
                QCOMPARE(r["command"].toString(), QString(command).trimmed());
                QCOMPARE(r["said"].toString(), QString(command).trimmed());
                QCOMPARE(r["counts"].toString(), QString("1 1"));
                QCOMPARE(r["output"].toString().trimmed(), QString(output));
                QCOMPARE(r["exit_code"].toInt(), code);
                QVERIFY2(!t->screenText().contains("__ghostty"), qPrintable(t->screenText()));
            }
            QCOMPARE(t->screenText().contains("wrong"), rc.contains("wrong")); // its own hooks see how the last command ended
            // An empty line is no command
            QSignalSpy done(t, &TerminalView::commandFinished);
            t->sendBytes("\r");
            QTest::qWait(300);
            QCOMPARE(done.count(), 0);
            // The tab has the name of what runs, never of what ran before
            t->sendBytes(" sleep 1\r");
            QTRY_COMPARE(t->process(), QString("sleep"));
            QVERIFY2(!t->title().contains("echo") && !t->title().contains("exit"), qPrintable(t->title()));
            QTRY_COMPARE(done.count(), 1);
            QTest::qWait(150);
            if (rc.contains("promptvars") && !round) ran(t, "shopt -s promptvars"); // from now on again
        }
    }
    void shellsSayWhatWasTyped_data() { QTest::addColumn<QString>("shell"); for (const char *s : {"bash", "zsh", "fish"}) QTest::newRow(s) << s; }
    void shellsSayWhatWasTyped()
    {
        QFETCH(QString, shell);
        auto *t = shellWith(shell, shell == "zsh" ? "unsetopt combiningchars\n" : "");
        if (!t) QSKIP("not installed");
        // What was typed, and the same again from what was understood
        for (const QByteArray &command : {QByteArray("printf '%s\\n' 'hello\n    two\n    three'"), QByteArray("printf '%s\\n' 'x  y  '"), QByteArray("printf '%s\\n' 'e\xcc\x81'"), QByteArray("printf '%s\\n' '\xc3\xa9'"),
                                          QByteArray("printf '%s\\n' 'e<0301>'"), QByteArray("printf '%s\\n' '100%25;a=b\\t#'"), QByteArray("printf '%s\\n' 'a  \n  b'")}) {
            const QVariantMap first = ran(t, command);
            QCOMPARE(first["command"].toString(), QString::fromUtf8(command));
            const QVariantMap again = ran(t, first["command"].toString().toUtf8());
            QCOMPARE(again["output"].toString(), first["output"].toString());
            QCOMPARE(again["exit_code"].toInt(), 0);
        }
        // As wide as the screen: the space between two words begins the next row
        const int room = t->gridSize().width() - int(strlen("box> echo "));
        for (int n = room - 1; n <= room + 1; ++n) {
            const QByteArray command = "echo " + QByteArray(n, 'a') + " next";
            QCOMPARE(ran(t, command)["command"].toString(), QString(command));
            if (shell != "fish") QCOMPARE(ran(t, ' ' + command)["command"].toString(), QString(command));
        }
        // However long it is
        QList<QByteArray> many;
        for (const int n : shell == "fish" ? QList<int>{300} : QList<int>{1860, 1890, 2030, 3000, 6000}) many << "true " + QByteArray(n, 'a') + " 'b  c'"; // fish looks at all of it with every letter
        many << "true '" + QByteArray("\xe6\x9d\xb1").repeated(shell == "fish" ? 250 : 800) + "'" << "true '" + QByteArray("%;").repeated(shell == "fish" ? 340 : 500) + "'";
        for (const QByteArray &command : std::as_const(many)) {
            const QVariantMap r = ran(t, command);
            QCOMPARE(r["command"].toString(), QString::fromUtf8(command));
            QCOMPARE(r["counts"].toString(), QString("1 1"));
        }
        // What a shell shows behind output that does not end its line is not a part of it
        for (const auto &[command, output] : {std::pair<const char *, const char *>{"printf '%s' '{\"count\":1}'", "{\"count\":1}"}, {"echo '{\"count\":1}'", "{\"count\":1}"}, {"printf 'a%%'", "a%"}, {"echo 'b%'", "b%"},
                                              {"printf '\342\217\216'", "\u23ce"}, {"printf 'one\ntwo'", "one\ntwo"}, {"true", ""}, {"printf '1\n2\n\n'", "1\n2"}}) {
            const QVariantMap r = ran(t, command);
            QCOMPARE(r["output"].toString().trimmed(), QString(output));
            if (*output) { QVERIFY(t->copyLastOutput()); QCOMPARE(QGuiApplication::clipboard()->text().trimmed(), QString(output)); }
        }
    }
    void ownSignOfZsh()
    {
        auto *t = shellWith("zsh", "PROMPT_EOL_MARK='-EOL-'\n");
        if (!t) QSKIP("not installed");
        QCOMPARE(ran(t, "printf abc")["output"].toString(), QString("abc"));
        QVERIFY(t->screenText().contains("abc-EOL-")); // it is still shown
        QCOMPARE(ran(t, "PROMPT_EOL_MARK=''; printf abc")["output"].toString(), QString("abc"));
        QCOMPARE(ran(t, "printf abd")["output"].toString(), QString("abd"));
    }
    void foldersAreCalledWhatTheyAre_data() { shellsSayWhatWasTyped_data(); }
    void foldersAreCalledWhatTheyAre()
    {
        QFETCH(QString, shell);
        auto *t = shellWith(shell, "");
        if (!t) QSKIP("not installed");
        const QDir top(m_dir.filePath("names-" + shell));
        top.mkpath(".");
        for (const char *name : {"app", "app#42", "review?42", "space%20literal", "slash%2Fcode", "A Normal", "caf\u00e9", "a;b:c"}) {
            top.mkdir(name);
            ran(t, ("cd '" + top.filePath(name) + "'").toUtf8());
            QTRY_COMPARE(t->cwd(), top.filePath(name));
        }
        // What a program says about its own folder ends with it
        const QString here = t->cwd();
        ran(t, "sh -c 'cd /tmp && printf \"\\033]7;file://localhost/tmp\\007\"'");
        QTRY_COMPARE(t->cwd(), here);
    }
    // It takes milliseconds to look through all processes. What ends in that time is not left over as a job without a name.
    void whatEndsMeanwhileIsNoJob()
    {
        int go[2];
        QCOMPARE(pipe(go), 0);
        std::vector<pid_t> all;
        for (int i = 0; i < 40; ++i) { // each ends when it gets a letter
            const pid_t p = fork();
            if (!p) { setpgid(0, 0); close(go[1]); for (char c; read(go[0], &c, 1) < 0;) ; _exit(0); }
            setpgid(p, p);
            all.push_back(p);
        }
        close(go[0]);
        const auto end = qScopeGuard([&] { close(go[1]); for (const pid_t p : all) waitpid(p, nullptr, 0); });
        // Shells of other tests are children of this program, too
        const auto ours = [&](const std::vector<Pty::Job> &jobs) { return size_t(std::count_if(jobs.begin(), jobs.end(), [&](const Pty::Job &j) { return std::find(all.begin(), all.end(), j.group) != all.end(); })); };
        QCOMPARE(ours(Pty::jobsOf(getpid())), all.size());
        std::thread others([&] { for (size_t i = 0; i < all.size(); ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(1)); if (::write(go[1], "x", 1) != 1) break; } });
        size_t left = all.size(), nameless = 0;
        for (QDeadlineTimer until(20000); left && !until.hasExpired();) {
            const auto jobs = Pty::jobsOf(getpid());
            left = ours(jobs);
            for (const Pty::Job &j : jobs) nameless += j.name.empty();
        }
        others.join();
        QCOMPARE(left, size_t(0)); // though nobody has asked yet how they ended
        QCOMPARE(nameless, size_t(0));
    }

    void earlyFailureStaysVisible()
    {
        auto *t = open("sh -c \"echo oops; exit 7\"");
        QSignalSpy gone(t, &TerminalView::finished);
        QTRY_VERIFY(t->screenText().contains("exited with code 7"));
        QVERIFY(t->screenText().contains("oops"));
        QCOMPARE(gone.count(), 0);
        QTest::keyClick(m_win.get(), Qt::Key_Space);
        QCOMPARE(gone.count(), 1);
    }
    void promptMarksDoNotDuplicateText()
    {
        auto *t = show("a\x1b]133;A\x1b\\b\x1b]133;B\x1b\\c\r\nend\r\n");
        QTRY_VERIFY(t->screenText().contains("end"));
        QCOMPARE(t->screenText().trimmed(), QString("a\nbc\nend"));
    }
    void movingCursorCountsAsPainting()
    {
        // Afterglow is recorded on every repaint. A cursor that moves over empty
        // cells changes no text, and used to leave gaps in its trail.
        auto *t = open("cat");
        QTest::qWait(200);
        QSignalSpy painted(t, &TerminalView::painted);
        for (int i = 1; i <= 5; ++i) {
            painted.clear();
            QTest::keyClick(m_win.get(), Qt::Key_Space);
            QTRY_VERIFY_WITH_TIMEOUT(painted.count() > 0, 1000);
            QTest::qWait(60);
        }
    }
    void missingProgram()
    {
        auto *t = open("/no/such/program");
        QTRY_VERIFY(t->screenText().contains("could not start /no/such/program: No such file"));
        QSignalSpy over(t, &TerminalView::finished);
        QTest::keyClick(m_win.get(), Qt::Key_Space);
        QCOMPARE(over.size(), 1);
        // One that is there, and cannot be run
        t = open(file("plain.txt", "x"));
        QTRY_VERIFY(t->screenText().contains("Permission denied"));
    }

    void resizeStorm()
    {
        auto *t = open("sh -c \"while :; do echo resize resize 日本語 🚀; done\"");
        for (int i = 0; i < 400; ++i) {
            t->setSize({double(60 + (i * 37) % 900), double(40 + (i * 53) % 700)});
            QCoreApplication::processEvents();
        }
        QVERIFY(t->gridSize().width() > 1);
    }
    void flood()
    {
        QByteArray d;
        for (int i = 0; i < 300000; ++i) d += "\x1b[3" + QByteArray::number(i % 8) + "mthe quick brown fox " + QByteArray::number(i) + "\x1b[0m\r\n";
        d += "THE-END\r\n";
        QElapsedTimer e;
        file("in", d);
        e.start();
        auto *t = open("sh -c \"cat " + m_dir.filePath("in") + "; sleep 60\"");
        QTRY_VERIFY_WITH_TIMEOUT(t->screenText().right(200).contains("THE-END"), 20000);
        qInfo("%.1f MB in %lld ms", double(d.size()) / 1e6, e.elapsed());
    }

    void settingsAreNotLost()
    {
        auto read = [&](const QString &p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        // A file that may not be written
        const QString p = file("firm", "look = plain\nfont-size = 11\n");
        {
            Config c(p);
            QFile::setPermissions(p, QFile::ReadOwner);
            if (QFile(p).open(QIODevice::ReadWrite)) QSKIP("permissions mean nothing to this user");
            c.set("font-size", 20.0);
            c.set("palette", "3=#112233");
            QTRY_VERIFY(!c.errors().isEmpty());
            QVERIFY(c.errors()[0].contains(p));
            QVERIFY(!c.addLine("trigger", "notify Success").isEmpty());
            QVERIFY(!c.setShortcut("copy", Qt::Key_X, Qt::ControlModifier));
            c.reload();
            QCOMPARE(c.value("font-size").toDouble(), 20.0); // it holds until we end
            QCOMPARE(c.color("3"), QColor("#112233"));
            QCOMPARE(read(p), QByteArray("look = plain\nfont-size = 11\n"));
            QFile::setPermissions(p, QFile::ReadOwner | QFile::WriteOwner);
            c.flush();
            QCOMPARE(read(p), QByteArray("look = plain\nfont-size = 20\npalette = 3=#112233\n"));
            QVERIFY(c.errors().isEmpty());
            QCOMPARE(c.addLine("trigger", "notify Success"), QString());
            QCOMPARE(c.triggers().size(), 1);
        }
        // One that may not even be read
        const QString q = file("shut", "font-size = 17\n# preserve these\n");
        {
            Config c(q);
            QFile::setPermissions(q, QFile::WriteOwner);
            QVERIFY(c.addLine("trigger", "notify Success").contains(q));
            c.set("font-size", 9.0);
            c.flush();
            QFile::setPermissions(q, QFile::ReadOwner | QFile::WriteOwner);
            QCOMPARE(read(q), QByteArray("font-size = 17\n# preserve these\n"));
        }
        // One that is not there yet
        {
            Config c(m_dir.filePath("fresh"));
            QCOMPARE(c.addLine("trigger", "notify Success"), QString());
            c.flush();
            QVERIFY(read(m_dir.filePath("fresh")).endsWith("\ntrigger = notify Success\n"));
        }
        // A file included later has the last word, so ours goes behind it
        const QString deep = file("deep.conf", "palette = 1=#111111\n"), more = file("later.conf", "font-size = 15\nconfig-file = deep.conf\n");
        const QString r = file("front", "font-size = 11\npalette = 1=#222222\npalette = 2=#333333\n# mine\nconfig-file = later.conf\nbold-is-bright = true\n");
        Config c(r);
        QCOMPARE(c.value("font-size").toDouble(), 15.0);
        c.set("font-size", 24.0);
        c.set("palette", "1=#abcdef");
        c.set("palette", "2=#fedcba");
        c.flush();
        c.reload();
        QCOMPARE(c.value("font-size").toDouble(), 24.0);
        QCOMPARE(c.color("1"), QColor("#abcdef"));
        QCOMPARE(c.color("2"), QColor("#fedcba"));
        QCOMPARE(read(r), QByteArray("palette = 2=#fedcba\n# mine\nconfig-file = later.conf\nbold-is-bright = true\nfont-size = 24\npalette = 1=#abcdef\n"));
        QCOMPARE(read(more), QByteArray("font-size = 15\nconfig-file = deep.conf\n"));
        QCOMPARE(read(deep), QByteArray("palette = 1=#111111\n"));
        c.set("font-size", 25.0); // and now it stays where it is
        c.flush();
        QVERIFY(read(r).endsWith("font-size = 25\npalette = 1=#abcdef\n"));
    }
    // Settings are written in the background. Whether there is room for them turns out in the end.
    void noRoomForSettings()
    {
        auto read = [](const QString &p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        const QString p = file("full", "look = plain\nfont-size = 11\n");
        Config c(p);
        rlimit usual{};
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &usual), 0);
        rlimit none = usual;
        none.rlim_cur = 5;
        const auto before = signal(SIGXFSZ, SIG_IGN);
        auto go = std::make_shared<std::promise<void>>(); // until then the writer has something else to do, or it would be a matter of luck who is first
        Writer::disk().start([f = go->get_future().share()]() -> Writer::Then { f.wait(); return {}; }, "something else");
        {
            const auto end = qScopeGuard([&] { go->set_value(); c.flush(); setrlimit(RLIMIT_FSIZE, &usual); signal(SIGXFSZ, before); }); // also if it fails here: others want to write as well
            c.set("font-size", 20.0);
            setrlimit(RLIMIT_FSIZE, &none);
            c.reload(); // on its way to the disk
            QVERIFY(c.errors().isEmpty());
            QCOMPARE(c.value("font-size").toDouble(), 20.0);
        }
        QVERIFY2(c.errors().value(0).startsWith("Not saved"), qPrintable(c.errors().join('|')));
        QCOMPARE(read(p), QByteArray("look = plain\nfont-size = 11\n"));
        c.reload();
        QCOMPARE(c.value("font-size").toDouble(), 20.0); // it holds until we end
        c.set("line-height", 1.5); // and goes along with the next one
        c.flush();
        QCOMPARE(read(p), QByteArray("look = plain\nfont-size = 20\nline-height = 1.5\n"));
        QVERIFY(c.errors().isEmpty());
        // One after the other, faster than they can be written
        for (int i = 1; i <= 40; ++i) { c.set("font-size", 10.0 + i); c.setListed("env", "N=" + QString::number(i), true); QCOMPARE(c.value("font-size").toDouble(), 10.0 + i); QCOMPARE(c.entries("env").size(), i); }
        c.flush();
        Config again(p);
        QCOMPARE(again.value("font-size").toDouble(), 50.0);
        QCOMPARE(again.entries("env").size(), 40);
    }
    static QByteArray textOf(const QString &p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }
    void somebodyElseWritesMeanwhile()
    {
        // An editor saves the same file while ours is on its way there: both changes have to be in it.
        for (const bool replaced : {false, true}) {
            const QString p = file("both", "look = plain\nfont-size = 11\n");
            Config c(p);
            Busy busy;
            c.set("font-size", 18.0);
            c.reload(); // which saves it first
            c.setListed("env", "N=1", true);
            const QByteArray more = "# added in editor\ncursor-style = bar\n";
            if (replaced) QVERIFY(Writer::write(p, textOf(p) + more));
            else { QFile f(p); QVERIFY(f.open(QIODevice::Append)); f.write(more); }
            busy.end(c, true);
            QCOMPARE(textOf(p), QByteArray("look = plain\nfont-size = 18\n# added in editor\ncursor-style = bar\nenv = N=1\n"));
            QTRY_COMPARE(c.value("cursor-style").toString(), QString("bar"));
            QCOMPARE(c.value("font-size").toDouble(), 18.0);
            QVERIFY2(c.errors().isEmpty(), qPrintable(c.errors().join('|')));
        }
    }
    void whatCouldNotBeSavedIsNotLost_data()
    {
        QTest::addColumn<int>("how");
        for (int i = 0; i < 6; ++i) QTest::newRow(qPrintable(QString::number(i))) << i;
    }
    void whatCouldNotBeSavedIsNotLost()
    {
        QFETCH(int, how);
        const QByteArray start = "look = amber\nbackground = #ee44ee\nfont-size = 12\nenv = OLD=1\n";
        const auto change = [&](Config &c) {
            if (how == 0) QVERIFY(c.setShortcut("copy", Qt::Key_X, kCtrl));
            if (how == 1) QCOMPARE(c.addLine("trigger", "notify Success"), QString());
            if (how == 2) c.setListed("env", "N=1", true);
            if (how == 3) c.setListed("env", "OLD=1", false);
            if (how == 4) c.applyLook("plain");
            if (how == 5) { c.set("font-size", 22.0); c.applyLook("plain"); c.set("background", "#010203"); c.setListed("env", "N=1", true); c.set("bloom", 0.25); c.reload(); }
        };
        // As it is when nothing goes wrong
        const QString good = file("good", start), bad = file("bad", start);
        { Config c(good); change(c); c.set("cursor-style", "bar"); c.flush(); }
        Config c(bad);
        Busy busy;
        change(c);
        const auto now = [&] { return c.background().name() + QString(" %1 %2 ").arg(c.entries("env").size()).arg(c.triggers().size()) + c.actionForChord(Qt::Key_X, int(kCtrl)) + c.value("font-size").toString() + c.value("bloom").toString(); };
        const QString wanted = now();
        busy.end(c, false);
        for (int i = 0; i < 2; ++i) {
            QCOMPARE(textOf(bad), start);
            QVERIFY2(c.errors().value(0).startsWith("Not saved"), qPrintable(c.errors().join('|')));
            QCOMPARE(now(), wanted); // it holds until we end
            QTest::qWait(230); // the folder has changed, and it is read again
        }
        c.set("cursor-style", "bar"); // the next one takes it along
        c.flush();
        QCOMPARE(textOf(bad), textOf(good));
        QVERIFY(c.errors().isEmpty());
        QCOMPARE(now(), wanted);
    }
    void onlyWhatAnOptionMayBeIsSet()
    {
        const QByteArray start = "look = plain\ncursor-blink = false\nfont-size = 17\ntab-position = left\npalette = 0=#112233\ntext-color = #123456\n";
        const QString p = file("strict", start);
        Config c(p);
        for (const auto &[key, value] : {std::pair<const char *, const char *>{"font-size", "oops"}, {"font-size", "22pt"}, {"font-size", ""}, {"cursor-blink", "off"}, {"cursor-blink", ""}, {"tab-position", "nothing"},
                                         {"font-pixels", "1.5"}, {"text-color", "reddish"}, {"palette", "bad=#ee3322"}, {"palette", "=#ee3322"}, {"palette", "256=#334455"}, {"palette", "-1=#334455"}, {"palette", "3=oops"},
                                         {"palette", "#ee3322"}, {"palette", "99999999999=#334455"}, {"background", "nope"}, {"look", "a\nb"}, {"nonsense", "1"}}) {
            QVERIFY2(!c.set(key, value), qPrintable(QString("%1=%2").arg(key, value)));
            c.flush();
            QCOMPARE(textOf(p), start);
        }
        QCOMPARE(c.color("0").name(), QString("#112233"));
        QVERIFY(!c.value("cursor-blink").toBool());
        QVERIFY(c.set("font-size", "20.5") && c.set("cursor-blink", "true") && c.set("tab-position", "top") && c.set("palette", "3=#554433") && c.set("palette", "255 = #010203") && c.set("palette", "0=#445566") && c.set("text-color", ""));
        c.flush();
        Config again(p);
        QCOMPARE(again.value("font-size").toDouble(), 20.5);
        QVERIFY(again.value("cursor-blink").toBool() && again.errors().isEmpty());
        QCOMPARE(again.color("0").name() + again.color("3").name() + again.color("255").name(), QString("#445566#554433#010203"));
    }
    void quotesAreKept()
    {
        const QString p = file("quotes", "look = plain\ncommand = \"top -d 1\"\n"); // from before: quotes around all of it say nothing
        Config c(p);
        QCOMPARE(c.value("command").toString(), QString("top -d 1"));
        for (const QString &said : {QString("\"/home/test/my app\""), QString("\"printf\" \"two words\""), QString("printf \"two words\""), QString("\"\""), QString("\""), QString(), QString("\"\"a\"\""), QString("plain")}) {
            c.set("command", said);
            c.setListed("env", "A=\"b\"", true);
            c.flush();
            c.reload();
            QCOMPARE(c.value("command").toString(), said);
            QCOMPARE(c.list("env"), QStringList{"A=\"b\""});
        }
    }
    void keysThatNobodyKnows()
    {
        const QString p = file("chords", "look = plain\n");
        for (const char *chord : {"ctrol+x", "ctrl+noSuchKey+x", "ctrl+x+y", "ctrl++x", "+x", "ctrl+", "x+", "ctrl+noSuchKey", "ctrl+b>ctrol+x"}) {
            file("chords", QByteArray("look = plain\nkeybind = ") + chord + "=new_tab\n");
            Config c(p);
            QVERIFY2(c.errors().size() == 1 && c.errors()[0].contains(chord), qPrintable(QString(chord) + ": " + c.errors().join('|')));
            QVERIFY(c.actionForChord(Qt::Key_X, 0).isEmpty() && c.actionForChord(Qt::Key_Y, int(kCtrl)).isEmpty());
        }
        for (const char *chord : {"ctrl+x", "Ctrl + X", "x", "ctrl+plus", "shift+ctrl+x"}) {
            file("chords", QByteArray("look = plain\nkeybind = ") + chord + "=new_tab\n");
            QVERIFY2(Config(p).errors().isEmpty(), chord);
        }
        // Of two that begin alike the short one comes first, in whichever order they were written. The long one cannot be typed, and that is said
        const auto keyed = [](Config &c, QList<QKeyCombination> &typed, Qt::Key k, Qt::KeyboardModifiers m, bool *pending) { QKeyEvent e(QEvent::KeyPress, k, m, m ? QString() : QString(QChar(int(k))).toLower()); return c.sequenceFor(typed, &e, pending); };
        for (const char *both : {"keybind = ctrl+b>c>d=text:long\nkeybind = ctrl+b>c=text:short\n", "keybind = ctrl+b>c=text:short\nkeybind = ctrl+b>c>d=text:long\n"}) {
            file("chords", QByteArray("look = plain\n") + both);
            Config c(p);
            QList<QKeyCombination> typed;
            bool pending = false;
            QCOMPARE(keyed(c, typed, Qt::Key_B, kCtrl, &pending), QString());
            QVERIFY(pending && typed.size() == 1);
            QCOMPARE(keyed(c, typed, Qt::Key_C, Qt::NoModifier, &pending), QString("text:short"));
            QVERIFY(!pending && typed.isEmpty());
            QVERIFY2(c.errors().size() == 1 && c.errors()[0].contains("ctrl+b>c>d"), qPrintable(c.errors().join('|')));
        }
    }
    void keysOfAnActionAreAllReplaced()
    {
        const auto has = [](Config *c) { QStringList l; for (const auto &[k, m] : {std::pair<int, Qt::KeyboardModifiers>{Qt::Key_X, kCtrl}, {Qt::Key_N, kCtrl}, {Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier}, {Qt::Key_Y, kCtrl}}) if (c->actionForChord(k, int(m)) == "new_tab") l << QString(QChar(k)); return l.join(""); };
        // From an included file
        file("more.conf", "keybind = ctrl+x=new_tab\nkeybind = ctrl+y=copy\n");
        const QString p = file("keys-of", "look = plain\nconfig-file = more.conf\n");
        Config c(p);
        const QString first = has(&c);
        QVERIFY(first.contains('X'));
        QVERIFY(c.setShortcut("new_tab", 0, 0));
        QCOMPARE(has(&c), QString());
        QVERIFY(c.setShortcut("new_tab", Qt::Key_N, kCtrl));
        QCOMPARE(has(&c), QString("N"));
        c.flush();
        c.reload();
        QCOMPARE(has(&c), QString("N"));
        QCOMPARE(c.actionForChord(Qt::Key_Y, int(kCtrl)), QString("copy"));
        c.resetShortcut("new_tab");
        QCOMPARE(has(&c), first);
        // And from the main settings into a profile
        file("keys-of", "look = plain\nkeybind = ctrl+x=new_tab\n");
        c.reload();
        const QString name = c.createProfile("Keys of mine");
        Config *mine = c.profile(name);
        QVERIFY(mine && has(mine) == first);
        QVERIFY(mine->setShortcut("new_tab", 0, 0));
        QCOMPARE(has(mine), QString());
        QVERIFY(mine->setShortcut("new_tab", Qt::Key_N, kCtrl));
        QCOMPARE(has(mine), QString("N"));
        QCOMPARE(has(&c), first); // which keeps its own
        mine->resetShortcut("new_tab");
        QCOMPARE(has(mine), first);
        QFile::remove(m_dir.filePath("profiles/" + name + ".conf"));
    }
    void filesAreWatched()
    {
        // Whatever the settings come from: saved in place, replaced, or only made later
        QDir(m_dir.path()).mkpath("parts"); QDir(m_dir.path()).mkpath("looks"); QDir(m_dir.path()).mkpath("themes");
        const auto inPlace = [&](const QString &name, const QByteArray &text) { file(name, text); };
        const auto replaced = [&](const QString &name, const QByteArray &text) { QVERIFY(Writer::write(m_dir.filePath(name), text)); };
        const QString p = file("watched", "look = plain\nfont-size = 13\nconfig-file = ?parts/more.conf\nconfig-file = ?later/on/more.conf\n");
        {
            Config c(p);
            const auto size = [&] { return c.value("font-size").toDouble(); };
            QCOMPARE(size(), 13.0);
            QTest::qWait(150);
            inPlace("parts/more.conf", "font-size = 22\n");
            QTRY_COMPARE_WITH_TIMEOUT(size(), 22.0, 3000);
            inPlace("parts/more.conf", "font-size = 25\n");
            QTRY_COMPARE_WITH_TIMEOUT(size(), 25.0, 3000);
            QFile::remove(m_dir.filePath("parts/more.conf"));
            QTRY_COMPARE_WITH_TIMEOUT(size(), 13.0, 3000);
            replaced("parts/more.conf", "font-size = 28\n");
            QTRY_COMPARE_WITH_TIMEOUT(size(), 28.0, 3000);
            QDir(m_dir.path()).mkpath("later/on"); // not even its folder was there
            QTest::qWait(150);
            inPlace("later/on/more.conf", "font-size = 31\n");
            QTRY_COMPARE_WITH_TIMEOUT(size(), 31.0, 3000);
        }
        const auto follows = [&](const char *what, const QString &name) {
            Config c(p);
            const auto is = [&](const char *color) { return QTest::qWaitFor([&] { return c.background().name() == color; }, 3000); };
            QVERIFY2(is("#112233"), what);
            QTest::qWait(150);
            inPlace(name, "background = #aabbcc\n");
            QVERIFY2(is("#aabbcc"), what);
            replaced(name, "background = #775533\n");
            QVERIFY2(is("#775533"), what);
            QTest::qWait(150);
            inPlace(name, "background = #223344\n");
            QVERIFY2(is("#223344"), what);
            QVERIFY(c.errors().isEmpty());
        };
        inPlace("looks/owned.look", "background = #112233\n");
        inPlace("watched", "look = owned\n");
        follows("a look", "looks/owned.look");
        inPlace("themes/local", "background = #112233\n");
        inPlace("watched", "look = plain\ntheme = " + m_dir.filePath("themes/local").toUtf8() + "\n");
        follows("a theme", "themes/local");
        inPlace("themes/local", "background = #112233\n");
        inPlace("watched", "look = plain\ntheme = light:" + m_dir.filePath("themes/local").toUtf8() + ",dark:" + m_dir.filePath("themes/local").toUtf8() + "\n");
        follows("a theme for day and night", "themes/local");
        QFile::remove(m_dir.filePath("looks/owned.look"));
    }
    void picturesOfLooksShowTheirColors()
    {
        const QString day = file("MyDay", "background = #e1e2e3\nforeground = #212223\npalette = 1=#ff0101\n"), night = file("MyNight", "background = #111213\nforeground = #f1f2f3\npalette = 1=#ff0102\n");
        const auto swatch = [](const Config &c, const QString &look) { QStringList l; for (const QVariant &v : c.themeSwatch(look)) l << v.value<QColor>().name(); return l; };
        const auto now = [](const Config &c) { QStringList l{c.background().name(), c.foreground().name()}; for (int i = 1; i < 7; ++i) l << c.ink(i).name(); return l; };
        for (const QByteArray &base : {QByteArray("look = plain\n"), QByteArray("look = amber\n"), QByteArray("look = plain\ntheme = " + night.toUtf8() + '\n'),
                                       QByteArray("look = plain\ntheme = light:" + day.toUtf8() + ",dark:" + night.toUtf8() + '\n'), QByteArray("look = plain\ntheme = dark:" + night.toUtf8() + ",light:" + day.toUtf8() + '\n')}) {
            for (const bool picked : {false, true}) {
                Config c(file("pictured", base));
                if (picked) { c.set("palette", "1=#aa99ff"); c.set("background", "#224466"); c.set("foreground", "#ffeedd"); }
                const QString name = c.saveLook("Pictured");
                QCOMPARE(name, QString("pictured"));
                c.flush();
                c.reload();
                QCOMPARE(swatch(c, name), now(c));
                c.set("background", "#000001"); // what is changed since then is not a part of it
                QVERIFY(swatch(c, name)[0] != "#000001");
                c.flush();
                QFile::remove(m_dir.filePath("looks/pictured.look"));
            }
        }
    }
    void aLookIsReplacedByItsName()
    {
        const QString p = file("named", "look = plain\n");
        Config c(p);
        c.set("bloom", 0.51);
        QCOMPARE(c.saveLook("Work Desk"), QString("work-desk"));
        c.set("bloom", 0.67);
        QCOMPARE(c.saveLook("Work-Desk"), QString("work-desk-2"));
        QFile::remove(m_dir.filePath("looks/work-desk.look"));
        c.reload();
        c.set("bloom", 0.89);
        QVERIFY(c.hasLook("Work-Desk"));
        QCOMPARE(c.saveLook("Work-Desk"), QString("work-desk-2")); // the one that was asked about, though the shorter name is free
        int n = 0;
        for (const QVariant &l : c.looks()) n += l.toMap()["title"].toString() == "Work-Desk";
        QCOMPARE(n, 1);
        QFile::remove(m_dir.filePath("looks/work-desk-2.look"));
    }
    void aProfileIsNotMadeTwice()
    {
        Config c(file("profiled", "look = plain\n"));
        QCOMPARE(c.createProfile("work-desk"), QString("work-desk"));
        c.profile("work-desk")->set("font-size", 24.0);
        c.flush();
        for (const char *again : {"Work Desk", "work-desk", " WORK/desk ", "..."}) QVERIFY2(c.createProfile(again).isEmpty(), again);
        QCOMPARE(c.createProfile("Work Area"), QString("work-area"));
        QCOMPARE(c.profiles().filter("work").size(), 2);
        QCOMPARE(c.profile("work-desk")->value("font-size").toDouble(), 24.0);
        for (const char *n : {"work-desk", "work-area"}) c.deleteProfile(n);
    }
    void shortcutsWithAConditionAreShortcuts()
    {
        const QString p = file("cond", "keybind = ctrl+c=performable:copy\n");
        Config c(p);
        QVERIFY(c.shortcutChanged("copy"));
        QVERIFY(c.setShortcut("copy", 0, 0));
        QCOMPARE(c.shortcutFor("copy"), QString());
        QCOMPARE(c.actionForChord(Qt::Key_C, kCtrl), QString());
        QVERIFY(c.setShortcut("copy", Qt::Key_X, kCtrl));
        c.reload();
        QCOMPARE(c.actionForChord(Qt::Key_X, kCtrl), QString("copy"));
        QCOMPARE(c.actionForChord(Qt::Key_C, kCtrl), QString());
        c.resetShortcut("copy");
        QVERIFY(!c.shortcutChanged("copy"));
    }
    void sharedLooksKeepTheirColors()
    {
        Config c(file("sharing", "look = ibm-3278\nbackground = #102030\nforeground = #feddcc\npalette = 1=#abcdef\npalette = 33=#012345\ncursor-color = #ff3344\nlink-color = #09f9aa\n"));
        const QString name = c.saveLook("Test Tube"), was = m_dir.filePath("looks/" + name + ".look"), copy = m_dir.filePath("copy.look");
        QVERIFY(QFile::copy(was, copy));
        c.deleteLook("none");
        QVERIFY(QFile::remove(was));
        c.reload();
        c.applyLook("plain");
        QCOMPARE(c.importLook(QUrl::fromLocalFile(copy)), name);
        c.reload();
        QCOMPARE(c.color("1"), QColor("#abcdef"));
        QCOMPARE(c.color("33"), QColor("#012345"));
        QFile a(copy), b(was);
        QVERIFY(a.open(QIODevice::ReadOnly) && b.open(QIODevice::ReadOnly));
        QCOMPARE(b.readAll(), a.readAll());
        QVERIFY(!c.importLook(QUrl::fromLocalFile(file("only.look", "title = Only\nbackground = #010203\nforeground = nonsense\n"))).isEmpty());
        QFile only(m_dir.filePath("looks/only.look"));
        QVERIFY(only.open(QIODevice::ReadOnly));
        const QByteArray text = only.readAll();
        QVERIFY(text.contains("#010203") && !text.contains("nonsense"));
    }
    void configKeepsTheFile()
    {
        const QByteArray before = "# my notes\nlook = boring\n\nbloom = 0.9   \n# keep = me\nkeybind = ctrl+shift+s=split_right\n";
        const QString p = file("cfg2", before);
        QByteArray after;
        {
            Config c(p);
            QVERIFY(c.errors().isEmpty());
            QCOMPARE(c.value("bloom").toDouble(), 0.9);
            c.set("font-size", 15.5);
            c.set("look", "ghost");
            c.flush();
            QFile f(p);
            QVERIFY(f.open(QIODevice::ReadOnly));
            after = f.readAll();
            QCOMPARE(after, QByteArray("# my notes\nlook = ghost\n\nbloom = 0.9   \n# keep = me\nkeybind = ctrl+shift+s=split_right\nfont-size = 15.5\n"));
            c.applyLook("plasma"); // hand-tuned values are kept as comments
            c.flush();
            QFile g(p);
            QVERIFY(g.open(QIODevice::ReadOnly));
            QVERIFY(g.readAll().contains("# bloom = 0.9"));
            QCOMPARE(c.value("bloom").toDouble(), 0.7);
            QKeyEvent k(QEvent::KeyPress, Qt::Key_S, kCtrl | Qt::ShiftModifier);
            QCOMPARE(c.actionFor(&k), QString("split_right"));
        }
        m_cfg = std::make_unique<Config>(m_dir.filePath("config"));
    }
    void reloadKeepsUnsavedChanges()
    {
        const QString p = file("cfg4", "font-size = 10\n");
        Config c(p);
        file("cfg4", "font-size = 11\n");
        QTest::qWait(30); // noticed, but not read yet
        c.set("font-size", 20.0);
        for (int i = 0; i < 20; ++i) {
            QCOMPARE(c.value("font-size").toDouble(), 20.0);
            QTest::qWait(30);
        }
        m_cfg = std::make_unique<Config>(m_dir.filePath("config"));
    }
    void shortcutsCanBeEdited()
    {
        const int cs = int(Qt::ControlModifier | Qt::ShiftModifier), ca = int(Qt::ControlModifier | Qt::AltModifier);
        const QByteArray before = "# mine\nlook = boring\nkeybind = ctrl+alt+g=text:git log\\r\n";
        const QString p = file("cfgkeys", before);
        auto text = [&] { Writer::disk().waitForDone(); QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        {
            Config c(p);
            QVERIFY(!c.shortcutChanged("new_tab"));
            QVERIFY(c.setShortcut("new_tab", Qt::Key_Y, ca));
            QCOMPARE(c.actionForChord(Qt::Key_Y, ca), QString("new_tab"));
            QVERIFY(c.shortcutChanged("new_tab"));
            QVERIFY(text().startsWith("# mine\nlook = boring\n"));
            QVERIFY(text().contains("text:git log\\r"));
#ifndef Q_OS_MACOS
            QCOMPARE(c.actionForChord(Qt::Key_T, cs), QString());
            // Its old keys go to another action, then it moves again: the other keeps them.
            QVERIFY(c.setShortcut("search", Qt::Key_T, cs));
            QVERIFY(c.setShortcut("new_tab", Qt::Key_U, ca));
            QCOMPARE(c.actionForChord(Qt::Key_T, cs), QString("search"));
            QCOMPARE(c.actionForChord(Qt::Key_Y, ca), QString());
            // Shifted punctuation is stored under its base key.
            QVERIFY(c.setShortcut("reset", Qt::Key_BraceLeft, ca | int(Qt::ShiftModifier)));
            QVERIFY(text().contains("keybind = ctrl+alt+shift+[=reset"));
            c.resetShortcut("reset");
            c.resetShortcut("search");
#endif
            QVERIFY(c.setShortcut("new_tab", 0, 0)); // none at all
            QCOMPARE(c.shortcutFor("new_tab"), QString());
            c.resetShortcut("new_tab");
            QVERIFY(!c.shortcutChanged("new_tab"));
            QCOMPARE(text(), before);
            QVERIFY(c.errors().isEmpty());
        }
        m_cfg = std::make_unique<Config>(m_dir.filePath("config"));
    }
    void rules()
    {
        Config c(file("rules", "rule = process:ssh* tab-color=#ff0000 badge=\"FAR AWAY\"\nrule = folder:~/prod* tint=#400000 badge=PROD\n"));
        QVERIFY2(c.errors().isEmpty(), qPrintable(c.errors().join('\n')));
        QVERIFY(c.rulesFor("/tmp", "bash", "").isEmpty());
        QCOMPARE(c.rulesFor("/tmp", "ssh", "")["badge"].toString(), QString("FAR AWAY"));
        const auto both = c.rulesFor(QDir::homePath() + "/prod/api", "ssh", "");
        QCOMPARE(both["badge"].toString(), QString("PROD")); // the last one wins
        QCOMPARE(both["tabColor"].toString(), QString("#ff0000"));
        Config bad(file("rules2", "rule = weather:rain badge=x\nrule = folder:/x tint=nocolor\nrule = folder:/x\n"));
        QCOMPARE(bad.errors().size(), 3);
    }
    void newKindsOfLines()
    {
        file("more.conf", "badge = included\nkeybind = ctrl+b>c=new_tab\n");
        Config c(file("kinds", "config-file = more.conf\nconfig-file = ?missing.conf\ntrigger = highlight:#ffcc00 WARN.*\n"
                               "trigger = notify done$\nsnippet = Log=git log\\r\nprofile = Box=ssh box\ntab-title = folder\n"));
        QVERIFY2(c.errors().isEmpty(), qPrintable(c.errors().join('\n')));
        QCOMPARE(c.value("badge").toString(), QString("included"));
        QCOMPARE(c.triggers().size(), 2);
        QCOMPARE(c.entries("profile").at(0).toMap()["value"].toString(), QString("ssh box"));
        QList<QKeyCombination> typed;
        bool pending = false;
        QKeyEvent b(QEvent::KeyPress, Qt::Key_B, kCtrl), n(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier), x(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier);
        QVERIFY(c.sequenceFor(typed, &b, &pending).isEmpty() && pending);
        QCOMPARE(c.sequenceFor(typed, &n, &pending), QString("new_tab"));
        QVERIFY(c.sequenceFor(typed, &b, &pending).isEmpty() && pending);
        QVERIFY(c.sequenceFor(typed, &x, &pending).isEmpty() && !pending && typed.isEmpty());

        Config bad(file("bad", "tab-title = sideways\nbold-color = nonsense\ntrigger = explode x\ntrigger = notify (\nconfig-file = missing.conf\nsnippet = none\n"));
        QCOMPARE(bad.errors().size(), 6);
        Config loop(file("loop", "config-file = loop\n"));
        QCOMPARE(loop.errors().size(), 1);
    }
    void configReportsMistakes()
    {
        Config c(file("cfg3", "look = nope\nfont-size = big\nwhat = 1\nkeybind = ctrl+blah=copy\nprograms-may-not = title mouse\nprograms-may-not = title, wheel\n"));
        QCOMPARE(c.errors().size(), 5); // the last line is fine
        m_cfg = std::make_unique<Config>(m_dir.filePath("config"));
    }
    void ownLooks()
    {
        QTemporaryDir d;
        const QString p = d.filePath("config");
        { QFile f(p); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("look = amber\n# mine\n"); }
        {
            Config c(p);
            c.set("bloom", 0.33);
            c.set("text-color", "#12ab34");
            QCOMPARE(c.color("text"), QColor("#12ab34"));
            QCOMPARE(c.saveLook("My Look!"), QString("my-look"));
            QCOMPARE(c.value("look").toString(), QString("my-look"));
            c.applyLook("boring");
            QCOMPARE(c.value("bloom").toDouble(), 0.5);
            c.applyLook("my-look");
            QCOMPARE(c.value("bloom").toDouble(), 0.33);
            QCOMPARE(c.color("text"), QColor("#12ab34"));
            QVERIFY(c.errors().isEmpty());
            c.set("bloom", 0.9);
            QVERIFY(c.isSet("bloom"));
            c.unset("bloom");
            QVERIFY(!c.isSet("bloom"));
            QCOMPARE(c.value("bloom").toDouble(), 0.33);
            // Nothing outside the looks folder can be named.
            QCOMPARE(c.saveLook("../../x"), QString("x"));
            QVERIFY(QFile::exists(d.filePath("looks/x.look")));
        }
        m_cfg = std::make_unique<Config>(m_dir.filePath("config"));
    }
    void includedFilesHaveTheLastWord()
    {
        const auto read = [&] { QFile f(m_dir.filePath("inc/more.conf")); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        QDir(m_dir.path()).mkpath("inc");
        const QByteArray more = "background = #ff0011\nbloom = 0.79\nconfirm-close = false\nconfig-file = deeper.conf\n";
        file("inc/deeper.conf", "noise = 0.4\n");
        file("inc/more.conf", more);
        Config c(file("inc/config", "look = amber\nconfig-file = more.conf\n"));
        QSignalSpy told(&c, &Config::said);
        c.applyLook("plain");
        QCOMPARE(told.size(), 1);
        const QString said = told.takeFirst()[0].toString();
        QVERIFY2(said.startsWith("more.conf still sets ") && said.contains("background") && said.contains("bloom") && said.contains("noise") && !said.contains("confirm"), qPrintable(said));
        QCOMPARE(c.background(), QColor("#ff0011"));
        c.unset("bloom");
        QCOMPARE(told.size(), 1);
        QCOMPARE(told.takeFirst()[0].toString(), QString("more.conf still sets bloom"));
        c.unset("confirm-quit"); // nobody says anything about it
        c.set("bloom", 0.1); // ours goes behind it
        c.flush();
        c.unset("bloom");
        QCOMPARE(told.size(), 1);
        QCOMPARE(read(), more);
        file("inc/plain", "look = amber\nbackground = #ff0011\n");
        Config own(m_dir.filePath("inc/plain"));
        QSignalSpy quiet(&own, &Config::said);
        own.applyLook("plain");
        own.unset("bloom");
        QCOMPARE(quiet.size(), 0);
    }
    void looksAreNotLost()
    {
        QTemporaryDir d;
        const auto read = [&](const QString &name) { QFile f(d.filePath("looks/" + name + ".look")); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        const auto have = [&] { return QDir(d.filePath("looks")).entryList({"*.look"}, QDir::Files, QDir::Name).join(' '); };
        {
            Config c(d.filePath("config"));
            // Saved again and again: every option once
            for (int i = 0; i < 6; ++i) {
                c.set("background", i % 2 ? "#ff2299" : "#112233");
                c.setPalette(1, QColor(i % 2 ? "#010101" : "#020202"));
                if (!i) c.setPalette(2, QColor("#030303"));
                QCOMPARE(c.saveLook("New theme"), QString("new-theme"));
                QCOMPARE(read("new-theme").count("background = #"), 1);
                QCOMPARE(read("new-theme").count("palette = 1="), 1);
                QCOMPARE(read("new-theme").count("palette = 2="), 1);
            }
            c.reload();
            QCOMPARE(c.background(), QColor("#ff2299"));
            QCOMPARE(c.color("1"), QColor("#010101"));
            QCOMPARE(c.color("2"), QColor("#030303"));
            // One that would get the file of another
            QCOMPARE(c.saveLook("Work Desk"), QString("work-desk"));
            const QByteArray was = read("work-desk");
            const QUrl other = QUrl::fromLocalFile(file("different.look", "title = Work-Desk\nbackground = #eabbcc\n"));
            const QString got = c.importLook(other);
            QVERIFY(!got.isEmpty() && got != "work-desk");
            QCOMPARE(read("work-desk"), was);
            QCOMPARE(c.value("look").toString(), got);
            QCOMPARE(c.background(), QColor("#eabbcc"));
            const QString all = have();
            QCOMPARE(c.importLook(other), got); // the same once more is still the same
            QCOMPARE(have(), all);
            const QString third = c.saveLook("work: desk");
            QVERIFY(third != got && third != "work-desk");
            QCOMPARE(read("work-desk"), was);
            // The same name for something else
            const QString fourth = c.importLook(QUrl::fromLocalFile(file("again.look", "title = Work Desk\nbackground = #000001\n")));
            QVERIFY(fourth != "work-desk" && !fourth.isEmpty());
            QCOMPARE(read("work-desk"), was);
            QVERIFY(c.hasLook("Work Desk") && !c.hasLook("Work"));
            c.set("background", "#445566");
            QCOMPARE(c.saveLook("Work Desk"), QString("work-desk")); // who says the name means this one
            QVERIFY(read("work-desk").contains("#445566"));
            const QString l(70, 'a');
            QVERIFY(c.saveLook(l + "1") != c.saveLook(l + "2"));
        }
        m_cfg = std::make_unique<Config>(m_dir.filePath("config"));
    }
    void paletteLinesHoweverWritten()
    {
        for (const char *line : {"palette = 1=#ff0000", "palette = \"1=#ff0000\"", "palette = 1 = #ff0000", "palette = \" 1 =#ff0000\"", "palette = 1=#00ff00\npalette = \"1=#ff0000\""}) {
            const QString p = file("cfg6", QByteArray("look = plain\npalette = 10=#101010\n") + line + '\n');
            {
                Config c(p);
                QCOMPARE(c.color("1"), QColor("#ff0000"));
                QVERIFY(c.isSet("palette#1"));
                c.unset("palette#1");
                c.reload();
                QVERIFY2(!c.isSet("palette#1"), line);
                QCOMPARE(c.color("1"), QColor("#e06c75"));
                QCOMPARE(c.color("10"), QColor("#101010"));
            }
            file("cfg6", QByteArray("look = plain\npalette = 10=#101010\n") + line + '\n');
            {
                Config c(p);
                c.setPalette(1, QColor("#0000ff"));
                QCOMPARE(c.color("1"), QColor("#0000ff"));
                c.reload();
                c.reload();
                QCOMPARE(c.color("1"), QColor("#0000ff"));
                QCOMPARE(c.color("10"), QColor("#101010"));
                c.flush();
            }
            QFile f(p);
            QVERIFY(f.open(QIODevice::ReadOnly) && !f.readAll().contains("ff0000"));
        }
        m_cfg = std::make_unique<Config>(m_dir.filePath("config"));
    }
    // A color picked by hand is shown as it is, whatever the look does to the rest.
    void pickedColorsAreExact()
    {
        QTemporaryDir d;
        const QString p = d.filePath("config");
        { QFile f(p); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("look = ibm-3278\n"); }
        {
            Config c(p);
            const QColor want("#d040a0"), before = c.background();
            QVERIFY(!c.isSet("background") && !c.colorOption("background").isValid());
            c.set("background", "#d040a0");
            c.set("foreground", QColor("#102030"));
            c.set("palette", "3=#d040a0");
            c.set("accent-color", "#d040a0");
            QCOMPARE(c.background(), want);
            QCOMPARE(c.foreground(), QColor("#102030"));
            QCOMPARE(c.accent(), want);
            QVERIFY(c.literal(3) && !c.literal(4) && c.isSet("palette#3") && !c.isSet("palette#4"));
            QCOMPARE(c.colorOption("background"), want);
            QCOMPARE(c.saveLook("Mine"), QString("mine")); // the look takes them along
            QVERIFY(!c.isSet("background"));
            QCOMPARE(c.background(), want);
            QCOMPARE(c.accent(), want);
            QVERIFY(c.literal(3));
            c.applyLook("ibm-3278"); // and another one is not stained by them
            QCOMPARE(c.background(), before);
            QVERIFY(!c.literal(3));
            c.applyLook("mine");
            QCOMPARE(c.background(), want);
            c.set("background", "#111111");
            c.unset("background");
            QCOMPARE(c.background(), want);
            QVERIFY2(c.errors().isEmpty(), qPrintable(c.errors().join('\n')));
        }
        m_cfg = std::make_unique<Config>(m_dir.filePath("config"));
    }
    void paletteEntries()
    {
        const QString p = file("cfg5", "look = boring\npalette = 1=#111111\npalette = 12=#121212\n");
        {
            Config c(p);
            c.setPalette(1, QColor("#aa0000"));
            QCOMPARE(c.color("1"), QColor("#aa0000"));
            c.reload();
            QCOMPARE(c.color("1"), QColor("#aa0000"));
            QCOMPARE(c.color("12"), QColor("#121212"));
            c.flush();
        }
        QFile f(p);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("look = boring\npalette = 1=#aa0000\npalette = 12=#121212\n"));
        m_cfg = std::make_unique<Config>(m_dir.filePath("config"));
    }
    void importsCrtProfiles()
    {
        QTemporaryDir d;
        const QString json = file("My Tube.json", "{\"fontColor\":\"#ff00aa\",\"backgroundColor\":\"#001100\",\"bloom\":0.4,\"chromaColor\":0.25,\"glowingLine\":0.3,\"staticNoise\":0.2,\"rasterization\":1,\"screenCurvature\":0.9}");
        {
            Config c(d.filePath("config"));
            QCOMPARE(c.importLook(QUrl::fromLocalFile(json)), QString("my-tube"));
            QCOMPARE(c.color("text"), QColor("#ff00aa"));
            QCOMPARE(c.value("phosphor").toDouble(), 0.75);
            QCOMPARE(c.value("scanlines").toDouble(), 1.0);
            QCOMPARE(c.value("glow-line").toDouble(), 0.3);
            QCOMPARE(c.importLook(QUrl::fromLocalFile(file("junk.json", "hello"))), QString());
        }
        m_cfg = std::make_unique<Config>(m_dir.filePath("config"));
    }
    void copiesCrtSettings()
    {
#ifdef Q_OS_MACOS
        QSKIP("the location is fixed on macOS");
#endif
        QTemporaryDir d;
        const QByteArray old = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", d.path().toUtf8());
        const QString dir = d.path() + "/cool-retro-term/cool-retro-term/QML/OfflineStorage/Databases";
        QDir().mkpath(dir);
        {
            Config c(d.filePath("config"));
            bool ok = true;
            c.importCrt(&ok);
            QVERIFY(!ok);
            {
                auto db = QSqlDatabase::addDatabase("QSQLITE", "make");
                db.setDatabaseName(dir + "/a55f2c6526126b3c7148ad10f51eef95.sqlite");
                QVERIFY(db.open());
                QSqlQuery q(db);
                QVERIFY(q.exec("CREATE TABLE settings(setting TEXT UNIQUE, value TEXT)"));
                c.importCrt(&ok); // open, but nothing saved yet
                QVERIFY(!ok);
                QVERIFY(q.exec("INSERT INTO settings VALUES('_CURRENT_SETTINGS', '{\"fontScaling\":1}')"));
                QVERIFY(q.exec("INSERT INTO settings VALUES('_CURRENT_PROFILE', '{\"fontColor\":\"#ff8100\",\"backgroundColor\":\"#000000\","
                               "\"fontName\":\"TERMINESS_SCALED\",\"fontSource\":0,\"rasterization\":0,\"bloom\":0.42,\"chromaColor\":0.2,"
                               "\"lineSpacing\":0.1,\"fontWidth\":1,\"margin\":0.3,\"screenRadius\":0.1}')"));
                q.finish();
                db.close();
            }
            QSqlDatabase::removeDatabase("make");
            const QString said = c.importCrt(&ok);
            QVERIFY2(ok, qPrintable(said));
            QCOMPARE(c.value("look").toString(), QString("my-crt"));
            QCOMPARE(c.value("bloom").toDouble(), 0.42);
            QCOMPARE(c.value("scanlines").toDouble(), 0.0);
            QCOMPARE(c.value("font-pixels").toInt(), 12);
            QCOMPARE(c.value("soft-text").toBool(), true);
            QCOMPARE(c.value("bold-is-bright").toBool(), true);
            QCOMPARE(c.value("font-size").toDouble(), 18.0); // 12 px, twice as large
            QVERIFY(c.errors().isEmpty());
            // Once more is the same look. One of the user's with that name stays what it is
            const auto looks = [&] { return QDir(d.filePath("looks")).entryList(QDir::Files).join(' '); };
            c.importCrt(&ok);
            QVERIFY(ok);
            QCOMPARE(looks(), QString("my-crt.look"));
            const QByteArray mine = "title = My-CRT\nbackground = #123456\nbloom = 0.17\n# original\n";
            { QFile f(d.filePath("looks/my-crt.look")); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(mine); }
            for (int i = 0; i < 2; ++i) {
                QVERIFY2(c.importCrt(&ok).contains("My CRT 2") && ok, qPrintable(looks()));
                QCOMPARE(looks(), QString("my-crt-2.look my-crt.look"));
                QCOMPARE(c.value("look").toString(), QString("my-crt-2"));
                QCOMPARE(c.value("bloom").toDouble(), 0.42);
            }
            QCOMPARE(textOf(d.filePath("looks/my-crt.look")), mine);
            // It does not say that it worked when it did not
            const QByteArray start = "look = plain\nfont-size = 12\n";
            { QFile f(d.filePath("config")); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(start); }
            c.reload();
            if (getuid() != 0) {
                QFile::setPermissions(d.filePath("config"), QFile::ReadOwner);
                QVERIFY2(c.importCrt(&ok).contains("Not saved") && !ok, "read-only");
                QFile::setPermissions(d.filePath("config"), QFile::ReadOwner | QFile::WriteOwner);
                QCOMPARE(textOf(d.filePath("config")), start);
            }
        }
        old.isNull() ? qunsetenv("XDG_DATA_HOME") : qputenv("XDG_DATA_HOME", old);
        m_cfg = std::make_unique<Config>(m_dir.filePath("config"));
    }
    void everyLookHasColors()
    {
        for (const QVariant &l : m_cfg->looks()) QCOMPARE(m_cfg->themeSwatch(l.toMap()["name"].toString()).size(), 8);
    }
    void itermColors()
    {
        const QString p = file("x.itermcolors",
            "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict><key>Ansi 1 Color</key><dict><key>Red Component</key><real>1</real>"
            "<key>Green Component</key><real>0.5</real><key>Blue Component</key><real>0</real></dict><key>Background Color</key><dict>"
            "<key>Red Component</key><real>0</real><key>Green Component</key><real>0</real><key>Blue Component</key><real>1</real></dict></dict></plist>");
        const QVariantList s = m_cfg->themeSwatch(p);
        QCOMPARE(s.value(0).value<QColor>().rgb(), qRgb(0, 0, 255));
        QCOMPARE(s.value(2).value<QColor>().rgb(), qRgb(255, 128, 0));
    }
};

QTEST_MAIN(TestTerminal)
#include "test_terminal.moc"
