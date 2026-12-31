// axeTerm - getting out of a systemd service that would take everything with it. GPL-3.0-or-later.
#include "unit.h"
#include <QtGlobal>
#ifdef Q_OS_LINUX
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusVariant>
#include <QFile>
#include <QThread>
#include <unistd.h>

struct UnitProperty { QString name; QDBusVariant value; };
struct UnitExtra { QString name; QList<UnitProperty> properties; };
Q_DECLARE_METATYPE(UnitProperty)
Q_DECLARE_METATYPE(UnitExtra)
static QDBusArgument &operator<<(QDBusArgument &a, const UnitProperty &p) { a.beginStructure(); a << p.name << p.value; a.endStructure(); return a; }
static const QDBusArgument &operator>>(const QDBusArgument &a, UnitProperty &p) { a.beginStructure(); a >> p.name >> p.value; a.endStructure(); return a; }
static QDBusArgument &operator<<(QDBusArgument &a, const UnitExtra &p) { a.beginStructure(); a << p.name << p.properties; a.endStructure(); return a; }
static const QDBusArgument &operator>>(const QDBusArgument &a, UnitExtra &p) { a.beginStructure(); a >> p.name >> p.properties; a.endStructure(); return a; }

static QByteArray read(const QString &path) { QFile f(path); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }
static QByteArray group(pid_t p) // where it is: "/user.slice/.../app.slice/something.service"
{
    for (const QByteArray &l : read("/proc/" + QString::number(p) + "/cgroup").split('\n')) if (l.startsWith("0::")) return l.mid(3);
    return {};
}

bool Unit::leave(pid_t process)
{
    const QByteArray from = group(process);
    if (!from.endsWith(".service") || !from.contains("/user@")) return false;
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString systemd = "org.freedesktop.systemd1", manager = "org.freedesktop.systemd1.Manager";
    if (!bus.isConnected()) return false;
    const auto call = [&](const QString &path, const QString &interface, const QString &method, const QVariantList &with) {
        QDBusMessage m = QDBusMessage::createMethodCall(systemd, path, interface, method);
        m.setArguments(with);
        return bus.call(m, QDBus::Block, 1000);
    };
    const QDBusReply<QDBusObjectPath> unit = call("/org/freedesktop/systemd1", manager, "GetUnitByPID", {uint(process)});
    if (!unit.isValid()) return false;
    const auto about = [&](const char *what) {
        const QDBusReply<QDBusVariant> v = call(unit.value().path(), "org.freedesktop.DBus.Properties", "Get", {"org.freedesktop.systemd1.Service", what});
        return v.isValid() ? v.value().variant() : QVariant();
    };
    if (about("ExitType").toString() == "cgroup") return false; // it lasts as it is: so do KDE and others that start apps
    QList<uint> all{uint(process)};
    // Is it a service for axeTerm, all of it moves. Otherwise somebody else runs there, and has started us.
    if (const uint main = about("MainPID").toUInt(); main == uint(process) || read("/proc/" + QString::number(main) + "/comm").trimmed() == "axeterm")
        for (const QByteArray &p : read("/sys/fs/cgroup" + QString::fromUtf8(from) + "/cgroup.procs").split('\n'))
            if (const uint n = p.toUInt(); n && !all.contains(n)) all << n;
    qDBusRegisterMetaType<UnitProperty>();
    qDBusRegisterMetaType<QList<UnitProperty>>();
    qDBusRegisterMetaType<UnitExtra>();
    qDBusRegisterMetaType<QList<UnitExtra>>();
    const auto is = [](const char *name, const QVariant &value) { return UnitProperty{name, QDBusVariant(value)}; };
    const QList<UnitProperty> how{is("PIDs", QVariant::fromValue(all)), is("Slice", "app.slice"), is("Description", "axeTerm"), is("CollectMode", "inactive-or-failed")};
    static int count = 0;
    const QString name = QString("app-axeterm-%1%2.scope").arg(getpid()).arg(count++ ? "x" + QString::number(count) : QString());
    const QDBusMessage said = call("/org/freedesktop/systemd1", manager, "StartTransientUnit", {name, "fail", QVariant::fromValue(how), QVariant::fromValue(QList<UnitExtra>())});
    if (said.type() == QDBusMessage::ErrorMessage) { qWarning("axeTerm stays in %s: %s", from.constData(), qPrintable(said.errorMessage())); return false; }
    // What starts now is to be in the new one as well.
    for (int i = 0; i < 250; ++i) {
        if (group(process) != from) return true;
        QThread::msleep(2);
    }
    return false;
}
#else
bool Unit::leave(pid_t) { return false; }
#endif
