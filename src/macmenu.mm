// axeTerm - the menus at the top of a Mac's screen. GPL-3.0-or-later.
#include "macmenu.h"
#include "config.h"
#include <QGuiApplication>
#include <QJSValue>
#include <QKeySequence>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QTimer>
#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <objc/runtime.h>

static constexpr NSInteger kOurs = 7717; // the other entries are the system's: dictation, emoji, where windows go, the list of them

@interface AxeTermMenus : NSObject <NSMenuDelegate, NSMenuItemValidation>
@property (nonatomic, assign) MacMenu *owner;
@property (nonatomic, strong) NSMenu *bar;
@end

@implementation AxeTermMenus
- (void)chosen:(NSMenuItem *)item
{
    NSString *action = [item.representedObject objectForKey:@"action"];
    // A dialog of the system is in front, to open a file for one: then these are meant for it.
    static NSDictionary *const theirs = @{@"copy": @"copy:", @"paste": @"paste:", @"select_all": @"selectAll:", @"edit:cut": @"cut:", @"edit:undo": @"undo:", @"edit:redo": @"redo:"};
    NSWindow *front = NSApp.keyWindow;
    if (NSString *way = theirs[action]; way && front && ![front.contentView isKindOfClass:NSClassFromString(@"QNSView")]) {
        [NSApp sendAction:NSSelectorFromString(way) to:nil from:item];
        return;
    }
    if (self.owner && action.length) self.owner->run(QString::fromNSString(action));
}
- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    return ![item.representedObject isKindOfClass:NSDictionary.class] || [[item.representedObject objectForKey:@"can"] boolValue];
}
- (void)menuNeedsUpdate:(NSMenu *)menu
{
    const NSInteger at = [self.bar indexOfItemWithSubmenu:menu];
    if (self.owner && at >= 0) self.owner->update(int(at));
}
// The services of other programs: look up, translate, make a note of it. Those that give back a text type it, as with iTerm2.
- (BOOL)writeSelectionToPasteboard:(NSPasteboard *)board types:(NSArray<NSPasteboardType> *)types
{
    const QString s = self.owner ? self.owner->selected() : QString();
    if (s.isEmpty()) return NO;
    [board clearContents];
    return [board setString:s.toNSString() forType:NSPasteboardTypeString];
}
- (BOOL)readSelectionFromPasteboard:(NSPasteboard *)board
{
    NSString *s = [board stringForType:NSPasteboardTypeString];
    if (!s.length || !self.owner) return NO;
    self.owner->insert(QString::fromNSString(s));
    return YES;
}
- (void)reopen:(NSAppleEventDescriptor *)event withReply:(NSAppleEventDescriptor *)reply { if (self.owner) self.owner->reopen(); }
// Without this all menus would be made anew for every key with cmd. What is in them already is looked through all the same.
- (BOOL)menuHasKeyEquivalent:(NSMenu *)menu forEvent:(NSEvent *)event target:(id *)target action:(SEL *)action { return NO; }
@end

