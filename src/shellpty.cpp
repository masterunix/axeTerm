// axeTerm - pseudo terminal, POSIX (Linux and macOS). GPL-3.0-or-later.
#include "shellpty.h"
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <system_error>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#ifdef __APPLE__
#include <libproc.h>
#include <sys/event.h>
#include <sys/sysctl.h>
#include <util.h>
#else
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <pty.h>
#include <sys/syscall.h>
#endif

struct Pty::Shared {
    std::mutex lock;
    std::function<void(int)> onExit;
    bool reaped = false;
};

std::unique_ptr<Pty> Pty::spawn(const PtyOptions &o, std::function<void(int)> onExit, std::string &error)
{
    // Everything that allocates happens before the fork.
    std::vector<char *> argv, envp;
    for (auto &a : o.argv) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    for (auto &e : o.env) envp.push_back(const_cast<char *>(e.c_str()));
    envp.push_back(nullptr);

    winsize ws{};
    ws.ws_col = static_cast<unsigned short>(o.cols);
    ws.ws_row = static_cast<unsigned short>(o.rows);
    ws.ws_xpixel = static_cast<unsigned short>(o.widthPx);
    ws.ws_ypixel = static_cast<unsigned short>(o.heightPx);

    // Closes by itself when the program starts. Until then the process is a copy of us, with our name and folder.
    int begun[2] = {-1, -1};
    if (pipe(begun) == 0) for (int f : begun) fcntl(f, F_SETFD, FD_CLOEXEC);
    int master = -1;
    // On a Mac neither this nor execve() begins again by itself when a signal has come in between, as when another program ends.
    pid_t pid = -1;
    for (int tries = 0; tries < 100 && (pid = forkpty(&master, nullptr, nullptr, &ws)) < 0 && errno == EINTR; ++tries) {}
    if (pid < 0) {
        error = std::string("could not open a pty: ") + std::strerror(errno);
        for (int f : begun) if (f >= 0) close(f);
        return nullptr;
    }
    if (pid == 0) {
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        for (int s : {SIGHUP, SIGINT, SIGQUIT, SIGPIPE, SIGCHLD, SIGTERM, SIGALRM, SIGTSTP, SIGTTIN, SIGTTOU})
            signal(s, SIG_DFL);
        for (int i = 3; i < 1024; ++i) if (i != begun[1]) close(i);
        if (!o.cwd.empty() && chdir(o.cwd.c_str()) != 0) {
            // Fall through: starting in the wrong folder beats not starting.
        }
        for (int tries = 0; tries < 100 && execve(o.program.c_str(), argv.data(), envp.data()) < 0 && errno == EINTR; ++tries) {}
        // Said through the pipe: what is printed right before the end may get lost, as on macOS.
        const int why = errno;
        signal(SIGPIPE, SIG_IGN);
        if (begun[1] >= 0 && ::write(begun[1], &why, sizeof why) == ssize_t(sizeof why)) _exit(127);
        const char *msg = "axeTerm: could not start ";
        (void)!::write(2, msg, strlen(msg));
        (void)!::write(2, o.program.c_str(), o.program.size());
        (void)!::write(2, "\r\n", 2);
        _exit(127);
    }

    if (begun[0] >= 0) {
        close(begun[1]);
        pollfd p{begun[0], POLLIN, 0};
        int why = 0;
        // a millisecond, usually; a disk that hangs does not hold us up for long
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
        int ready = -1;
        do { // a signal, as when another program ends, is no reason to go on
            ready = poll(&p, 1, int(std::max<long long>(0, std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count())));
        } while (ready < 0 && errno == EINTR);
        const bool failed = ready > 0 && ::read(begun[0], &why, sizeof why) == ssize_t(sizeof why);
        close(begun[0]);
        if (failed) {
            error = "axeTerm: could not start " + o.program + ": " + std::strerror(why);
            close(master);
            while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
            return nullptr;
        }
        // Linux closes it a moment before the new name shows. Two milliseconds at most: the program may be another axeTerm.
        const std::string own = processName(getpid());
        for (int i = 0; ready > 0 && i < 20 && processName(pid) == own; ++i) usleep(100);
    }
    fcntl(master, F_SETFD, FD_CLOEXEC);
    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
#ifdef IUTF8
    termios t{};
    if (tcgetattr(master, &t) == 0) {
        t.c_iflag |= IUTF8;
        tcsetattr(master, TCSANOW, &t);
    }
#endif

    std::unique_ptr<Pty> p(new Pty);
    p->m_fd = master;
    p->m_pid = pid;
    p->m_shared = std::make_shared<Shared>();
    p->m_shared->onExit = std::move(onExit);
    try {
        std::thread([shared = p->m_shared, pid] {
            int status = 0;
            // Wait without reaping first, so the pid cannot be recycled while the
            // destructor is deciding whether to signal it.
            siginfo_t info{};
            while (waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOWAIT) < 0 && errno == EINTR) {}
            std::lock_guard<std::mutex> g(shared->lock);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            shared->reaped = true;
            const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            if (shared->onExit) shared->onExit(code);
        }).detach();
    } catch (const std::system_error &e) { // this program was the last that there was room for
        kill(pid, SIGKILL);
        while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        p->m_shared->reaped = true;
        error = "axeTerm: could not start " + o.program + ": " + e.code().message();
        return nullptr;
    }
    return p;
}

