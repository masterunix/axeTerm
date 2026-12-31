// axeTerm - the menus of a Mac, as the system has them. GPL-3.0-or-later.
// This one needs the real desktop, but nothing shows on it: no window is visible, and the program may not come forward.
#include "alone.h"
#include "app.h"
#include "config.h"
#include "macmenu.h"
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QtTest>
#import <AppKit/AppKit.h>

class TestMacMenu : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    std::unique_ptr<QQmlEngine> m_engine;
    std::unique_ptr<Config> m_cfg;
    std::unique_ptr<App> m_app;
    QQuickWindow *m_win = nullptr;

    QVariant js(const QString &e) { QQmlExpression x(qmlContext(m_win), m_win, e); const QVariant v = x.evaluate(); if (x.hasError()) qWarning().noquote() << x.error().toString(); return v; }
    int tabs() { return js("tabModel.count").toInt(); }
    static NSMenu *menu(NSString *title) { return [NSApp.mainMenu itemWithTitle:title].submenu; }
    static NSMenuItem *entry(const QString &path)
    {
        NSMenu *in = NSApp.mainMenu;
        NSMenuItem *i = nil;
        for (const QString &p : path.split(" > ")) { i = nil; for (NSMenuItem *x in in.itemArray) if ([x.title isEqualToString:p.toNSString()]) { i = x; break; } if (!i) return nil; in = i.submenu; }
        return i;
    }
    // As the keyboard would: true if a menu took it
    static constexpr CGEventFlags kCmd = kCGEventFlagMaskCommand, kShift = kCGEventFlagMaskShift, kAlt = kCGEventFlagMaskAlternate, kCtrl = kCGEventFlagMaskControl;
    enum Code : CGKeyCode { D = 2, X = 7, W = 13, T = 17, J = 38, Right = 30 };
    static bool press(Code code, CGEventFlags flags)
    {
        const CGEventSourceRef source = CGEventSourceCreate(kCGEventSourceStatePrivate);
        const CGEventRef event = CGEventCreateKeyboardEvent(source, code, true);
        CGEventSetFlags(event, flags);
        const bool took = [NSApp.mainMenu performKeyEquivalent:[NSEvent eventWithCGEvent:event]]; // it goes nowhere else
        CFRelease(event);
        CFRelease(source);
        QTest::qWait(30);
        return took;
    }
    static void open(NSMenu *m) { [m.delegate menuNeedsUpdate:m]; } // what macOS does before it shows one

