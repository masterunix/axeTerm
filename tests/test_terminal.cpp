// itCRT - behaviour tests against real child processes. GPL-3.0-or-later.
#include "config.h"
#include "platform.h"
#include "terminalview.h"
#include <QBuffer>
#include <QClipboard>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

class TestTerminal : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    std::unique_ptr<Config> m_cfg;
    std::unique_ptr<QQuickWindow> m_win;

    QString file(const QString &name, const QByteArray &data)
    {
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
    void cleanup() { m_win.reset(); }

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
    }
    void mouseReporting()
    {
        auto *t = record("\x1b[?1002h\x1b[?1006h");
        QTest::mouseClick(m_win.get(), Qt::LeftButton, {}, cell(t, 3.5, 2.5));
        QTRY_COMPARE(keys(), QByteArray("\x1b[<0;4;3M\x1b[<0;4;3m"));
        QVERIFY(!t->hasSelection());
        // Shift overrides the program.
        QTest::mousePress(m_win.get(), Qt::LeftButton, Qt::ShiftModifier, cell(t, 0.1, 0.5));
        QTest::mouseRelease(m_win.get(), Qt::LeftButton, Qt::ShiftModifier, cell(t, 0.1, 0.5));
        QTest::qWait(50);
        QCOMPARE(keys(), QByteArray("\x1b[<0;4;3M\x1b[<0;4;3m"));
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
            if (!QStandardPaths::findExecutable(s).isEmpty()) QTest::newRow(s) << QStandardPaths::findExecutable(s);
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
        QSignalSpy done(t, &TerminalView::commandFinished);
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
        QVERIFY(t->copyLastOutput());
        QCOMPARE(QGuiApplication::clipboard()->text().trimmed(), QString("out-one\nout-two"));
        t->sendBytes("cd /usr\r");
        QTRY_COMPARE_WITH_TIMEOUT(t->cwd(), QString("/usr"), 5000);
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
    void missingProgram()
    {
        auto *t = open("/no/such/program");
        QTRY_VERIFY(t->screenText().contains("could not start"));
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
            c.reload();
            QFile f(p);
            QVERIFY(f.open(QIODevice::ReadOnly));
            after = f.readAll();
            QCOMPARE(after, QByteArray("# my notes\nlook = ghost\n\nbloom = 0.9   \n# keep = me\nkeybind = ctrl+shift+s=split_right\nfont-size = 15.5\n"));
            c.applyLook("plasma"); // hand-tuned values are kept as comments
            QFile g(p);
            QVERIFY(g.open(QIODevice::ReadOnly));
            QVERIFY(g.readAll().contains("# bloom = 0.9"));
            QCOMPARE(c.value("bloom").toDouble(), 0.7);
            QKeyEvent k(QEvent::KeyPress, Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier);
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
    void configReportsMistakes()
    {
        Config c(file("cfg3", "look = nope\nfont-size = big\nwhat = 1\nkeybind = ctrl+blah=copy\n"));
        QCOMPARE(c.errors().size(), 4);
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
            QCOMPARE(c.value("font-size").toDouble(), 18.0); // 12 px, twice as large
            QVERIFY(c.errors().isEmpty());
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
