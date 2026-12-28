// A disk that has too much to do: every fsync takes SLOW_DISK_MS. SLOW_DISK_LOG gets a line for each, with who has waited for it
// ("main" is the interface). LD_PRELOAD=libslowdisk.so does it to a program. Not for files below XDG_RUNTIME_DIR, which is memory.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
static int slow(const char *name, int fd)
{
    const char *ms = getenv("SLOW_DISK_MS"), *log = getenv("SLOW_DISK_LOG"), *memory = getenv("XDG_RUNTIME_DIR");
    char what[256] = "", link[64], line[400];
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    const ssize_t n = readlink(link, what, sizeof what - 1);
    if (n > 0) what[n] = 0;
    if (memory && strncmp(what, memory, strlen(memory)) == 0) return 0;
    if (log) {
        const int out = open(log, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
        const int len = snprintf(line, sizeof line, "%s %s %s\n", syscall(SYS_gettid) == getpid() ? "main" : "other", name, what);
        if (out >= 0) { (void)!write(out, line, (size_t)len); close(out); }
    }
    if (ms) { const long m = atol(ms); struct timespec t = {m / 1000, (m % 1000) * 1000000}; nanosleep(&t, NULL); }
    return ((int (*)(int))dlsym(RTLD_NEXT, name))(fd);
}
int fsync(int fd) { return slow("fsync", fd); }
int fdatasync(int fd) { return slow("fdatasync", fd); }