private slots:
    void initTestCase()
    {
        QCOMPARE(QGuiApplication::platformName(), QString("cocoa"));
        qputenv("HOME", m_dir.path().toUtf8());
        qputenv("SHELL", "/bin/sh");
        qputenv("AXETERM_SOCKET", (m_dir.path() + "/s").toUtf8());
        qputenv("XDG_STATE_HOME", m_dir.path().toUtf8());
        QQuickStyle::setStyle("Basic");
        QGuiApplication::setQuitOnLastWindowClosed(false);
        QFile f(m_dir.filePath("config"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("look = plain\ncommand = cat\nconfirm-close = false\nundo-timeout = 0\nsnippet = Hello=echo hello\n");
        f.close();
        m_engine = std::make_unique<QQmlEngine>();
        m_cfg = std::make_unique<Config>(f.fileName());
        m_app = std::make_unique<App>(m_engine.get(), m_cfg.get());
        m_app->firstWindow = {{"visible", false}};
        m_app->newWindow();
        m_win = qobject_cast<QQuickWindow *>(m_app->windows().value(0).value<QObject *>());
        QVERIFY(m_win && !m_win->isVisible());
        QTRY_VERIFY(menu(@"Shell"));
    }
    void theSystemHasThem()
    {
        NSMutableArray *titles = [NSMutableArray array];
        for (NSMenuItem *i in NSApp.mainMenu.itemArray) [titles addObject:i.title];
        QCOMPARE(QString::fromNSString([titles componentsJoinedByString:@" "]), QString("axeTerm Shell Edit View Session Scripts Profiles Window Help"));
        QVERIFY(NSApp.windowsMenu == menu(@"Window"));
        QVERIFY(NSApp.helpMenu == menu(@"Help"));
        open(menu(@"axeTerm"));
        QVERIFY(NSApp.servicesMenu == entry("axeTerm > Services").submenu);
        QCOMPARE(QString::fromNSString(entry("Help > axeTerm Help").keyEquivalent), QString("?"));
        QVERIFY(entry("Window > Split Pane > Select Split Pane > Select Pane Above"));
        QVERIFY(entry("Edit > Snippets > Hello"));
        NSMenuItem *beside = entry("Shell > New Tab Next to Current Tab"); // in the place of "New Tab" while Option is held
        QVERIFY(beside.alternate && [beside.keyEquivalent isEqualToString:@"t"] && beside.keyEquivalentModifierMask == (NSEventModifierFlagCommand | NSEventModifierFlagOption));
        QVERIFY([beside.menu itemAtIndex:[beside.menu indexOfItem:beside] - 1] == entry("Shell > New Tab"));
        int all = 0, keys = 0;
        const std::function<void(NSMenu *)> count = [&](NSMenu *m) { for (NSMenuItem *i in m.itemArray) { if (i.separatorItem) continue; ++all; if (i.keyEquivalent.length) ++keys; if (i.hasSubmenu) count(i.submenu); } };
        count(NSApp.mainMenu);
        qInfo("%d entries, %d with a key", all, keys);
        QVERIFY(all > 300 && keys > 110);
    }
    void keysOpenAndClose()
    {
        QCOMPARE(tabs(), 1);
        QVERIFY(press(T, kCmd));
        QCOMPARE(tabs(), 2); // once, not twice
        QVERIFY(press(D, kCmd));
        QCOMPARE(js("page.panes.length").toInt(), 2);
        QVERIFY(press(D, kCmd | kShift));
        QCOMPARE(js("page.panes.length").toInt(), 3);
        QVERIFY(press(W, kCmd | kAlt)); // all panes of the tab
        QCOMPARE(tabs(), 1);
        QVERIFY(press(T, kCmd));
        QVERIFY(press(Right, kCmd | kShift)); // the key with ] on it: to the next tab, which is the first
        QCOMPARE(js("current").toInt(), 0);
        QVERIFY(press(T, kCmd | kAlt)); // beside it, not at the end
        QCOMPARE(js("current").toInt(), 1);
        QCOMPARE(tabs(), 3);
        while (tabs() > 1) { QVERIFY(press(W, kCmd)); }
        QVERIFY(!press(J, kCmd | kCtrl | kAlt)); // not ours: programs get it
    }
    void entriesTellHowThingsAre()
    {
        NSMenu *view = menu(@"View");
        open(view);
        QCOMPARE(int(entry("View > Show Cursor Guide").state), int(NSControlStateValueOff));
        [entry("View > Show Cursor Guide").target performSelector:@selector(chosen:) withObject:entry("View > Show Cursor Guide")];
        QTRY_VERIFY(m_cfg->value("cursor-guide").toBool());
        open(view);
        QCOMPARE(int(entry("View > Show Cursor Guide").state), int(NSControlStateValueOn));
        m_cfg->unset("cursor-guide");
        NSMenu *edit = menu(@"Edit");
        open(edit);
        id<NSMenuItemValidation> says = entry("Edit > Copy").target;
        QVERIFY(![says validateMenuItem:entry("Edit > Copy")]);
        QVERIFY([says validateMenuItem:entry("Edit > Paste")]);
        // The same entries stay, with what the system has put among them, however often a menu opens.
        NSMenuItem *const copy = entry("Edit > Copy");
        const NSInteger many = edit.numberOfItems;
        for (int i = 0; i < 5; ++i) open(edit);
        QVERIFY(entry("Edit > Copy") == copy && edit.numberOfItems == many);
        QStringList theirs;
        for (NSMenuItem *i in edit.itemArray) if (i.tag != 7717 && !i.separatorItem) theirs << QString::fromNSString(i.title);
        for (NSMenuItem *i in menu(@"Window").itemArray) if (i.tag != 7717 && !i.separatorItem) theirs << QString::fromNSString(i.title);
        qInfo().noquote() << "of the system:" << theirs.join(", ");
    }
    void listsAreMadeAnew()
    {
        NSMenu *window = menu(@"Window");
        open(window);
        const auto listed = [] { int n = 0; for (NSMenuItem *i in entry("Window > Tab > Select Tab").submenu.itemArray) if ([[i.representedObject objectForKey:@"action"] hasPrefix:@"goto_tab:"]) ++n; return n; };
        QCOMPARE(listed(), 1);
        press(T, kCmd);
        open(window);
        QCOMPARE(listed(), 2);
        press(W, kCmd);
        open(window);
        QCOMPARE(listed(), 1);
        // Another key in the settings, and the menu has it at once
        m_cfg->addLine("keybind", "cmd+t=unbind");
        m_cfg->addLine("keybind", "cmd+ctrl+x=new_tab");
        QTRY_COMPARE(QString::fromNSString(entry("Shell > New Tab").keyEquivalent), QString("x"));
        QVERIFY(!press(T, kCmd) && press(X, kCmd | kCtrl));
        QCOMPARE(tabs(), 2);
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 20; ++i) for (NSMenuItem *m in NSApp.mainMenu.itemArray) open(m.submenu);
        qInfo("all menus made anew: %.1f ms", double(t.nsecsElapsed()) / 20e6);
        QVERIFY(t.elapsed() < 20 * 100);
    }
    // What is selected goes to the services of other programs, and what they make of it is typed
    void servicesGetTheSelection()
    {
        const auto asked = [](NSString *gives, NSString *takes) { return [NSApp validRequestorForSendType:gives returnType:takes]; };
        QTRY_VERIFY(js("!!term").toBool());
        js("term.clearSelection()");
        QVERIFY(asked(NSPasteboardTypeString, nil) == nil); // nothing to give
        QVERIFY(asked(nil, NSPasteboardTypeString) != nil);
        js("term.printForTest(\"for a service\")");
        QTRY_VERIFY(js("term.screenText()").toString().contains("for a service"));
        js("term.selectAll()");
        id<NSServicesMenuRequestor> us = asked(NSPasteboardTypeString, nil);
        QVERIFY(us != nil);
        QVERIFY(asked(NSPasteboardTypePNG, nil) == nil);
        NSPasteboard *board = [NSPasteboard pasteboardWithUniqueName]; // not the one of whoever runs this
        QVERIFY([us writeSelectionToPasteboard:board types:@[NSPasteboardTypeString]]);
        QCOMPARE(QString::fromNSString([board stringForType:NSPasteboardTypeString]).trimmed(), QString("for a service"));
        [board clearContents];
        [board setString:@"made of it" forType:NSPasteboardTypeString];
        QVERIFY([us readSelectionFromPasteboard:board]);
        if (!QTest::qWaitFor([&] { return js("term.screenText()").toString().contains("made of it"); }, 10000)) // cat says it again
            QFAIL(qPrintable(js("JSON.stringify({ text: term.screenText(), process: term.process, readOnly: term.readOnly, windows: App.windows().length, front: App.frontWindow() === win, same: App.frontWindow().term === term, asks: dialog.open, sent: term.pasteText('by hand') })").toString()));
        [board releaseGlobally];
        js("term.clearSelection()");
    }
    // The last window is closed, axeTerm is still in the Dock, and somebody clicks there
    void aClickOnTheIcon()
    {
        QVERIFY(m_cfg->value("keep-running").toBool());
        m_app->windowClosed(m_win, false, false); // Qt does not close one that was never shown
        QCOMPARE(m_app->windows().size(), 0);
        m_app->firstWindow = {{"visible", false}}; // like everything in here
        NSAppleEventDescriptor *click = [NSAppleEventDescriptor appleEventWithEventClass:kCoreEventClass eventID:kAEReopenApplication
            targetDescriptor:NSAppleEventDescriptor.currentProcessDescriptor returnID:kAutoGenerateReturnID transactionID:kAnyTransactionID];
        QVERIFY([click sendEventWithOptions:NSAppleEventSendNoReply timeout:5 error:nil]);
        QTRY_COMPARE(m_app->windows().size(), 1);
        m_win = qobject_cast<QQuickWindow *>(m_app->windows().value(0).value<QObject *>());
        QVERIFY(m_win && !m_win->isVisible());
    }
    void cleanupTestCase()
    {
        m_win->setProperty("closing", true);
        m_win->close();
        QTest::qWait(50);
    }
};

int main(int argc, char **argv)
{
    @autoreleasepool {
        if (NSDictionary *session = CFBridgingRelease(CGSessionCopyCurrentDictionary()); !session) { puts("Nobody is logged in here, so there are no menus"); return 77; }
        qputenv("QT_QPA_PLATFORM", "cocoa"); // alone.h says offscreen
        qputenv("QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM", "1");
        qunsetenv("QSG_RHI_BACKEND");
        QGuiApplication app(argc, argv);
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        TestMacMenu t;
        return QTest::qExec(&t, argc, argv);
    }
}
#include "test_macmenu.moc"
