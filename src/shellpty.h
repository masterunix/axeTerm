// axeTerm - pseudo terminal, POSIX (Linux and macOS). GPL-3.0-or-later.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <sys/types.h>
#include <vector>

struct PtyOptions {
    std::string program;             // absolute path
    std::vector<std::string> argv;   // includes argv[0]
    std::vector<std::string> env;    // KEY=VALUE
    std::string cwd;
    int cols = 80, rows = 24, widthPx = 0, heightPx = 0;
};

// Owns the master side of a pty and the child running on it. Deliberately free
// of Qt so that it can be compile-checked for other targets on its own.
class Pty {
public:
    // onExit is called from a helper thread, never after the Pty is destroyed.
    static std::unique_ptr<Pty> spawn(const PtyOptions &o, std::function<void(int)> onExit, std::string &error);
    // One that runs already, handed over by "axectl keep". It is not our child, so its exit code stays unknown: -1.
    static std::unique_ptr<Pty> adopt(int fd, pid_t pid, std::function<void(int)> onExit);
    ~Pty();
    int fd() const { return m_fd; }
    pid_t pid() const { return m_pid; }
    // Bytes read, 0 at end of file, -1 when nothing is available right now.
    ssize_t read(char *buf, size_t len);
    // Bytes accepted (possibly 0), or -1 on a fatal error.
    ssize_t write(const char *buf, size_t len);
    void resize(int cols, int rows, int widthPx, int heightPx);
    pid_t foregroundPid() const;
    static std::string processName(pid_t pid);
    static pid_t foregroundOf(pid_t pid);      // what is in front of the terminal that this one belongs to: a group, called by its first process
    static std::string jobName(pid_t group);   // in "a | b" the first has often ended while the other goes on
    struct Job { pid_t group; std::string name; bool stopped; };
    // What a shell has besides that: suspended, or in the background. Not what goes on without a terminal, as after nohup.
    static std::vector<Job> jobsOf(pid_t shell);
    static std::string processCwd(pid_t pid);
    static std::vector<std::string> commandLine(pid_t pid);
    // "sh -c program" is about the program. Most shells step aside for it, others stay around, dash for one.
    static pid_t inside(pid_t pid);

private:
    struct Shared;
    Pty() = default;
    int m_fd = -1;
    pid_t m_pid = -1;
    std::shared_ptr<Shared> m_shared;
};