// "Ctrl" is the command key in what Qt writes on a Mac, and "Meta" is control.
static NSString *keyOf(const QString &text, NSEventModifierFlags *flags)
{
    *flags = 0;
    const QKeySequence s = QKeySequence::fromString(text, QKeySequence::PortableText);
    if (s.isEmpty()) return @"";
    const auto m = s[0].keyboardModifiers();
    if (m & Qt::ControlModifier) *flags |= NSEventModifierFlagCommand;
    if (m & Qt::MetaModifier) *flags |= NSEventModifierFlagControl;
    if (m & Qt::AltModifier) *flags |= NSEventModifierFlagOption;
    if (m & Qt::ShiftModifier) *flags |= NSEventModifierFlagShift;
    const int key = s[0].key();
    unichar c = 0;
    switch (key) {
    case Qt::Key_Left: c = NSLeftArrowFunctionKey; break;
    case Qt::Key_Right: c = NSRightArrowFunctionKey; break;
    case Qt::Key_Up: c = NSUpArrowFunctionKey; break;
    case Qt::Key_Down: c = NSDownArrowFunctionKey; break;
    case Qt::Key_Home: c = NSHomeFunctionKey; break;
    case Qt::Key_End: c = NSEndFunctionKey; break;
    case Qt::Key_PageUp: c = NSPageUpFunctionKey; break;
    case Qt::Key_PageDown: c = NSPageDownFunctionKey; break;
    case Qt::Key_Delete: c = NSDeleteFunctionKey; break;
    case Qt::Key_Backspace: c = NSBackspaceCharacter; break;
    case Qt::Key_Return: case Qt::Key_Enter: c = NSCarriageReturnCharacter; break;
    case Qt::Key_Tab: c = NSTabCharacter; break;
    case Qt::Key_Escape: c = 0x1b; break;
    default:
        if (key >= Qt::Key_F1 && key <= Qt::Key_F35) c = unichar(NSF1FunctionKey + key - Qt::Key_F1);
        else if (key >= 0x20 && key < 0x10000) c = QChar(key).toLower().unicode();
    }
    if (!c) { *flags = 0; return @""; }
    if (c == '/' && (*flags & NSEventModifierFlagShift)) { c = '?'; *flags &= ~NSEventModifierFlagShift; } // as every Mac writes the key for help
    return [NSString stringWithCharacters:&c length:1];
}

enum Kind { Line, Entry, Menu };
static Kind kindOf(const QVariantMap &e) { return e.isEmpty() ? Line : e.contains("items") ? Menu : Entry; }
static Kind kindOf(NSMenuItem *i) { return i.separatorItem ? Line : i.hasSubmenu ? Menu : Entry; }

// macOS keeps the first menu for services that it is given, and Qt has given it one already: that one moves over to us.
static void services(NSMenuItem *i)
{
    NSMenu *theirs = NSApp.servicesMenu;
    if (!theirs) { NSApp.servicesMenu = i.submenu; return; }
    if (i.submenu == theirs) return;
    if (const NSInteger at = theirs.supermenu ? [theirs.supermenu indexOfItemWithSubmenu:theirs] : -1; at >= 0) [theirs.supermenu itemAtIndex:at].submenu = nil;
    i.submenu = theirs;
}

static void fill(NSMenu *menu, const QVariantList &wanted, AxeTermMenus *target)
{
    NSMutableArray<NSMenuItem *> *have = [NSMutableArray array];
    for (NSMenuItem *i in menu.itemArray) if (i.tag == kOurs) [have addObject:i];
    bool same = have.count == NSUInteger(wanted.size());
    for (qsizetype n = 0; same && n < wanted.size(); ++n) same = kindOf(have[NSUInteger(n)]) == kindOf(wanted[n].toMap());
    if (!same) { // or else they stay, and only say something new
        for (NSMenuItem *i in have) [menu removeItem:i];
        [have removeAllObjects];
        for (qsizetype n = 0; n < wanted.size(); ++n) {
            const Kind kind = kindOf(wanted[n].toMap());
            NSMenuItem *i = kind == Line ? [NSMenuItem separatorItem] : [[NSMenuItem alloc] initWithTitle:@"" action:nil keyEquivalent:@""];
            if (kind == Menu) i.submenu = [[NSMenu alloc] initWithTitle:@""];
            i.tag = kOurs;
            [menu insertItem:i atIndex:NSInteger(n)];
            [have addObject:i];
        }
    }
    for (qsizetype n = 0; n < wanted.size(); ++n) {
        const QVariantMap e = wanted[n].toMap();
        NSMenuItem *const i = have[NSUInteger(n)];
        if (kindOf(e) == Line) continue;
        NSString *title = e["title"].toString().toNSString();
        if (![i.title isEqualToString:title]) i.title = title;
        if (kindOf(e) == Menu) {
            i.submenu.title = title;
            if (e["tag"].toString() == "services") services(i);
            else fill(i.submenu, e["items"].toList(), target);
            continue;
        }
        const QString native = e["native"].toString();
        i.target = native.isEmpty() ? target : nil;
        i.action = native.isEmpty() ? @selector(chosen:) : NSSelectorFromString(native.toNSString());
        i.representedObject = @{@"action": e["action"].toString().toNSString(), @"can": @(e["can"].toBool())};
        i.state = e["on"].toBool() ? NSControlStateValueOn : NSControlStateValueOff;
        NSEventModifierFlags flags = 0;
        NSString *key = keyOf(e["key"].toString(), &flags);
        const bool alternate = e["alt"].toBool();
        if (alternate && !key.length) flags = NSEventModifierFlagOption;
        if (![i.keyEquivalent isEqualToString:key]) i.keyEquivalent = key;
        if (i.keyEquivalentModifierMask != flags) i.keyEquivalentModifierMask = flags;
        if (i.alternate != alternate) i.alternate = alternate;
    }
}

