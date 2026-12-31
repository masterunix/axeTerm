// axeTerm - the few things that differ between Linux and macOS. GPL-3.0-or-later.
#include "platform.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QProcess>
#include <QStandardPaths>
#include <dlfcn.h>
#include <langinfo.h>
#include <locale.h>
#include <pwd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <system_error>
#include <unistd.h>
#ifdef Q_OS_MACOS
#include <xlocale.h>
#endif

std::thread Platform::fetchDrivers()
{
#ifndef Q_OS_MACOS
    const QByteArray on = qgetenv("QT_QPA_PLATFORM");
    if (!qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && (on.isEmpty() || on.startsWith("wayland"))) try {
        return std::thread([] {
            void *const egl = dlopen("libEGL.so.1", RTLD_LAZY);
            const auto ask = egl ? reinterpret_cast<const char *(*)(void *, int)>(dlsym(egl, "eglQueryString")) : nullptr;
            if (ask) ask(nullptr, 0x3055); // EGL_EXTENSIONS of no display: those of all drivers together
        });
    } catch (const std::system_error &) {} // no room for it: the first window gets them
#endif
    return {};
}

QString Platform::searchPath(const QString &now, const QString &etc, const QStringList &more)
{
    QStringList all;
    const auto add = [&all](const QString &dir) { if (dir.startsWith('/') && !all.contains(dir)) all << dir; };
    const auto read = [&add](const QString &name) {
        QFile f(name);
        if (!f.open(QIODevice::ReadOnly)) return;
        for (const QByteArray &line : f.readAll().split('\n')) add(QFile::decodeName(line.trimmed()));
    };
    read(etc + "/paths");
    for (const QString &name : QDir(etc + "/paths.d").entryList(QDir::Files, QDir::Name)) read(etc + "/paths.d/" + name);
    for (const QString &dir : now.split(':')) add(dir);
    for (const QString &dir : more) if (QFileInfo(dir).isDir()) add(dir);
    return all.join(':');
}

void Platform::completeEnvironment()
{
#ifdef Q_OS_MACOS
    const QByteArray path = qgetenv("PATH");
    if (path.isEmpty() || path == "/usr/bin:/bin:/usr/sbin:/sbin") // else somebody has chosen it, as when we are started in a shell
        qputenv("PATH", QFile::encodeName(searchPath(QFile::decodeName(path), "/etc", {"/opt/homebrew/bin", "/usr/local/bin", QDir::homePath() + "/.local/bin"})));
    // Without a language shells take every letter beyond English for several.
    if (!qEnvironmentVariableIsEmpty("LC_ALL") || !qEnvironmentVariableIsEmpty("LC_CTYPE") || !qEnvironmentVariableIsEmpty("LANG")) return;
    const QByteArray language = QLocale::system().name().toLatin1() + ".UTF-8";
    if (const locale_t known = newlocale(LC_ALL_MASK, language.constData(), nullptr)) {
        freelocale(known);
        qputenv("LANG", language);
    } else qputenv("LC_CTYPE", "UTF-8"); // of any language
#else
    // "en_IN" is UTF-8 without saying so, and tmux goes by the name alone: _ for every letter beyond English, and for the ends of the lines it copied.
    const char *key = "LC_ALL";
    for (const char *k : {"LC_ALL", "LC_CTYPE", "LANG"}) if (!qEnvironmentVariableIsEmpty(k)) { key = k; break; }
    const QByteArray name = qgetenv(key);
    if (name.isEmpty() || name.contains('.')) return;
    const auto letters = [](const QByteArray &of) {
        const locale_t l = newlocale(LC_CTYPE_MASK, of.constData(), nullptr);
        if (!l) return QByteArray();
        const QByteArray s = nl_langinfo_l(CODESET, l);
        freelocale(l);
        return s;
    };
    const qsizetype at = name.indexOf('@'); // as in sr_RS@latin
    const QByteArray full = (at < 0 ? name : name.first(at)) + ".UTF-8" + (at < 0 ? QByteArray() : name.mid(at));
    if (letters(name) == "UTF-8" && letters(full) == "UTF-8") qputenv(qstrcmp(key, "LC_ALL") ? "LC_CTYPE" : key, full);
#endif
}

bool Platform::isShell(const QString &program)
{
    static const QStringList shells = {"sh", "bash", "zsh", "fish", "dash", "ash", "ksh", "mksh", "nu", "elvish", "tcsh", "csh", "xonsh", "pwsh"};
    return !program.isEmpty() && (shells.contains(program) || program == QFileInfo(loginShell()).fileName()); // whatever that is
}

bool Platform::isPrompt(const QStringList &line)
{
    QString name = QFileInfo(line.value(0)).fileName();
    if (name.startsWith('-')) name.remove(0, 1); // how a login shell is called
    if (!isShell(name)) return false;
    static const QStringList withValue = {"--rcfile", "--init-file", "-o", "+o", "-O", "+O", "-C", "--init-command", "-rc", "--rc", "--config", "--env-config"};
    static const QRegularExpression command("^(-[A-Za-z]*c[A-Za-z]*|--commands?(=.*)?)$");
    for (qsizetype i = 1; i < line.size(); ++i) {
        const QString &a = line[i];
        if (a == "-s") return true; // whatever follows is for what you type
        if (a == "--") return i + 1 == line.size();
        if (withValue.contains(a)) { ++i; continue; }
        if (a == "-norc") continue; // of elvish
        if (command.match(a).hasMatch() || (!a.startsWith('-') && !a.startsWith('+'))) return false;
    }
    return true;
}

