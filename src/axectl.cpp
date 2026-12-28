// axectl - talks to the axeTerm around it. GPL-3.0-or-later.
// Deliberately without Qt: agents call it for every step they take, and it has
// to be gone again within a millisecond or two.
#include <dirent.h>
#include <pwd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <cerrno>
#include <csignal>
#include <ctime>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include <vector>
#include <map>
#include <sys/stat.h>
#include "keep.h"
#include "remote.h" // kRemote: resources/remote.sh

static std::string quote(const std::string &s)
{
    std::string o = "\"";
    for (const unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += char(c); }
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += char(c);
    }
    return o + '"';
}

static int usage()
{
    fputs("axectl - talks to the axeTerm it runs in\n\n"
          "  axectl status working|waiting|done|failed|idle|none [text]   what a tool in this pane is up to\n"
          "  axectl title [text]        names the tab; without text it is automatic again\n"
          "  axectl badge [text]        large faint text in the corner\n"
          "  axectl color [#rrggbb]     color of the tab\n"
          "  axectl notify title [body]\n"
          "  axectl hook claude         for Claude Code: takes an event from the standard input\n"
          "  axectl ssh ...             ssh with prompt marks, folders and reconnecting\n\n"
          "With \"api = true\" in the configuration:\n"
          "  axectl list                every pane, as JSON\n"
          "  axectl text [pane]         what is in a pane\n"
          "  axectl send text [pane]    types into a pane\n"
          "  axectl action name         runs an action, such as split_right\n"
          "  axectl events              prints what happens, one JSON object per line\n"
          "  axectl call method json    anything else in docs/plugins.md\n", stderr);
    return 2;
}

// Where axeTerm listens: what QStandardPaths::RuntimeLocation says there.
static std::string socketPath()
{
    if (const char *s = getenv("AXETERM_SOCKET"); s && *s) return s;
#ifdef __APPLE__
    const char *home = getenv("HOME");
    return std::string(home ? home : "") + "/Library/Application Support/axeterm.sock";
#else
    struct stat st{};
    if (const char *run = getenv("XDG_RUNTIME_DIR"); run && *run && stat(run, &st) == 0 && S_ISDIR(st.st_mode)) return std::string(run) + "/axeterm.sock";
    const char *t = getenv("TMPDIR");
    std::string tmp = t && *t ? t : "/tmp";
    while (tmp.size() > 1 && tmp.back() == '/') tmp.pop_back();
    const passwd *me = getpwuid(geteuid());
    return tmp + "/runtime-" + (me ? me->pw_name : "") + "/axeterm.sock";
#endif
}

// The process at the other end
static long peer(int fd)
{
#ifdef __APPLE__
    pid_t pid = 0;
    socklen_t n = sizeof pid;
    return getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &pid, &n) == 0 ? pid : 0;
#else
    ucred other{};
    socklen_t n = sizeof other;
    return getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &other, &n) == 0 ? other.pid : 0;
#endif
}

