// axeTerm - notices when the interface stands still, and writes down where it did. GPL-3.0-or-later.
#include "watch.h"
#include "built.h"
#include <QAbstractEventDispatcher>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cxxabi.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <pthread.h>
#include <system_error>
#include <thread>
#include <unistd.h>
#ifdef Q_OS_LINUX
#include <sys/syscall.h>
#endif

namespace {
constexpr int kDeep = 96, kFiles = 20;
std::atomic<qint64> g_since = 0;  // when this step began; 0 while there is nothing to do
std::atomic<qint64> g_busy = 0;   // all of the steps before it together
void *g_frames[kDeep];
std::atomic<int> g_watches = 0;   // odd: somebody watches. Every begin() and end() adds one
std::atomic<int> g_count = -1;    // of those, once the main thread has written them down
pthread_t g_main;
long g_thread = 0;

qint64 now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// One step is over. next: when the next one has begun, without a pause if there was none
void rest(qint64 next)
{
    if (const qint64 since = g_since) g_busy += (next ? next : now()) - since;
    g_since = next;
}

// In the main thread, wherever that is right now
void look(int)
{
    const int was = errno;
    if (g_count < 0) g_count = backtrace(g_frames, kDeep);
    errno = was;
}

QByteArray nameOf(void *at)
{
    Dl_info i{};
    if (!dladdr(at, &i) || !i.dli_fname) return "?";
    const QByteArray file = QByteArray(i.dli_fname).split('/').last();
    // With the place in the file, "addr2line -Cfe" and "nm" can tell the rest
    QByteArray s = file + "+0x" + QByteArray::number(qulonglong(reinterpret_cast<quintptr>(at) - reinterpret_cast<quintptr>(i.dli_fbase)), 16);
    if (i.dli_sname) {
        int bad = 0;
        char *clear = abi::__cxa_demangle(i.dli_sname, nullptr, nullptr, &bad);
        s += "  " + QByteArray(bad ? i.dli_sname : clear).left(200);
        free(clear);
    }
    return s;
}

// Asleep in the kernel no signal gets through, but Linux says what for.
QByteArray waitsFor()
{
    QByteArray s;
#ifdef Q_OS_LINUX
    for (const char *what : {"wchan", "syscall"}) {
        QFile f(QString("/proc/self/task/%1/%2").arg(g_thread).arg(what));
        if (f.open(QIODevice::ReadOnly)) s += QByteArray(what) + ": " + f.readAll().trimmed() + '\n';
    }
#endif
    return s;
}

QByteArray whereItIs()
{
    g_count = -1;
    pthread_kill(g_main, SIGUSR2);
    for (int i = 0; i < 100 && g_count < 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const int n = g_count;
    QByteArray s;
    for (int i = 0; i < n; ++i) s += nameOf(g_frames[i]) + '\n';
    return n < 0 ? "asleep in the system\n" + waitsFor() : s;
}

void watch(const QString folder, const int longerThan, const int turn)
{
    const auto pause = std::chrono::milliseconds(qBound(20, longerThan / 2, 1000));
    qint64 told = 0, busy = 0, at = now(), restless = 0, quiet = 0; // restless: how long without a rest; quiet: until when that is no news
    while (g_watches == turn) {
        std::this_thread::sleep_for(pause);
        const qint64 since = g_since, time = now(), worked = g_busy + (since ? time - since : 0);
        restless = worked - busy >= (time - at) * 9 / 10 ? restless + time - at : 0;
        busy = worked;
        at = time;
        const bool stands = since && since != told && time - since >= longerThan;
        if (!stands && (restless < 5 * longerThan || time < quiet)) continue;
        QByteArray s = "axeTerm " AXETERM_VERSION " " AXETERM_COMMIT "\n" + QDateTime::currentDateTime().toString(Qt::ISODate).toLatin1();
        if (stands) s += ": nothing has moved for " + QByteArray::number(time - since) + " ms. It was here:\n\n" + whereItIs();
        else {
            s += ": without a rest for " + QByteArray::number(restless) + " ms. Five moments of it:\n";
            for (int i = 0; i < 5; ++i) { s += '\n' + whereItIs(); std::this_thread::sleep_for(std::chrono::milliseconds(70)); }
            quiet = now() + 10 * 60'000;
            restless = 0;
        }
        if (stands) told = since;
        if (!QDir().mkpath(folder)) continue;
        QFile f(folder + '/' + QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss") + '_' + QString::number(getpid()) + ".txt");
        if (!f.open(QIODevice::WriteOnly)) continue;
        f.write(s);
        f.flush();
        while (stands && g_since == since && g_watches == turn) std::this_thread::sleep_for(pause);
        if (stands) f.write("\nIt went on after " + QByteArray::number(now() - since) + " ms.\n");
        f.close();
        const QStringList all = QDir(folder).entryList({"*.txt"}, QDir::Files, QDir::Name);
        for (qsizetype i = 0; i + kFiles < all.size(); ++i) QFile::remove(folder + '/' + all[i]);
    }
}
}

void Watch::begin(const QString &folder, int longerThan)
{
    auto *loop = QAbstractEventDispatcher::instance();
    if (!loop) return;
    g_main = pthread_self();
#ifdef Q_OS_LINUX
    g_thread = syscall(SYS_gettid);
#endif
    backtrace(g_frames, kDeep); // the first time it loads a library, which nobody may do in the middle of anything
    struct sigaction a{};
    a.sa_handler = look;
    a.sa_flags = SA_RESTART;
    sigemptyset(&a.sa_mask);
    sigaction(SIGUSR2, &a, nullptr);
    if (g_watches % 2) return;
    static bool heard = false;
    if (!std::exchange(heard, true)) {
        QObject::connect(loop, &QAbstractEventDispatcher::awake, qApp, [] { rest(g_watches % 2 ? now() : 0); }, Qt::DirectConnection);
        QObject::connect(loop, &QAbstractEventDispatcher::aboutToBlock, qApp, [] { rest(0); }, Qt::DirectConnection);
    }
    const int turn = ++g_watches;
    try { std::thread(watch, folder, longerThan, turn).detach(); } catch (const std::system_error &) { ++g_watches; } // no room for it: then nobody watches
}

void Watch::end() { if (g_watches % 2) ++g_watches; }