QString Platform::loginShell()
{
    const QString s = qEnvironmentVariable("SHELL");
    if (!s.isEmpty() && QFileInfo(s).isExecutable()) return s;
    if (const passwd *p = getpwuid(getuid()); p && p->pw_shell && *p->pw_shell) return QString::fromLocal8Bit(p->pw_shell);
    return QStringLiteral("/bin/sh");
}

// Shells can only source real files, so the bundled scripts are unpacked once.
static QString resourcesDir()
{
    static const QString dir = [] {
        const QString out = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/axeterm";
        for (const char *part : {":/axeterm/shell-integration", ":/axeterm/claude", ":/axeterm/python"})
        for (QDirIterator it(part, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); it.hasNext();) {
            const QString src = it.next(), dst = out + src.mid(int(qstrlen(":/axeterm")));
            QFile in(src), have(dst);
            if (!in.open(QIODevice::ReadOnly)) continue;
            const QByteArray data = in.readAll();
            if (have.open(QIODevice::ReadOnly) && have.readAll() == data) continue;
            have.close();
            QDir().mkpath(QFileInfo(dst).absolutePath());
            if (have.open(QIODevice::WriteOnly | QIODevice::Truncate)) have.write(data);
        }
        return out;
    }();
    return dir;
}

QString Platform::python() { return resourcesDir() + "/python"; }
QString Platform::claudePlugin() { return resourcesDir() + "/claude"; }

void Platform::injectShellIntegration(const QString &shell, QStringList &args, QHash<QString, QString> &env)
{
    const QString root = resourcesDir(), base = root + "/shell-integration";
    env["GHOSTTY_RESOURCES_DIR"] = root; // the name the bundled scripts look for
    env["GHOSTTY_SHELL_FEATURES"] = env.value("AXETERM_SSH_WRAP") == "1" ? "title,path,ssh-axe" : "title,path";
    env["AXETERM_BIN_DIR"] = QCoreApplication::applicationDirPath(); // goes to the end of the PATH if it is not there: on a Mac axectl is inside the app. Not Ghostty's name, some take that for a sign of it
    if (shell == "zsh") {
        if (env.contains("ZDOTDIR")) env["GHOSTTY_ZSH_ZDOTDIR"] = env["ZDOTDIR"];
        env["ZDOTDIR"] = base + "/zsh";
    } else if (shell == "fish" || shell == "elvish" || shell == "nu") {
        env["GHOSTTY_SHELL_INTEGRATION_XDG_DIR"] = base;
        const QString old = env.value("XDG_DATA_DIRS");
        env["XDG_DATA_DIRS"] = base + ':' + (old.isEmpty() ? QStringLiteral("/usr/local/share:/usr/share") : old);
    } else if (shell == "bash") {
#ifdef Q_OS_MACOS
        if (args.value(0) == "/bin/bash") return; // Apple's build ignores ENV
#endif
        if (args.size() > 1) return; // running a script or a custom command line
        if (env.contains("ENV")) env["GHOSTTY_BASH_ENV"] = env["ENV"];
        env["ENV"] = base + "/bash/ghostty.bash";
        env["GHOSTTY_BASH_INJECT"] = "1";
        if (!env.contains("HISTFILE")) { // POSIX mode would pick ~/.sh_history
            env["HISTFILE"] = QDir::homePath() + "/.bash_history";
            env["GHOSTTY_BASH_UNEXPORT_HISTFILE"] = "1";
        }
        args.insert(1, "--posix");
    }
}

QStringList Platform::splitWords(const QString &command)
{
    QStringList words;
    QString word;
    int quotes = 0;
    bool inside = false, begun = false;
    auto settle = [&] { // after a run of quotes: three in a row stand for one, one opens or closes, two are nothing
        if (quotes == 1) inside = !inside;
        if (quotes) begun = true;
        quotes = 0;
    };
    for (const QChar c : command) {
        if (c == '"') {
            if (++quotes == 3) { word += c; quotes = 0; begun = true; }
            continue;
        }
        settle();
        if (inside || !c.isSpace()) { word += c; begun = true; }
        else if (begun) { words << word; word.clear(); begun = false; }
    }
    settle();
    if (begun) words << word;
    return words;
}

QString Platform::joinWords(const QStringList &words)
{
    QStringList l;
    for (QString w : words) l << '"' + w.replace('"', "\"\"\"") + '"';
    return l.join(' ');
}

void Platform::notify(const QString &title, const QString &body)
{
    // Text is passed as arguments, never spliced into a script.
#ifdef Q_OS_MACOS
    QProcess::startDetached("osascript",
                            {"-e", "on run argv", "-e", "display notification (item 2 of argv) with title (item 1 of argv)",
                             "-e", "end run", title, body});
#else
    const QString exe = QStandardPaths::findExecutable("notify-send");
    if (!exe.isEmpty()) QProcess::startDetached(exe, {"--app-name=axeTerm", "--", title, body.toHtmlEscaped()});
#endif
}

qint64 Platform::peer(const QLocalSocket &s)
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