// One question to one axeTerm. The connection stays open, for events; -1 if nobody is there, or one of those that were asked already.
static int ask(const std::string &path, const std::string &request, const timeval &limit, std::string &got, std::vector<long> *asked = nullptr)
{
    got.clear();
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (path.size() >= sizeof a.sun_path) return -1;
    memcpy(a.sun_path, path.c_str(), path.size() + 1);
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    if (connect(fd, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0) { close(fd); return -1; }
    if (asked) {
        const long who = peer(fd);
        for (const long p : *asked) if (p == who) { close(fd); return -1; }
        asked->push_back(who);
    }
    for (size_t at = 0; at < request.size();) {
        const ssize_t n = send(fd, request.data() + at, request.size() - at,
#ifdef MSG_NOSIGNAL
                               MSG_NOSIGNAL
#else
                               0
#endif
        );
        if (n <= 0) return fd;
        at += size_t(n);
    }
    char buf[65536];
    for (ssize_t n; (n = recv(fd, buf, sizeof buf, 0)) > 0;) {
        got.append(buf, size_t(n));
        if (got.find('\n') != std::string::npos) break;
    }
    return fd;
}

// Where other axeTerms listen
static std::vector<std::string> neighbors(const std::string &first)
{
    const size_t slash = first.rfind('/');
    if (slash == std::string::npos) return {};
    const std::string folder = first.substr(0, slash + 1);
    std::string base = first.substr(slash + 1);
    if (const size_t dash = base.rfind('-'); dash != std::string::npos && dash + 1 < base.size() && base.find_first_not_of("0123456789", dash + 1) == std::string::npos) base.resize(dash);
    std::vector<std::string> others;
    if (DIR *d = opendir(folder.c_str())) {
        while (const dirent *e = readdir(d)) {
            const std::string n = e->d_name;
            if ((n == base || n.rfind(base + '-', 0) == 0) && folder + n != first) others.push_back(folder + n);
        }
        closedir(d);
    }
    return others;
}

// What runs in a pane survives its axeTerm, and still knows the socket of that one. Another axeTerm may
// answer there by now, or none, while the pane belongs to a third: so ask around.
static int reach(const std::string &request, const timeval &limit, std::string &got)
{
    const std::string first = socketPath();
    const auto stranger = [](const std::string &answer) { return answer.rfind("{\"error\":\"no such pane\"", 0) == 0; };
    int fd = ask(first, request, limit, got);
    if (fd >= 0 && !stranger(got)) return fd;
    for (const std::string &o : neighbors(first)) {
        std::string answer;
        const int other = ask(o, request, limit, answer);
        if (other < 0) continue;
        if (stranger(answer)) { close(other); continue; }
        if (fd >= 0) close(fd);
        got = answer;
        return other;
    }
    return fd;
}

// Windows are often an axeTerm each: the panes of all of them, after those of the first that has answered.
static void listOthers(long process, const timeval &limit, std::string &got)
{
    static const std::string begin = "{\"id\":1,\"result\":{\"panes\":[", end = "]}}";
    const auto panes = [](std::string answer) {
        while (!answer.empty() && answer.back() == '\n') answer.pop_back();
        const bool fits = answer.rfind(begin, 0) == 0 && answer.size() >= begin.size() + end.size() && answer.compare(answer.size() - end.size(), end.size(), end) == 0;
        return fits ? answer.substr(begin.size(), answer.size() - begin.size() - end.size()) : std::string();
    };
    std::string all = panes(got), answer;
    if (all.empty()) return; // not allowed, or not an answer we know
    std::vector<long> asked{process}; // one may have several addresses
    for (const std::string &o : neighbors(socketPath())) {
        const int fd = ask(o, "{\"id\":1,\"method\":\"list\",\"params\":{}}\n", limit, answer, &asked);
        if (fd < 0) continue;
        close(fd);
        if (const std::string more = panes(answer); !more.empty()) all += "," + more;
    }
    got = begin + all + end + "\n";
}

// Sends one request; ssh does not care about the answer beyond its arrival.
static void tell(const std::string &method, const std::string &params)
{
    if (!getenv("AXETERM_SOCKET")) return;
    std::string got;
    const int fd = reach("{\"id\":1,\"method\":" + quote(method) + ",\"params\":{" + params + "}}\n", timeval{0, 400000}, got);
    if (fd >= 0) close(fd);
}

static std::string shellQuote(const std::string &s)
{
    std::string o = "'";
    for (const char c : s) { if (c == '\'') o += "'\\''"; else o += c; }
    return o + "'";
}

static std::string output(const std::vector<std::string> &args)
{
    int p[2];
    if (pipe(p) != 0) return {};
    const pid_t pid = fork();
    if (pid == 0) {
        dup2(p[1], 1);
        close(p[0]);
        close(p[1]);
        std::vector<char *> v;
        for (auto &a : args) v.push_back(const_cast<char *>(a.c_str()));
        v.push_back(nullptr);
        execvp(v[0], v.data());
        _exit(127);
    }
    close(p[1]);
    std::string out;
    char b[4096];
    for (ssize_t n; (n = read(p[0], b, sizeof b)) > 0;) out.append(b, size_t(n));
    close(p[0]);
    waitpid(pid, nullptr, 0);
    return out;
}

// ssh as always, except that an interactive login brings along what axeTerm needs
// to know about prompts and folders. Nothing stays behind on the server.
static int ssh(std::vector<std::string> args)
{
    std::string dir;
    if (args.size() > 1 && args[0] == "--axe-dir") { dir = args[1]; args.erase(args.begin(), args.begin() + 2); }
    static const std::string takesValue = "BbcDEeFIiJLlmOoPpQRSWw", notALogin = "GNOQTVWfns";
    size_t host = args.size();
    bool login = isatty(0) && isatty(1) && getenv("AXETERM_PANE");
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string &a = args[i];
        if (a.size() < 2 || a[0] != '-') { host = i; break; }
        for (size_t k = 1; k < a.size(); ++k) {
            if (notALogin.find(a[k]) != std::string::npos) login = false;
            if (takesValue.find(a[k]) == std::string::npos) continue;
            if (k + 1 == a.size()) ++i; // its value is the next word
            break;
        }
    }
    std::vector<std::string> run{"ssh"};
    if (!login || host + 1 != args.size()) { // a command, a tunnel, a file copy: none of our business
        run.insert(run.end(), args.begin(), args.end());
        std::vector<char *> v;
        for (auto &a : run) v.push_back(const_cast<char *>(a.c_str()));
        v.push_back(nullptr);
        execvp("ssh", v.data());
        perror("ssh");
        return 127;
    }
    // One connection for everything to this server, unless the user has their own way of sharing.
    std::vector<std::string> query{"ssh", "-G"};
    query.insert(query.end(), args.begin(), args.end());
    const std::string conf = output(query);
    const char *runDir = getenv("XDG_RUNTIME_DIR");
    const bool shared = conf.find("\ncontrolpath ") != std::string::npos && conf.find("\ncontrolpath none") == std::string::npos;
    // ssh gives up altogether when the path of the socket gets too long.
    if (!shared && runDir && strlen(runDir) + strlen("/axeterm-ssh-") + 40 + 17 < sizeof(sockaddr_un::sun_path)) for (const std::string &o : {std::string("ControlMaster=auto"), std::string("ControlPath=") + runDir + "/axeterm-ssh-%C", std::string("ControlPersist=60")}) { run.push_back("-o"); run.push_back(o); }
    if (conf.find("\nrequesttty ") == std::string::npos || conf.find("\nrequesttty auto") != std::string::npos) run.push_back("-t");
    run.insert(run.end(), args.begin(), args.end());
    const bool own = conf.find("\nremotecommand ") != std::string::npos && conf.find("\nremotecommand none") == std::string::npos;
    if (!own) run.push_back("exec sh -c " + shellQuote(kRemote) + " axeterm " + shellQuote(dir));

    std::string list;
    for (const auto &a : args) list += (list.empty() ? "" : ",") + quote(a);
    const std::string pane = "\"pane\":" + quote(getenv("AXETERM_PANE"));
    for (;;) {
        tell("ssh", pane + ",\"host\":" + quote(args[host]) + ",\"args\":[" + list + "]");
        const time_t began = time(nullptr);
        const pid_t pid = fork();
        if (pid == 0) {
            std::vector<char *> v;
            for (auto &a : run) v.push_back(const_cast<char *>(a.c_str()));
            v.push_back(nullptr);
            execvp("ssh", v.data());
            perror("ssh");
            _exit(127);
        }
        void (*was2[2])(int) = {signal(SIGINT, SIG_IGN), signal(SIGQUIT, SIG_IGN)}; // for ssh, not for us
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        signal(SIGINT, was2[0]); // the next ssh would inherit it
        signal(SIGQUIT, was2[1]);
        tell("ssh", pane + ",\"host\":\"\"");
        const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        if (code != 255 || time(nullptr) - began < 5) return code; // ended, or never got there
        printf("\r\n\033[0;1mThe connection to %s was lost.\033[0m Enter connects again, q ends.\r\n", args[host].c_str());
        fflush(stdout);
        termios was{}, raw{};
        tcgetattr(0, &was);
        raw = was;
        raw.c_lflag &= tcflag_t(~(ICANON | ECHO | ISIG)); // Ctrl+C is an answer, too
        tcsetattr(0, TCSANOW, &raw);
        char c = 0;
        while (read(0, &c, 1) == 1 && c != '\n' && c != '\r' && c != 'q' && c != 3) {}
        tcsetattr(0, TCSANOW, &was);
        if (c != '\n' && c != '\r') return code;
    }
}