// macOS asks one after the other who has text for a service, or would take some, and the app itself last. Whoever answered before still does.
static __weak AxeTermMenus *g_forServices;
static IMP g_askedBefore;
static id forServices(id app, SEL which, NSPasteboardType gives, NSPasteboardType takes)
{
    if (g_askedBefore) if (id other = reinterpret_cast<id (*)(id, SEL, NSPasteboardType, NSPasteboardType)>(g_askedBefore)(app, which, gives, takes)) return other;
    const auto text = [](NSPasteboardType t) { return [t isEqualToString:NSPasteboardTypeString] || [t isEqualToString:@"public.utf8-plain-text"]; };
    AxeTermMenus *us = g_forServices;
    if (!us.owner || (!gives && !takes) || (gives && !text(gives)) || (takes && !text(takes))) return nil;
    return gives && us.owner->selected().isEmpty() ? nil : us;
}

static void answerForServices(AxeTermMenus *target)
{
    g_forServices = target;
    if (g_askedBefore || !NSApp) return;
    const SEL which = @selector(validRequestorForSendType:returnType:);
    const Class app = object_getClass(NSApp);
    const Method there = class_getInstanceMethod(app, which);
    g_askedBefore = method_getImplementation(there);
    if (!class_addMethod(app, which, IMP(forServices), method_getTypeEncoding(there))) method_setImplementation(there, IMP(forServices)); // Qt has a class of its own for the app, usually
}

QVariantList MacMenu::tree(int menu)
{
    QVariant all;
    if (!m_menus || !QMetaObject::invokeMethod(m_menus, "tree", Q_RETURN_ARG(QVariant, all), Q_ARG(QVariant, menu))) return {};
    if (all.userType() == qMetaTypeId<QJSValue>()) all = all.value<QJSValue>().toVariant();
    return menu < 0 ? all.toList() : QVariantList{all};
}

MacMenu::MacMenu(QQmlEngine *engine, QObject *parent) : QObject(parent)
{
    QQmlComponent c(engine, QUrl("qrc:/axeterm/ui/MacMenu.qml"));
    m_menus = c.create();
    if (!m_menus) { qWarning("%s", qPrintable(c.errorString())); return; }
    m_menus->setParent(this);
    @autoreleasepool {
        AxeTermMenus *target = [AxeTermMenus new];
        m_target = (__bridge_retained void *)target;
        target.owner = this;
        target.bar = [[NSMenu alloc] initWithTitle:@"Main Menu"];
        const QVariantList all = tree(-1);
        for (const QVariant &v : all) {
            const QVariantMap m = v.toMap();
            NSMenuItem *i = [[NSMenuItem alloc] initWithTitle:m["title"].toString().toNSString() action:nil keyEquivalent:@""];
            i.submenu = [[NSMenu alloc] initWithTitle:i.title];
            i.submenu.delegate = target;
            [target.bar addItem:i];
            fill(i.submenu, m["items"].toList(), target);
        }
        NSApp.mainMenu = target.bar;
        for (qsizetype n = 0; n < all.size(); ++n) {
            NSMenu *menu = [target.bar itemAtIndex:NSInteger(n)].submenu;
            const QString tag = all[n].toMap()["tag"].toString();
            if (tag == "help") NSApp.helpMenu = menu;
            if (tag != "windows") continue;
            NSApp.windowsMenu = menu; // macOS lists the windows there from now on, and adds where they can go
            for (NSWindow *w in NSApp.windows)
                if (w.visible && w.canBecomeMainWindow && !w.excludedFromWindowsMenu) [NSApp addWindowsItem:w title:w.title filename:NO];
        }
    }
    answerForServices((__bridge AxeTermMenus *)m_target);
    [NSApp registerServicesMenuSendTypes:@[NSPasteboardTypeString] returnTypes:@[NSPasteboardTypeString]];
    // A click on the icon in the Dock. Qt only says that it is active, which it may have been before.
    [NSAppleEventManager.sharedAppleEventManager setEventHandler:(__bridge AxeTermMenus *)m_target andSelector:@selector(reopen:withReply:) forEventClass:kCoreEventClass andEventID:kAEReopenApplication];
    connect(Config::instance(), &Config::changed, this, [this] { update(); secure(); });
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, &MacMenu::secure);
    secure();
}