// Returns once a process that is not our child has ended.
static void waitForStranger(pid_t pid)
{
#ifdef __APPLE__
    const int q = kqueue();
    struct kevent e;
    EV_SET(&e, pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, nullptr);
    if (q >= 0 && kevent(q, &e, 1, nullptr, 0, nullptr) == 0)
        while (kevent(q, nullptr, 0, &e, 1, nullptr) < 0 && errno == EINTR) {}
    if (q >= 0) close(q);
#else
    const int fd = int(syscall(SYS_pidfd_open, pid, 0));
    if (fd < 0) {
        while (errno != ESRCH && kill(pid, 0) == 0) usleep(500000); // a kernel before 5.3
        return;
    }
    pollfd p{fd, POLLIN, 0};
    while (poll(&p, 1, -1) < 0 && errno == EINTR) {}
    close(fd);
#endif
}

std::unique_ptr<Pty> Pty::adopt(int fd, pid_t pid, std::function<void(int)> onExit)
{
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    std::unique_ptr<Pty> p(new Pty);
    p->m_fd = fd;
    p->m_pid = pid;
    p->m_shared = std::make_shared<Shared>();
    p->m_shared->onExit = std::move(onExit);
    try {
        std::thread([shared = p->m_shared, pid] {
            waitForStranger(pid);
            std::lock_guard<std::mutex> g(shared->lock);
            shared->reaped = true;
            if (shared->onExit) shared->onExit(-1);
        }).detach();
    } catch (const std::system_error &) {} // no room for it: then only its end goes unnoticed
    return p;
}

Pty::~Pty()
{
    {
        std::lock_guard<std::mutex> g(m_shared->lock);
        m_shared->onExit = nullptr;
        if (!m_shared->reaped) kill(-m_pid, SIGHUP);
    }
    if (m_fd >= 0) close(m_fd);
}

ssize_t Pty::read(char *buf, size_t len)
{
    for (;;) {
        const ssize_t n = ::read(m_fd, buf, len);
        if (n >= 0) return n;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return -1;
        return 0; // EIO: every slave descriptor is closed
    }
}

ssize_t Pty::write(const char *buf, size_t len)
{
    for (;;) {
        const ssize_t n = ::write(m_fd, buf, len);
        if (n >= 0) return n;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        return -1;
    }
}

void Pty::resize(int cols, int rows, int widthPx, int heightPx)
{
    winsize ws{};
    ws.ws_col = static_cast<unsigned short>(cols);
    ws.ws_row = static_cast<unsigned short>(rows);
    ws.ws_xpixel = static_cast<unsigned short>(widthPx);
    ws.ws_ypixel = static_cast<unsigned short>(heightPx);
    ioctl(m_fd, TIOCSWINSZ, &ws);
}

