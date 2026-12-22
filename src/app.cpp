// itCRT - windows, shortcuts, remote control. GPL-3.0-or-later.
#include "app.h"
#include "config.h"
#include "platform.h"
#include "terminalview.h"
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLocalSocket>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

App::App(QQmlEngine *engine, Config *config) : m_component(engine)
{
    qmlRegisterType<TerminalView>("ItCRT", 1, 0, "TerminalView");
    qmlRegisterSingletonInstance("ItCRT", 1, 0, "Config", config);
    qmlRegisterSingletonInstance("ItCRT", 1, 0, "App", this);
    for (QDirIterator it(":/itcrt/fonts", QDir::Files); it.hasNext();) QFontDatabase::addApplicationFont(it.next());

    qApp->installEventFilter(this);
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *s = m_server.nextPendingConnection()) {
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            auto read = [this, s] { while (s->canReadLine()) remote(QString::fromUtf8(s->readLine()).trimmed()); };
            connect(s, &QLocalSocket::readyRead, this, read);
            read();
        }
    });
}

QString App::socketName()
{
    const QString over = qEnvironmentVariable("ITCRT_SOCKET");
    if (!over.isEmpty()) return over;
    QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dir.isEmpty()) dir = QDir::tempPath();
    return dir + "/itcrt.sock";
}

void App::listen()
{
    m_server.setSocketOptions(QLocalServer::UserAccessOption); // it can type into shells
    if (m_server.listen(socketName())) return;
    QLocalSocket probe;
    probe.connectToServer(socketName());
    if (probe.waitForConnected(200)) return; // another itCRT answers already
    QLocalServer::removeServer(socketName());
    m_server.listen(socketName());
}

QQuickWindow *App::front() const
{
    if (auto *w = qobject_cast<QQuickWindow *>(qGuiApp->focusWindow())) return w;
    return m_windows.isEmpty() ? nullptr : m_windows.last().data();
}

void App::remote(const QString &line)
{
    if (line == "toggle") {
        const bool shown = std::any_of(m_windows.cbegin(), m_windows.cend(), [](const auto &w) { return w && w->isVisible(); });
        for (const auto &w : std::as_const(m_windows)) {
            if (!w) continue;
            w->setVisible(!shown);
            if (!shown) { w->raise(); w->requestActivate(); }
        }
    } else if (line.startsWith("action ")) {
        if (auto *w = front()) emit action(w, line.mid(7));
    }
}

bool App::eventFilter(QObject *o, QEvent *e)
{
    if (e->type() != QEvent::KeyPress) return false;
    auto *w = qobject_cast<QQuickWindow *>(o);
    if (!w) return false;
    auto *k = static_cast<QKeyEvent *>(e);
    const QString spec = Config::instance()->actionFor(k);
    if (spec.isEmpty()) return false;
    // While a text field has the keyboard, editing keys belong to it.
    if (!qobject_cast<TerminalView *>(w->activeFocusItem())) {
        static const QStringList editing = {"copy", "paste", "select_all", "paste_selection", "scroll_top", "scroll_bottom"};
        if (editing.contains(spec) || spec.startsWith("text:")) return false;
    }
    emit action(w, spec);
    return true;
}

void App::newWindow(const QString &dir, const QString &command, const QVariant &state)
{
    if (m_component.status() == QQmlComponent::Null) m_component.loadUrl(QUrl("qrc:/itcrt/ui/TerminalWindow.qml"));
    QVariantMap p{{"startDirectory", dir}, {"command", command}};
    if (state.isValid()) p["restoreState"] = state;
    auto *w = qobject_cast<QQuickWindow *>(m_component.createWithInitialProperties(p));
    if (!w) {
        qCritical("%s", qPrintable(m_component.errorString()));
        QTimer::singleShot(0, qApp, [] { QCoreApplication::exit(1); });
        return;
    }
    QQmlEngine::setObjectOwnership(w, QQmlEngine::CppOwnership);
    m_windows.append(w);
}

void App::windowClosed(QQuickWindow *w)
{
    if (m_windows.size() <= 1) saveSession();
    m_windows.removeIf([&](const auto &p) { return !p || p == w; });
    w->deleteLater();
    if (m_windows.isEmpty()) QTimer::singleShot(0, qApp, &QCoreApplication::quit);
}

void App::quitAll()
{
    saveSession();
    m_saved = true;
    const auto all = m_windows;
    for (const auto &w : all)
        if (w) w->close();
    m_saved = !m_windows.isEmpty() ? false : m_saved;
}

QString App::sessionFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + "/itcrt/session.json";
}

void App::saveSession()
{
    if (m_saved || !Config::instance()->value("restore-session").toBool()) return;
    QJsonArray windows;
    for (const auto &w : std::as_const(m_windows)) {
        QVariant state;
        if (w && QMetaObject::invokeMethod(w, "state", Q_RETURN_ARG(QVariant, state)))
            windows.append(QJsonValue::fromVariant(state.canConvert<QJSValue>() ? state.value<QJSValue>().toVariant() : state));
    }
    QDir().mkpath(QFileInfo(sessionFile()).absolutePath());
    QSaveFile f(sessionFile());
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(QJsonObject{{"version", 1}, {"windows", windows}}).toJson());
    f.commit();
}

void App::restoreOrOpen(const QString &dir, const QString &command)
{
    if (Config::instance()->value("restore-session").toBool() && dir.isEmpty() && command.isEmpty()) {
        QFile f(sessionFile());
        if (f.open(QIODevice::ReadOnly))
            for (const QJsonValue &w : QJsonDocument::fromJson(f.readAll()).object().value("windows").toArray())
                newWindow({}, {}, w.toVariant());
    }
    if (m_windows.isEmpty()) newWindow(dir, command);
}

void App::openConfig() { QDesktopServices::openUrl(QUrl::fromLocalFile(Config::instance()->path())); }
void App::notify(const QString &t, const QString &b) { Platform::notify(t, b); }

void App::screenshot(QQuickWindow *w, const QString &path)
{
    QString out = path;
    if (out.isEmpty())
        out = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + "/itCRT-"
            + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + ".png";
    w->grabWindow().save(out);
}
