// axeTerm. GPL-3.0-or-later.
#include "unit.h"
#include "api.h"
#include "platform.h"
#include "app.h"
#include "config.h"
#include "fonts.h"
#include "session.h"
#include "terminalview.h"
#include "watch.h"
#include <QCommandLineParser>
#include <QDir>
#include <QDirIterator>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QScopeGuard>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>
#include <cstdio>
#include <map>
#include <memory>
#include <unistd.h>

static bool decodePng(void *, const GhosttyAllocator *a, const uint8_t *data, size_t len, GhosttySysImage *out)
{
    QImage img;
    if (!img.loadFromData(data, int(len), "PNG")) return false;
    img = img.convertToFormat(QImage::Format_RGBA8888);
    const size_t row = size_t(img.width()) * 4, total = row * size_t(img.height());
    uint8_t *p = ghostty_alloc(a, total);
    if (!p) return false;
    for (int y = 0; y < img.height(); ++y) memcpy(p + size_t(y) * row, img.constScanLine(y), row);
    out->width = uint32_t(img.width());
    out->height = uint32_t(img.height());
    out->data = p;
    out->data_len = total;
    return true;
}

// It used to be called itCRT. What was set up then comes along; the old files stay.
static void bringOldSettings()
{
    auto copy = [](const QString &from, const QString &to) {
        if (QFileInfo::exists(to) || !QFileInfo(from).isDir()) return;
        QDirIterator it(from, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString src = it.next(), dst = to + src.mid(from.size());
            QDir().mkpath(QFileInfo(dst).absolutePath());
            QFile::copy(src, dst);
        }
    };
    copy(QDir::homePath() + "/.config/itcrt", QDir::homePath() + "/.config/axeterm");
    const QString state = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation);
    copy(state + "/itcrt", state + "/axeterm");
}

// Every axeTerm that is open, by process. One may have several addresses, see App::alsoListen.
static std::map<qint64, std::unique_ptr<QLocalSocket>> running()
{
    std::map<qint64, std::unique_ptr<QLocalSocket>> found;
    qint64 unknown = 0;
    const QFileInfo main(App::socketName());
    for (const QString &name : main.dir().entryList({main.fileName() + '*'}, QDir::System | QDir::Files)) {
        auto s = std::make_unique<QLocalSocket>();
        s->connectToServer(main.dir().filePath(name));
        if (!s->waitForConnected(300)) continue;
        const qint64 pid = Platform::peer(*s);
        found.try_emplace(pid > 0 ? pid : --unknown, std::move(s));
    }
    return found;
}

// Which of them is meant by a key of the desktop: the one with the drop-down window, or the one used last. That need not be
// the one with the common address. Nothing if none is open.
static std::unique_ptr<QLocalSocket> meant(bool dropDown, bool plain = false)
{
    auto all = running();
    std::unique_ptr<QLocalSocket> best;
    double most = -1;
    for (auto &[pid, s] : all) {
        double points = s->fullServerName() == App::socketName() ? 0.5 : 0;
        if (all.size() > 1) {
            s->write("{\"id\":1,\"method\":\"standing\"}\n");
            while (!s->canReadLine() && s->waitForReadyRead(400)) {}
            const QJsonObject is = QJsonDocument::fromJson(s->readLine()).object().value("result").toObject(); // empty from an older one
            if (plain && is.value("special").toBool()) points = -0.5; // a window for one program: only if there is no other
            else points += dropDown ? (is.value("drop").toBool() ? 1 : 0) : is.value("active").toBool() ? 1e15 : is.value("used").toDouble();
        }
        if (points > most) { most = points; best = std::move(s); }
    }
    return best;
}

