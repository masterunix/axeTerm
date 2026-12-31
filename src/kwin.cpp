// axeTerm - where our windows are on KDE, and how to put them there again. GPL-3.0-or-later.
#include "kwin.h"
#ifndef Q_OS_MACOS
#include <QGuiApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusReply>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QTimer>

static const QString kService = "org.kde.KWin", kScripting = "/Scripting";

KWin *KWin::there()
{
    static KWin *const it = [] () -> KWin * {
        if (!QGuiApplication::platformName().startsWith("wayland")) return nullptr; // a test that draws nowhere has no business there
        if (!qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':').contains("KDE") || !qEnvironmentVariableIsSet("WAYLAND_DISPLAY")) return nullptr;
        const QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected() || !bus.interface()->isServiceRegistered(kService)) return nullptr;
        return new KWin;
    }();
    return it;
}

// What it says about a window, as JSON
static const QString kLook = R"(
function look(w) {
    const g = w.frameGeometry;
    return { id: String(w.internalId), at: [Math.round(g.x), Math.round(g.y)], size: [Math.round(g.width), Math.round(g.height)], output: w.output ? w.output.name : "", desktops: w.onAllDesktops ? [] : w.desktops.map(d => d.id),
             name: workspace.desktops.length > 1 && !w.onAllDesktops && w.desktops.length ? w.desktops[0].name : "", max: w.maximizeMode === 3, full: w.fullScreen, above: w.keepAbove };
}
)";

KWin::KWin() : QObject(QCoreApplication::instance())
{
    const QDBusConnection bus = QDBusConnection::sessionBus();
    QDBusConnection(bus).registerObject("/windows", this, QDBusConnection::ExportScriptableSlots);
    run(kLook + QString(R"(
const ours = w => w.pid === %1 && w.normalWindow;
const later = new QTimer(); // moving a window with the mouse says so a hundred times
later.interval = 200; later.singleShot = true;
function tell() {
    const front = workspace.activeWindow ? String(workspace.activeWindow.internalId) : "";
    callDBus("%2", "/windows", "io.github.masterunix.axeterm.Windows", "told", JSON.stringify({ front: front, windows: workspace.windowList().filter(ours).map(look) }));
}
later.timeout.connect(tell);
function follow(w) {
    if (!ours(w)) return;
    for (const s of [w.frameGeometryChanged, w.maximizedChanged, w.fullScreenChanged, w.desktopsChanged, w.outputChanged, w.keepAboveChanged]) s.connect(() => later.start());
}
workspace.windowList().forEach(follow);
workspace.windowAdded.connect(w => { if (ours(w)) { follow(w); tell(); } });
workspace.windowRemoved.connect(w => { if (w.pid === %1) tell(); });
workspace.windowActivated.connect(() => later.start());
tell();
)").arg(QCoreApplication::applicationPid()).arg(bus.baseService()), "axeterm-" + QString::number(QCoreApplication::applicationPid()));
}

KWin::~KWin()
{
    for (const QString &f : std::as_const(m_files)) QFile::remove(f);
    QDBusMessage m = QDBusMessage::createMethodCall(kService, kScripting, "org.kde.kwin.Scripting", "unloadScript");
    m << "axeterm-" + QString::number(QCoreApplication::applicationPid());
    QDBusConnection::sessionBus().send(m);
}

// Nobody waits for the desktop: each step begins when the one before it is done.
void KWin::run(const QString &script, const QString &name)
{
    const QString file = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/axeterm-kwin-" + QString::number(QCoreApplication::applicationPid()) + '-' + QString::number(++m_count) + ".js";
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    f.write(script.toUtf8());
    f.close();
    m_files << file;
    QDBusMessage load = QDBusMessage::createMethodCall(kService, kScripting, "org.kde.kwin.Scripting", "loadScript");
    load << file << name;
    auto *loaded = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(load, 5000), this);
    connect(loaded, &QDBusPendingCallWatcher::finished, this, [this, file, loaded] {
        loaded->deleteLater();
        const QDBusReply<int> id = *loaded;
        if (!id.isValid() || id.value() < 0) { QFile::remove(file); m_files.removeOne(file); return; }
        // Not by its number: KWin gives the same one twice when others were unloaded. This starts what is loaded and does not run yet.
        QDBusConnection::sessionBus().send(QDBusMessage::createMethodCall(kService, kScripting, "org.kde.kwin.Scripting", "start"));
        QTimer::singleShot(3000, this, [this, file] { QFile::remove(file); m_files.removeOne(file); }); // it is read a moment later
    });
}