// Is there still a desktop to open a window on?
static bool desktop()
{
    const char *on = getenv("QT_QPA_PLATFORM"), *way = getenv("WAYLAND_DISPLAY"), *run = getenv("XDG_RUNTIME_DIR");
    if (on && strncmp(on, "offscreen", 9) == 0) return true;
    if (!way || !*way) return getenv("DISPLAY") != nullptr;
    const std::string path = *way == '/' ? way : std::string(run ? run : "") + '/' + way;
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (path.size() >= sizeof a.sun_path) return false;
    memcpy(a.sun_path, path.c_str(), path.size() + 1);
    const int s = socket(AF_UNIX, SOCK_STREAM, 0);
    const bool there = s >= 0 && connect(s, reinterpret_cast<sockaddr *>(&a), sizeof a) == 0;
    if (s >= 0) close(s);
    return there;
}

// Another axeTerm in place of the one that has crashed, as if it had been started like that one
static void startAgain(const std::vector<std::string> &line, mode_t mask)
{
    const pid_t pid = fork();
    if (pid == 0) {
        setsid();
        if (fork() != 0) _exit(0);
        for (int s : {SIGHUP, SIGINT, SIGQUIT, SIGPIPE}) signal(s, SIG_DFL); // what is ignored stays so in everything that starts there
        umask(mask);
        for (int i = 3; i < 1024; ++i) close(i);
        std::vector<char *> v;
        for (const std::string &a : line) v.push_back(const_cast<char *>(a.c_str()));
        v.push_back(nullptr);
        execv(v[0], v.data());
        _exit(127);
    }
    while (pid > 0 && waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
}

// Holds a second handle on every terminal of the axeTerm that started it (its end of the socket is
// descriptor 3). Should axeTerm crash, what runs in them goes on, and the next axeTerm fetches them at path.
// again: how to start that one. Nobody waits for it if the last one has not lived for long: it might crash at once, for ever.
static int keep(const std::string &path, const std::vector<std::string> &again)
{
    const time_t born = time(nullptr);
    for (int s : {SIGHUP, SIGINT, SIGQUIT, SIGPIPE}) signal(s, SIG_IGN);
    struct Held { int fd; int32_t pid; };
    std::map<std::string, Held> held;
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof a.sun_path) return 1;
    memcpy(a.sun_path, path.c_str(), path.size() + 1);
    const int door = socket(AF_UNIX, SOCK_STREAM, 0);
    unlink(path.c_str());
    const mode_t mask = umask(077);
    if (door < 0 || bind(door, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0 || listen(door, 4) != 0) return 1;
    struct stat mine{};
    stat(path.c_str(), &mine);

    KeepMessage m;
    int fd = -1;
    const auto letGo = [&](const std::string &id) {
        const auto it = held.find(id);
        if (it != held.end()) { close(it->second.fd); held.erase(it); }
    };
    bool well = false, meant = false;
    while (!well && !meant && keepReceive(3, m, &fd)) {
        if (m.op == 'a' && fd >= 0) { letGo(m.id); held[m.id] = {fd, m.pid}; }
        else if (fd >= 0) close(fd);
        if (m.op == 'd') letGo(m.id);
        if (m.op == 'c') { m.pid = int32_t(held.size()); keepSend(3, m); }
        well = m.op == 'q';
        meant = m.op == 'r';
    }
    close(3);
    const char *soon = getenv("AXETERM_KEEP_SOON"); // for the tests
    int wait = !well && !meant && !again.empty() && time(nullptr) - born >= (soon ? 0 : 30) ? 1000 : -1;
    // Nobody reads them until somebody comes: a program that prints a lot waits, as with iTerm2's servers.
    while (!well && !held.empty()) {
        std::vector<pollfd> p{{door, POLLIN, 0}};
        std::vector<std::string> ids;
        for (const auto &[id, h] : held) { p.push_back({h.fd, 0, 0}); ids.push_back(id); }
        const int n = poll(p.data(), nfds_t(p.size()), wait);
        if (n < 0) { if (errno == EINTR) continue; break; }
        if (n == 0) { wait = -1; if (desktop()) startAgain(again, mask); continue; }
        for (size_t i = 1; i < p.size(); ++i) if (p[i].revents & (POLLHUP | POLLERR | POLLNVAL)) letGo(ids[i - 1]); // ended by itself
        if (!(p[0].revents & POLLIN)) continue;
        const int c = accept(door, nullptr, nullptr);
        if (c < 0) continue;
        const timeval limit{10, 0};
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
        bool ok = true;
        for (const auto &[id, h] : held) {
            KeepMessage out;
            out.op = 'a';
            strncpy(out.id, id.c_str(), sizeof out.id - 1);
            out.pid = h.pid;
            ok = ok && keepSend(c, out, h.fd);
        }
        KeepMessage end;
        end.op = 'e';
        well = ok && keepSend(c, end) && keepReceive(c, m, &fd) && m.op == 'k';
        close(c);
    }
    if (struct stat now{}; stat(path.c_str(), &now) == 0 && now.st_ino == mine.st_ino && now.st_dev == mine.st_dev) unlink(path.c_str()); // not that of one that came after
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 2 && std::string(argv[1]) == "keep") return keep(argv[2], std::vector<std::string>(argv + 3, argv + argc));
    if (argc > 1 && std::string(argv[1]) == "ssh") return ssh(std::vector<std::string>(argv + 2, argv + argc));
    const std::string what = argc > 1 ? argv[1] : "";
    const auto arg = [&](int i) { return argc > i ? std::string(argv[i]) : std::string(); };
    const char *env = getenv("AXETERM_PANE");
    const std::string here = env ? env : "";
    const bool hook = what == "hook";
    if (hook && here.empty()) return 0; // Claude runs somewhere else: none of our business

    std::string method = what, params;
    const auto pane = [&](const std::string &id) { return "\"pane\":" + quote(id.empty() ? here : id); };
    if (hook) {
        std::string event;
        char buf[65536];
        for (ssize_t n; (n = read(0, buf, sizeof buf)) > 0;) event.append(buf, size_t(n));
        for (char &c : event) if (c == '\n' || c == '\r') c = ' '; // only between tokens, by the rules of JSON
        if (event.empty()) return 0;
        params = pane("") + ",\"agent\":" + quote(arg(2).empty() ? "claude" : arg(2)) + ",\"event\":" + event;
    }
    else if (what == "status" && argc > 2) params = pane("") + ",\"state\":" + quote(arg(2)) + ",\"text\":" + quote(arg(3));
    else if (what == "title" || what == "badge") params = pane("") + ",\"text\":" + quote(arg(2));
    else if (what == "color") { method = "tab_color"; params = pane("") + ",\"text\":" + quote(arg(2)); }
    else if (what == "notify" && argc > 2) params = pane("") + ",\"title\":" + quote(arg(2)) + ",\"body\":" + quote(arg(3));
    else if (what == "list") params = "";
    else if (what == "text") params = pane(arg(2));
    else if (what == "send" && argc > 2) params = pane(arg(3)) + ",\"text\":" + quote(arg(2));
    else if (what == "action" && argc > 2) params = "\"action\":" + quote(arg(2)) + (here.empty() ? "" : "," + pane(""));
    else if (what == "events") method = "subscribe";
    else if (what == "call" && argc > 2) method = arg(2);
    else return usage();
    std::string given = arg(3);
    for (char &c : given) if (c == '\n' || c == '\r') c = ' '; // a request is one line
    const std::string request = "{\"id\":1,\"method\":" + quote(method) + ",\"params\":"
        + (what == "call" && argc > 3 ? given : "{" + params + "}") + "}\n";

    const timeval limit{hook ? 0 : 5, hook ? 400000 : 0}; // never hold up an agent
    // Waiting for the answer keeps events in order. Hooks stay silent whatever it
    // is: what they print would end up in the conversation.
    std::string got;
    char buf[65536];
    const int fd = reach(request, limit, got);
    if (fd < 0 && !hook) fprintf(stderr, "axectl: axeTerm is not running\n");
    if (fd < 0) return hook ? 0 : 1;
    if (hook) return 0;
    if (const size_t nl = got.find('\n'); what == "events" && nl != std::string::npos && got.find("\"error\":") > nl) {
        // Let in. From now on it may take any time, and the first events may have come with the answer.
        const timeval ever{0, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &ever, sizeof ever);
        fwrite(got.data(), 1, got.size(), stdout);
        fflush(stdout);
        for (ssize_t n; (n = recv(fd, buf, sizeof buf, 0)) > 0;) { fwrite(buf, 1, size_t(n), stdout); fflush(stdout); }
        return 0;
    }
    if (what == "list") listOthers(peer(fd), timeval{1, 0}, got);
    const bool failed = got.empty() || got.find("\"error\":") < got.find("\"result\":");
    if (failed || what == "list" || what == "text" || what == "call") fputs(got.c_str(), failed ? stderr : stdout);
    return failed ? 1 : 0;
}
