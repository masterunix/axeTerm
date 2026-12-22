// itCRT. GPL-3.0-or-later.
#include "app.h"
#include "config.h"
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
#include <cstdio>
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

int main(int argc, char *argv[])
{
    QCoreApplication::setApplicationName("itCRT");
    QCoreApplication::setApplicationVersion(ITCRT_VERSION);
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QQuickWindow::setDefaultAlphaBuffer(true); // for background-opacity
    QGuiApplication app(argc, argv);

    QCommandLineParser cli;
    cli.setApplicationDescription("A terminal with Ghostty's core and a CRT's soul.");
    cli.addHelpOption();
    cli.addVersionOption();
    const QCommandLineOption dir({"d", "working-directory"}, "Start in <dir>.", "dir");
    const QCommandLineOption config("config", "Use <file> instead of ~/.config/itcrt/config.", "file");
    const QCommandLineOption cls("class", "Window class / Wayland app id.", "id", "itcrt");
    const QCommandLineOption act("action", "Run <action> in the itCRT that is already open.", "action");
    const QCommandLineOption toggle("toggle", "Show or hide the running itCRT; start it if there is none.");
    const QCommandLineOption exec("e", "Run a command instead of the shell: everything after -e.");
    const QCommandLineOption importCrt("import-crt", "Copy the settings of cool-retro-term, then exit.");
    cli.addOptions({dir, config, cls, act, toggle, exec, importCrt});
    cli.addPositionalArgument("command", "Command for -e.", "[command...]");
    // Everything after -e belongs to the command, dashes included.
    QStringList args = app.arguments(), command;
    if (const qsizetype i = args.indexOf("-e"); i > 0) {
        command = args.mid(i + 1);
        args = args.mid(0, i);
    }
    cli.process(args);

    if (cli.isSet(act) || cli.isSet(toggle)) {
        QLocalSocket s;
        s.connectToServer(App::socketName());
        if (s.waitForConnected(500)) {
            s.write((cli.isSet(toggle) ? QString("toggle") : "action " + cli.value(act)).toUtf8() + '\n');
            s.waitForBytesWritten(500);
            s.disconnectFromServer();
            return 0;
        }
        if (!cli.isSet(toggle)) {
            fprintf(stderr, "itCRT is not running\n");
            return 1;
        }
    }

    QGuiApplication::setDesktopFileName(cli.value(cls));
    QGuiApplication::setWindowIcon(QIcon(":/itcrt/icon.png"));
    QGuiApplication::setQuitOnLastWindowClosed(false);
    QQuickStyle::setStyle("Basic");
    ghostty_sys_set(GHOSTTY_SYS_OPT_DECODE_PNG, reinterpret_cast<const void *>(&decodePng));

    QString path = cli.value(config);
    if (path.isEmpty()) path = QDir::homePath() + "/.config/itcrt/config"; // same place on both systems
    Config cfg(QFileInfo(path).absoluteFilePath());
    if (cli.isSet(importCrt)) {
        for (QDirIterator it(":/itcrt/fonts", QDir::Files); it.hasNext();) QFontDatabase::addApplicationFont(it.next());
        bool ok = false;
        const QString said = cfg.importCrt(&ok);
        fprintf(ok ? stdout : stderr, "%s\n", qPrintable(said));
        return ok ? 0 : 1;
    }
    for (const QString &e : cfg.errors()) fprintf(stderr, "itCRT config: %s\n", qPrintable(e));

    QQmlEngine engine;
    App itcrt(&engine, &cfg);
    itcrt.listen();

    QStringList quoted; // back to one string that QProcess::splitCommand undoes
    for (QString a : std::as_const(command)) quoted << '"' + a.replace('"', "\"\"\"") + '"';
    QString start = cli.isSet(dir) ? QDir(cli.value(dir)).absolutePath() : QString();
    // Typed into a shell, "itcrt" means "here"; from a launcher it means home.
    if (start.isEmpty() && isatty(STDIN_FILENO)) start = QDir::currentPath();
    itcrt.restoreOrOpen(start, quoted.join(' '));
    return QGuiApplication::exec();
}