MacMenu::~MacMenu()
{
    if (m_secure) DisableSecureEventInput();
    if (!m_target) return;
    [NSAppleEventManager.sharedAppleEventManager removeEventHandlerForEventClass:kCoreEventClass andEventID:kAEReopenApplication];
    AxeTermMenus *target = (__bridge_transfer AxeTermMenus *)m_target;
    target.owner = nullptr;
}

void MacMenu::update(int menu)
{
    if (!m_target) return;
    @autoreleasepool {
        AxeTermMenus *target = (__bridge AxeTermMenus *)m_target;
        const QVariantList l = tree(menu);
        for (qsizetype n = 0; n < l.size(); ++n)
            fill([target.bar itemAtIndex:menu < 0 ? NSInteger(n) : menu].submenu, l[n].toMap()["items"].toList(), target);
    }
}

// Who opens programs without a window, and scripts. There is no other list of terminals on a Mac, and iTerm2 goes by this one as well.
static CFStringRef const kProgram = CFSTR("public.unix-executable");
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations" // what came after it asks for every kind of file by itself
bool MacMenu::isDefaultTerminal()
{
    NSString *now = CFBridgingRelease(LSCopyDefaultRoleHandlerForContentType(kProgram, kLSRolesShell)), *us = NSBundle.mainBundle.bundleIdentifier;
    return now && us && [now caseInsensitiveCompare:us] == NSOrderedSame;
}

bool MacMenu::makeDefaultTerminal(bool ours)
{
    NSString *who = ours ? NSBundle.mainBundle.bundleIdentifier : @"com.apple.Terminal";
    return who && LSSetDefaultRoleHandlerForContentType(kProgram, kLSRolesShell, (__bridge CFStringRef)who) == noErr;
}
#pragma clang diagnostic pop

void MacMenu::run(const QString &action)
{
    const auto go = [menus = QPointer<QObject>(m_menus), action] { if (menus) QMetaObject::invokeMethod(menus, "run", Q_ARG(QVariant, action)); };
    if (NSApp.currentEvent.type == NSEventTypeKeyDown) go(); // before what is typed next
    else QTimer::singleShot(0, this, go);                    // once the menu is gone
}

QString MacMenu::selected()
{
    QVariant s;
    return m_menus && QMetaObject::invokeMethod(m_menus, "selected", Q_RETURN_ARG(QVariant, s)) ? s.toString() : QString();
}

void MacMenu::insert(const QString &text) { if (m_menus) QMetaObject::invokeMethod(m_menus, "insert", Q_ARG(QVariant, text)); }
void MacMenu::reopen() { if (m_menus) QMetaObject::invokeMethod(m_menus, "reopen"); }

void MacMenu::secure()
{
    const bool on = Config::instance()->value("secure-keyboard-entry").toBool() && QGuiApplication::applicationState() == Qt::ApplicationActive;
    if (on == m_secure) return;
    m_secure = on;
    if (on) EnableSecureEventInput(); else DisableSecureEventInput();
}
