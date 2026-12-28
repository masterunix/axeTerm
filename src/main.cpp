// axeTerm. GPL-3.0-or-later.
#include "api.h"
#include "platform.h"
#include "app.h"
#include "config.h"
#include "fonts.h"
#include "session.h"
#include "terminalview.h"
#include <QCommandLineParser>
#include <QDir>
#include <QDirIterator>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QLocalSocket>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>
#include <cstdio>
#include <map>
#include <memory>
#include <sys/socket.h>
#include <sys/un.h>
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

// The process at the other end, or nothing
static qint64 answering(const QLocalSocket &s)
{
#ifdef Q_OS_MACOS
    pid_t pid = 0;
    socklen_t n = sizeof pid;
    return getsockopt(int(s.socketDescriptor()), SOL_LOCAL, LOCAL_PEERPID, &pid, &n) == 0 ? pid : 0;
#else
    ucred other{};
    socklen_t n = sizeof other;
    return getsockopt(int(s.socketDescriptor()), SOL_SOCKET, SO_PEERCRED, &other, &n) == 0 ? other.pid : 0;
#endif
}

int main(int argc, char *argv[])
{
    App::heed();
    QCoreApplication::setApplicationName("axeTerm");
    QCoreApplication::setApplicationVersion(AXETERM_VERSION);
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
    QGuiApplication app(argc, argv);

    QCommandLineParser cli;
    cli.setApplicationDescription("A fast, modern terminal with the glow of a CRT.");
    cli.addHelpOption();
    cli.addVersionOption();
    const QCommandLineOption dir({"d", "working-directory"}, "Start in <dir>.", "dir");
    const QCommandLineOption config("config", "Use <file> instead of ~/.config/axeterm/config.", "file");
    const QCommandLineOption cls("class", "Window class / Wayland app id.", "id", "axeterm");
    const QCommandLineOption act("action", "Run <action> in the axeTerm that is already open.", "action");
    const QCommandLineOption toggle("toggle", "Show or hide the running axeTerm; start it if there is none.");
    const QCommandLineOption exec("e", "Run a command instead of the shell: everything after -e.");
    const QCommandLineOption importCrt("import-crt", "Copy the settings of cool-retro-term, then exit.");
    const QCommandLineOption arrangement("arrangement", "Open the windows saved as <name>, or in a file.", "name");
    const QCommandLineOption keep("save-arrangement", "Save the windows of the axeTerm that is open as <name>.", "name");
    const QCommandLineOption title("title", "Title of the window.", "text");
    const QCommandLineOption hold("hold", "Stay open when the command has ended.");
    const QCommandLineOption drop("drop-down", "Show or hide a window at the edge of the screen; start axeTerm if it is not open.");
    const QCommandLineOption renew("restart", "Change every open axeTerm over to the version that is installed. What runs in them goes on.");
    QCommandLineOption adopt("adopt", "Take over from an axeTerm that has ended.", "id");
    adopt.setFlags(QCommandLineOption::HiddenFromHelp);
    cli.addOptions({renew, adopt, arrangement, keep, drop, dir, config, cls, title, hold, act, toggle, exec, importCrt});
    cli.addPositionalArgument("command", "Command for -e.", "[command...]");
    cli.process(app);

    if (cli.isSet(renew)) {
        // One of them may have several addresses, see App::alsoListen. All are found before the first is asked, or the one
        // that takes its place could answer at the next of them and be asked as well.
        std::map<qint64, std::unique_ptr<QLocalSocket>> found;
        qint64 unknown = 0;
        const QFileInfo main(App::socketName());
        for (const QString &name : main.dir().entryList({main.fileName() + '*'}, QDir::System | QDir::Files)) {
            auto s = std::make_unique<QLocalSocket>();
            s->connectToServer(main.dir().filePath(name));
            if (!s->waitForConnected(300)) continue;
            const qint64 pid = answering(*s);
            found.try_emplace(pid > 0 ? pid : --unknown, std::move(s));
        }
        for (const auto &[pid, s] : found) {
            s->write("action restart_axeterm\n");
            s->waitForBytesWritten(500);
            s->disconnectFromServer();
        }
        printf("Asked %d axeTerm%s to restart\n", int(found.size()), found.size() == 1 ? "" : "s");
        return 0;
    }

    if (cli.isSet(act) || cli.isSet(toggle) || cli.isSet(drop) || cli.isSet(keep)) {
        QLocalSocket s;
        s.connectToServer(App::socketName());
        if (s.waitForConnected(500)) {
            s.write((cli.isSet(keep) ? "arrangement " + cli.value(keep) : cli.isSet(drop) ? QString("drop-down") : cli.isSet(toggle) ? QString("toggle") : "action " + cli.value(act)).toUtf8() + '\n');
            s.waitForBytesWritten(500);
            s.disconnectFromServer();
            return 0;
        }
        if (!cli.isSet(toggle) && !cli.isSet(drop)) {
            fprintf(stderr, "axeTerm is not running\n");
            return 1;
        }
    }

    QGuiApplication::setDesktopFileName(cli.value(cls));
    QGuiApplication::setWindowIcon(QIcon(":/axeterm/icon.png"));
    QGuiApplication::setQuitOnLastWindowClosed(false);
    QQuickStyle::setStyle("Basic");
    ghostty_sys_set(GHOSTTY_SYS_OPT_DECODE_PNG, reinterpret_cast<const void *>(&decodePng));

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

    QQmlEngine engine;
    App axeterm(&engine, &cfg);
    const bool heir = cli.isSet(adopt) && Session::await(cli.value(adopt)); // only then its socket is free
    axeterm.listen();

    QTimer::singleShot(500, &axeterm, [] { Api::instance()->autostart(); });
    if (heir && axeterm.takeOver(cli.value(adopt))) return QGuiApplication::exec();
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
