// itCRT - drives the real window with simulated input. GPL-3.0-or-later.
#include "app.h"
#include "config.h"
#include "terminalview.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQuickStyle>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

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
    void type(const char *s) { for (; *s; ++s) QTest::keyClick(m_win, *s); QTest::qWait(10); }
    void drag(QPoint from, QPoint to)
    {
        moveMouse(from);
        QTest::mousePress(m_win, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 8; ++i) moveMouse(from + (to - from) * i / 8);
        QTest::mouseRelease(m_win, Qt::LeftButton, {}, to);
        QTest::qWait(30);
    }

private slots:
    void initTestCase()
    {
        g_previous = qInstallMessageHandler([](QtMsgType t, const QMessageLogContext &c, const QString &m) {
            if (t != QtDebugMsg && t != QtInfoMsg && m.contains(".qml")) g_warnings << m;
            g_previous(t, c, m);
        });
        qputenv("HOME", m_dir.path().toUtf8());
        qputenv("SHELL", "/bin/sh");
        qputenv("ITCRT_SOCKET", (m_dir.path() + "/s").toUtf8());
        QQuickStyle::setStyle("Basic");
        QGuiApplication::setQuitOnLastWindowClosed(false);
        QFile f(m_dir.filePath("config"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("look = neon-cyan\nwindow-width = 1000\nwindow-height = 600\ncommand = cat\nconfirm-close = false\n");
        f.close();
        m_engine = std::make_unique<QQmlEngine>();
        m_cfg = std::make_unique<Config>(f.fileName());
        m_app = std::make_unique<App>(m_engine.get(), m_cfg.get());
    }
    void init()
    {
        g_warnings.clear();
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

    void contextMenu()
    {
        QTest::mouseClick(m_win, Qt::RightButton, {}, {400, 300});
        QCOMPARE(js("menu.open").toBool(), true);
        QTest::mouseClick(m_win, Qt::LeftButton, {}, {5, 595});
        QCOMPARE(js("menu.open").toBool(), false);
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
        act("close_pane");
        key(Qt::Key_Return);
        QTRY_COMPARE(tabs(), 1);
        set("confirm-close", false);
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