pid_t Pty::foregroundPid() const { return tcgetpgrp(m_fd); }

std::string Pty::processName(pid_t pid)
{
    if (pid <= 0) return {};
#ifdef __APPLE__
    char name[2 * MAXCOMLEN + 1] = {};
    return proc_name(pid, name, sizeof name) > 0 ? name : std::string();
#else
    std::ifstream f("/proc/" + std::to_string(pid) + "/comm");
    std::string s;
    std::getline(f, s);
    return s;
#endif
}

#ifndef __APPLE__
struct Seen { char state = 0; int parent = -1, group = -1, front = -1; };
static Seen look(pid_t pid)
{
    std::ifstream f("/proc/" + std::to_string(pid) + "/stat");
    std::string s; // with getline: an iterator over the file throws when the process ends before it is read
    std::getline(f, s, '\0');
    const size_t at = s.rfind(')'); // the name before it may hold anything
    Seen r;
    if (at == std::string::npos || sscanf(s.c_str() + at + 1, " %c %d %d %*d %*d %d", &r.state, &r.parent, &r.group, &r.front) != 4) return {};
    return r;
}

static std::vector<pid_t> everybody()
{
    std::vector<pid_t> l;
    DIR *d = opendir("/proc");
    if (!d) return l;
    while (const dirent *e = readdir(d)) if (const pid_t pid = atoi(e->d_name); pid > 0) l.push_back(pid);
    closedir(d);
    return l;
}
#endif

static std::vector<pid_t> childrenOf(pid_t pid)
{
    std::vector<pid_t> l;
#ifdef __APPLE__
    pid_t all[512];
    const int n = proc_listpids(PROC_PPID_ONLY, uint32_t(pid), all, sizeof all) / int(sizeof(pid_t));
    for (int i = 0; i < n; ++i) if (all[i] > 0) l.push_back(all[i]);
#else
    for (const pid_t one : everybody()) if (const Seen s = look(one); s.parent == pid && s.state != 'Z') l.push_back(one);
#endif
    return l;
}

std::vector<std::string> Pty::commandLine(pid_t pid)
{
    std::vector<std::string> l;
    if (pid <= 0) return l;
#ifdef __APPLE__
    int which[] = {CTL_KERN, KERN_PROCARGS2, pid}, count = 0;
    size_t size = 0;
    if (sysctl(which, 3, nullptr, &size, nullptr, 0) || size <= sizeof count) return l;
    std::string all(size, '\0'); // how many there are, the file, some zeros, then each with a zero behind it
    if (sysctl(which, 3, all.data(), &size, nullptr, 0) || size <= sizeof count) return l;
    all.resize(size);
    memcpy(&count, all.data(), sizeof count);
    size_t at = all.find('\0', sizeof count);
    at = at == std::string::npos ? at : all.find_first_not_of('\0', at);
    for (; count > 0 && at != std::string::npos && at < all.size(); --count) {
        const size_t end = all.find('\0', at);
        l.push_back(all.substr(at, end == std::string::npos ? end : end - at));
        at = end == std::string::npos ? end : end + 1;
    }
#else
    std::ifstream f("/proc/" + std::to_string(pid) + "/cmdline");
    for (std::string a; std::getline(f, a, '\0');) l.push_back(a);
#endif
    return l;
}

pid_t Pty::inside(pid_t pid)
{
    const auto line = commandLine(pid);
    if (line.size() < 3 || line[1] != "-c") return pid;
    static std::unordered_map<pid_t, pid_t> found; // see jobName()
#ifndef __APPLE__
    if (const auto it = found.find(pid); it != found.end())
        if (const Seen s = look(it->second); s.parent == pid && s.state != 'Z') return it->second;
#endif
    const auto children = childrenOf(pid);
    if (children.size() != 1) return pid; // it does more than that
    if (found.size() > 50) found.clear();
    return found[pid] = children[0];
}

// Those who do not listen to this one stay when their terminal goes.
static bool ignoresHangup(pid_t pid)
{
#ifdef __APPLE__
    kinfo_proc p{};
    size_t n = sizeof p;
    int which[] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, pid};
    return sysctl(which, 4, &p, &n, nullptr, 0) == 0 && n && (p.kp_proc.p_sigignore & sigmask(SIGHUP));