int main(int argc, char *argv[])
{
    App::heed();
    Platform::completeEnvironment();
    QCoreApplication::setApplicationName("axeTerm");
    QCoreApplication::setApplicationVersion(App::version());
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QQuickWindow::setDefaultAlphaBuffer(true); // for background-opacity
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts); // for web pages in panes, should there be any
    // Everything after -e belongs to the command, dashes included. Qt must not see it: it takes what it knows, like --reverse.
    QStringList command;
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], "-e") != 0) continue;
        for (int k = i + 1; k < argc; ++k) command << QString::fromLocal8Bit(argv[k]);
        argv[i] = nullptr;
        argc = i;
    }
    // Some only say something, or tell it to the axeTerm that runs. That works without a screen as well, as over ssh.
    static const auto talks = [](const char *word) {
        const QByteArray w = QByteArray(word).split('=').value(0);
        for (const char *one : {"-v", "--version", "-h", "--help", "--help-all", "--restart", "--action", "--save-arrangement"}) if (w == one) return true;
        return false;
    };
    const std::unique_ptr<QCoreApplication> app(std::any_of(argv + 1, argv + argc, talks) ? new QCoreApplication(argc, argv) : new QGuiApplication(argc, argv));

    QCommandLineParser cli;
    cli.setApplicationDescription("A fast, modern terminal with the glow of a CRT.");
    cli.addHelpOption();
    cli.addVersionOption();
    const QCommandLineOption dir({"d", "working-directory"}, "Start in <dir>.", "dir");
    const QCommandLineOption config("config", "Use <file> instead of ~/.config/axeterm/config.", "file");
    const QCommandLineOption cls("class", "Window class / Wayland app id.", "id", "axeterm");
    const QCommandLineOption act("action", "Run <action> in the window of axeTerm that was used last.", "action");
    const QCommandLineOption toggle("toggle", "Show or hide the running axeTerm; start it if there is none.");
    const QCommandLineOption exec("e", "Run a command instead of the shell: everything after -e.");
    const QCommandLineOption importCrt("import-crt", "Copy the settings of cool-retro-term, then exit.");
    const QCommandLineOption arrangement("arrangement", "Open the windows saved as <name>, or in a file.", "name");
    const QCommandLineOption keep("save-arrangement", "Save all windows that are open as <name>.", "name");
    const QCommandLineOption title("title", "Title of the window.", "text");
    const QCommandLineOption tab("tab", "Open it as a tab of the axeTerm that was used last. Without one that runs it gets a window.");
    const QCommandLineOption hold("hold", "Stay open when the command has ended.");
    const QCommandLineOption drop("drop-down", "Show or hide a window at the edge of the screen; start axeTerm if it is not open.");
    const QCommandLineOption renew("restart", "Change every open axeTerm over to the version that is installed. What runs in them goes on.");
    QCommandLineOption adopt("adopt", "Take over from an axeTerm that has ended.", "id");
    QCommandLineOption revive("revive", "The same after a crash; ends if somebody else has done so.", "id");
    for (QCommandLineOption *o : {&adopt, &revive}) o->setFlags(QCommandLineOption::HiddenFromHelp);
    cli.addOptions({renew, adopt, revive, arrangement, keep, drop, dir, config, cls, title, tab, hold, act, toggle, exec, importCrt});
    cli.addPositionalArgument("command", "Command for -e.", "[command...]");
    cli.process(*app);

    if (cli.isSet(renew)) {
        const auto found = running(); // all of them before the first is asked, or the one that takes its place could be asked as well
        for (const auto &[pid, s] : found) {
            s->write("action restart_axeterm:" + QFile::encodeName(QCoreApplication::applicationFilePath()) + '\n'); // with this one, wherever they are from
            s->waitForBytesWritten(500);
            s->disconnectFromServer();
        }
        printf("Asked %d axeTerm%s to restart\n", int(found.size()), found.size() == 1 ? "" : "s");
        return 0;
    }

    if (cli.isSet(act) || cli.isSet(toggle) || cli.isSet(drop) || cli.isSet(keep)) {
        if (const auto s = meant(cli.isSet(drop)); s && cli.isSet(keep)) {
            s->write(QJsonDocument(QJsonObject{{"id", 1}, {"method", "save_arrangement"}, {"params", QJsonObject{{"name", cli.value(keep)}}}}).toJson(QJsonDocument::Compact) + '\n');
            while (!s->canReadLine() && s->waitForReadyRead(10000)) {}
            const QJsonObject said = QJsonDocument::fromJson(s->readLine()).object();
            const QString wrong = said.value("error").toString();
            if (said.contains("result")) return 0;
            if (wrong.startsWith("unknown method") || wrong.startsWith("not allowed")) { // it is older than this program, and tells nobody how it went
                s->write("arrangement " + cli.value(keep).toUtf8() + '\n');
                s->waitForBytesWritten(500);
                s->disconnectFromServer();
                return 0;
            }
            fprintf(stderr, "axeTerm: %s\n", qPrintable(wrong.isEmpty() ? QString("no answer, so nobody knows whether the windows were saved") : wrong));
            return 1;
        } else if (s) {
            s->write((cli.isSet(drop) ? QString("drop-down") : cli.isSet(toggle) ? QString("toggle") : "action " + cli.value(act)).toUtf8() + '\n');
            s->waitForBytesWritten(500);
            s->disconnectFromServer();
            return 0;
        }
        if (!cli.isSet(toggle) && !cli.isSet(drop)) {
            fprintf(stderr, "axeTerm is not running\n");
            return 1;
        }
    }

    QGuiApplication::setDesktopFileName(cli.value(cls));
#ifndef Q_OS_MACOS // the Dock has that of the app, which leaves as much room around it as everybody else's
    QIcon icon;
    for (const int size : {16, 24, 32, 48, 64, 96, 128, 256}) icon.addFile(QString(":/axeterm/icons/%1.png").arg(size));
    QGuiApplication::setWindowIcon(icon);