void KWin::told(const QString &what)
{
    const QJsonObject all = QJsonDocument::fromJson(what.toUtf8()).object();
    QList<QJsonObject> l;
    for (const QJsonValue &v : all.value("windows").toArray()) { QJsonObject o = v.toObject(); o["front"] = all.value("front"); l << o; }
    // Another window in front is worth knowing, but nothing to write down: that would be a file for every switch between windows.
    const auto still = [](QList<QJsonObject> w) { for (QJsonObject &o : w) o.remove("front"); return w; };
    const bool moved = still(l) != still(m_windows);
    m_windows = l;
    if (moved) emit changed();
}

void KWin::place(const QJsonObject &wanted, const QString &focus)
{
    const QString name = "axeterm-" + QString::number(QCoreApplication::applicationPid()) + "-place";
    QDBusMessage again = QDBusMessage::createMethodCall(kService, kScripting, "org.kde.kwin.Scripting", "unloadScript"); // the one before, or it would not be loaded
    again << name;
    QDBusConnection::sessionBus().send(again);
    // All of it comes from our own record, and goes there as JSON.
    run("const wanted = " + QString::fromUtf8(QJsonDocument(wanted).toJson(QJsonDocument::Compact)) + ", focus = " + QString::fromUtf8(QJsonDocument(QJsonArray{focus}).toJson(QJsonDocument::Compact)) + R"([0];
const all = workspace.windowList();
for (const w of all) {
    const p = wanted[String(w.internalId)];
    if (!p) continue;
    const desktops = workspace.desktops.filter(d => p.desktops.includes(d.id));
    if (p.here) ;
    else if (!p.desktops.length) w.onAllDesktops = true;
    else if (desktops.length) w.desktops = desktops;
    const screen = workspace.screens.find(s => s.name === p.output);
    if (screen && w.output !== screen) workspace.sendClientToScreen(w, screen);
    w.keepAbove = p.above;
    if (p.full) continue; // it is that already
    if (p.max) { w.setMaximize(true, true); continue; }
    const seen = workspace.screens.some(s => p.at[0] + p.size[0] > s.geometry.x + 40 && p.at[0] < s.geometry.x + s.geometry.width - 40 && p.at[1] + 10 > s.geometry.y && p.at[1] < s.geometry.y + s.geometry.height - 40); // that screen may be gone
    const old = { x: w.frameGeometry.x, y: w.frameGeometry.y }, put = () => { w.frameGeometry = { x: seen ? p.at[0] : old.x, y: seen ? p.at[1] : old.y, width: p.size[0], height: p.size[1] }; };
    put();
    // A window that is new may still have to answer what KWin asked of it before this. KWin puts it back then to where that was.
    const until = Date.now() + 1000;
    if (seen && (old.x !== p.at[0] || old.y !== p.at[1])) w.frameGeometryChanged.connect(() => { if (Date.now() < until && w.frameGeometry.x === old.x && w.frameGeometry.y === old.y) put(); });
}
const front = all.find(w => String(w.internalId) === focus);
if (front && workspace.activeWindow !== front) workspace.activeWindow = front;
)", name);
}
#else
KWin::KWin() = default;
KWin::~KWin() = default;
KWin *KWin::there() { return nullptr; }
void KWin::place(const QJsonObject &, const QString &) {}
void KWin::run(const QString &, const QString &) {}
void KWin::told(const QString &) {}
#endif
