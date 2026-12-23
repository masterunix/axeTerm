// axectl - talks to the axeTerm around it. GPL-3.0-or-later.
// Deliberately without Qt: agents call it for every step they take, and it has
// to be gone again within a millisecond or two.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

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
          "  axectl hook claude         for Claude Code: takes an event from the standard input\n\n"
          "With \"api = true\" in the configuration:\n"
          "  axectl list                every pane, as JSON\n"
          "  axectl text [pane]         what is in a pane\n"
          "  axectl send text [pane]    types into a pane\n"
          "  axectl action name         runs an action, such as split_right\n"
          "  axectl events              prints what happens, one JSON object per line\n"
          "  axectl call method json    anything else in docs/plugins.md\n", stderr);
    return 2;
}

int main(int argc, char **argv)
{
    const std::string what = argc > 1 ? argv[1] : "";
    const auto arg = [&](int i) { return argc > i ? std::string(argv[i]) : std::string(); };
    const char *env = getenv("AXETERM_PANE"), *sock = getenv("AXETERM_SOCKET"), *run = getenv("XDG_RUNTIME_DIR");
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
    const std::string request = "{\"id\":1,\"method\":" + quote(method) + ",\"params\":"
        + (what == "call" && argc > 3 ? arg(3) : "{" + params + "}") + "}\n";

    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    const std::string path = sock ? sock : std::string(run ? run : "/tmp") + "/axeterm.sock";
    if (path.size() >= sizeof a.sun_path) return hook ? 0 : 1;
    memcpy(a.sun_path, path.c_str(), path.size() + 1);
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    const timeval limit{hook ? 0 : 5, hook ? 400000 : 0}; // never hold up an agent
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit);
    if (what != "events") setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    if (fd < 0 || connect(fd, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0) {
        if (!hook) fprintf(stderr, "axectl: axeTerm is not running\n");
        return hook ? 0 : 1;
    }
    for (size_t at = 0; at < request.size();) {
        const ssize_t n = send(fd, request.data() + at, request.size() - at,
#ifdef MSG_NOSIGNAL
                               MSG_NOSIGNAL
#else
                               0
#endif
        );
        if (n <= 0) return hook ? 0 : 1;
        at += size_t(n);
    }
    // Waiting for the answer keeps events in order. Hooks stay silent whatever it
    // is: what they print would end up in the conversation.
    std::string got;
    char buf[65536];
    for (ssize_t n; (n = recv(fd, buf, sizeof buf, 0)) > 0;) {
        if (what == "events") { fwrite(buf, 1, size_t(n), stdout); fflush(stdout); continue; }
        got.append(buf, size_t(n));
        if (got.find('\n') != std::string::npos) break;
    }
    if (hook) return 0;
    const bool failed = got.empty() || got.find("\"error\":") < got.find("\"result\":");
    if (failed || what == "list" || what == "text" || what == "call") fputs(got.c_str(), failed ? stderr : stdout);
    return failed ? 1 : 0;
}