#endif
    QGuiApplication::setQuitOnLastWindowClosed(false);
    QQuickStyle::setStyle("Basic");
    ghostty_sys_set(GHOSTTY_SYS_OPT_DECODE_PNG, reinterpret_cast<const void *>(&decodePng));

    // What takes long and needs nobody else is done by others meanwhile. The drivers not any earlier: only one at a time can load
    // libraries, and until here Qt has some to load.
    std::thread drivers = Platform::fetchDrivers();
    Fonts::early();
    const auto done = qScopeGuard([&] { Fonts::settle(); if (drivers.joinable()) drivers.join(); });

    QString path = cli.value(config);
    if (path.isEmpty()) {
        bringOldSettings();
        path = QDir::homePath() + "/.config/axeterm/config"; // same place on both systems
    }
    Config cfg(QFileInfo(path).absoluteFilePath());
    if (cli.isSet(importCrt)) {
        Fonts::all();
        bool ok = false;
        const QString said = cfg.importCrt(&ok);
        fprintf(ok ? stdout : stderr, "%s\n", qPrintable(said));
        return ok ? 0 : 1;
    }
    for (const QString &e : cfg.errors()) fprintf(stderr, "axeTerm config: %s\n", qPrintable(e));

    // A tab in the axeTerm that is there. The setting is for those who are started by somebody else, and not for what asks for a window of its own kind.
    const bool program = !command.isEmpty() && cli.value(cls) == "axeterm" && cfg.value("programs-in-tabs").toBool();
    if ((cli.isSet(tab) || program) && !cli.isSet(adopt) && !cli.isSet(revive) && !cli.isSet(arrangement)) {
        if (const auto s = meant(false, true)) {
            const QString folder = cli.isSet(dir) ? QDir(cli.value(dir)).absolutePath() : isatty(STDIN_FILENO) || !command.isEmpty() ? QDir::currentPath() : QString();
            s->write(QJsonDocument(QJsonObject{{"id", 1}, {"method", "open_tab"}, {"params", QJsonObject{{"folder", folder}, {"command", Platform::joinWords(command)}, {"title", cli.value(title)}, {"hold", cli.isSet(hold)}}}}).toJson(QJsonDocument::Compact) + '\n');
            while (!s->canReadLine() && s->waitForReadyRead(3000)) {}
            if (QJsonDocument::fromJson(s->readLine()).object().contains("result")) return 0;
        } // an older one does not know that: a window, then
    }
    Unit::leave(getpid());
    QQmlEngine engine;
    App axeterm(&engine, &cfg);
    const bool heir = cli.isSet(adopt) && Session::await(cli.value(adopt)); // only then its socket is free
    if (cli.isSet(revive) && (!cfg.value("restore-at-once").toBool() || !Session::left(cli.value(revive)) || Session::peek(cli.value(revive)).isEmpty())) return 0;
    axeterm.listen();
    Session::heedSignals();
    Watch::begin(QFileInfo(App::sessionFile()).absolutePath() + "/standstills");
    QTimer often; // it asks once a day at most, and only if the settings want that
    QObject::connect(&often, &QTimer::timeout, &axeterm, &App::lookForUpdates);
    often.start(3600'000);
    QTimer::singleShot(60'000, &axeterm, &App::lookForUpdates);

    QTimer::singleShot(500, &axeterm, [] { Api::instance()->autostart(); });
    if (heir && axeterm.takeOver(cli.value(adopt))) return QGuiApplication::exec();
    if (cli.isSet(revive)) return axeterm.takeOver(cli.value(revive), true) ? QGuiApplication::exec() : 0;
    if (cli.isSet(drop)) { axeterm.rememberDropDown(); axeterm.toggleDropDown(); return QGuiApplication::exec(); }

    QString start = cli.isSet(dir) ? QDir(cli.value(dir)).absolutePath() : QString();
    // Typed into a shell, "axeterm" means "here"; from a launcher it means home.
    if (start.isEmpty() && isatty(STDIN_FILENO)) start = QDir::currentPath();
    if (cli.isSet(arrangement)) {
        axeterm.remember();
        if (axeterm.restoreArrangement(cli.value(arrangement))) return QGuiApplication::exec();
        fprintf(stderr, "axeTerm: nothing saved as %s\n", qPrintable(cli.value(arrangement)));
    }
    axeterm.firstWindow = {{"fixedTitle", cli.value(title)}, {"hold", cli.isSet(hold)}};
    const QJsonObject how{{"class", cli.value(cls)}, {"title", cli.value(title)}, {"hold", cli.isSet(hold)}};
    axeterm.restoreOrOpen(start, Platform::joinWords(command), how, cli.isSet(title) || cli.isSet(hold) || cli.value(cls) != "axeterm");
    return QGuiApplication::exec();
}