#else
    std::ifstream f("/proc/" + std::to_string(pid) + "/status");
    for (std::string l; std::getline(f, l);)
        if (l.rfind("SigIgn:", 0) == 0) return strtoull(l.c_str() + 7, nullptr, 16) & (1ull << (SIGHUP - 1));
    return false;
#endif
}

pid_t Pty::foregroundOf(pid_t pid)
{
    if (pid <= 0) return -1;
#ifdef __APPLE__
    proc_bsdinfo info{};
    return proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof info) > 0 ? pid_t(info.e_tpgid) : -1;
#else
    return look(pid).front;
#endif
}

std::string Pty::jobName(pid_t group)
{
    if (group <= 0) return {};
#ifdef __APPLE__
    if (std::string s = processName(group); !s.empty()) return s;
    pid_t all[256];
    const int n = proc_listpids(PROC_PGRP_ONLY, uint32_t(group), all, sizeof all) / int(sizeof(pid_t));
    pid_t last = 0;
    for (int i = 0; i < n; ++i) last = std::max(last, all[i]);
    return processName(last);
#else
    if (std::string s = processName(group); !s.empty() && look(group).state != 'Z') return s;
    static std::unordered_map<pid_t, pid_t> found; // from last time, or this would go through all processes again and again
    if (const auto it = found.find(group); it != found.end()) {
        if (const Seen s = look(it->second); s.group == group && s.state != 'Z') return processName(it->second);
        found.erase(it);
    }
    pid_t last = 0; // the end of the pipe is what one sees
    for (const pid_t pid : everybody()) if (pid > last) if (const Seen s = look(pid); s.group == group && s.state != 'Z') last = pid;
    if (!last) return {};
    if (found.size() > 50) found.clear();
    found[group] = last;
    return processName(last);
#endif
}

std::vector<Pty::Job> Pty::jobsOf(pid_t shell)
{
    std::vector<Job> jobs;
    if (shell <= 0) return jobs;
    const auto add = [&](pid_t pid, pid_t group, bool stopped) {
        const auto known = std::find_if(jobs.begin(), jobs.end(), [&](const Job &j) { return j.group == group; });
        if (known != jobs.end()) known->stopped = known->stopped && stopped;
        else if (!ignoresHangup(pid)) jobs.push_back({group, {}, stopped});
    };
#ifdef __APPLE__
    proc_bsdinfo self{}, p{};
    if (proc_pidinfo(shell, PROC_PIDTBSDINFO, 0, &self, sizeof self) <= 0) return jobs;
    for (const pid_t pid : childrenOf(shell))
        if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &p, sizeof p) > 0 && p.pbi_status != SZOMB && p.pbi_pgid != self.pbi_pgid && p.pbi_pgid != self.e_tpgid)
            add(pid, pid_t(p.pbi_pgid), p.pbi_status == SSTOP);
#else
    const Seen self = look(shell);
    for (const pid_t pid : everybody()) // one look at each: with a second one, what ended in between would still count
        if (const Seen s = look(pid); s.parent == shell && s.state != 'Z' && s.group > 0 && s.group != self.group && s.group != self.front) add(pid, s.group, s.state == 'T');
#endif
    for (Job &j : jobs) j.name = jobName(j.group);
    std::erase_if(jobs, [](const Job &j) { return j.name.empty(); }); // ended meanwhile
    return jobs;
}

std::string Pty::processCwd(pid_t pid)
{
    if (pid <= 0) return {};
#ifdef __APPLE__
    proc_vnodepathinfo info{};
    if (proc_pidinfo(pid, PROC_PIDVNODEPATHINFO, 0, &info, sizeof info) <= 0) return {};
    return info.pvi_cdir.vip_path;
#else
    char buf[PATH_MAX];
    const ssize_t n = readlink(("/proc/" + std::to_string(pid) + "/cwd").c_str(), buf, sizeof buf);
    return n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string();
#endif
}
