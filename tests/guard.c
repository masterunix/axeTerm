// A debugging allocator for the tests, preloaded on Linux. Freed blocks are filled with a pattern
// and kept aside, so a write that comes too late is found even when it happens inside Qt or the
// graphics driver, where AddressSanitizer does not look. Any finding ends the program with code 99.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <execinfo.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern void *__libc_malloc(size_t);
extern void __libc_free(void *);

enum { Depth = 10, Zone = 32, Freed = 0xDB, Edge = 0xEE };
static const uint64_t Live = 0x4c495645a5a5a5a5ull, Dead = 0x44454144a5a5a5a5ull;
static const size_t Keep = (size_t)96 << 20;

typedef struct Block {
    void *raw;
    size_t size;
    struct Block *next;
    void *made[Depth], *freed[Depth];
    uint64_t state;
} __attribute__((aligned(16))) Block;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static Block *head, *tail;
static size_t held;
static int found;
static __thread int busy, kind;

// Full stacks are slow, so only the thread that draws gets them.
static int draws(void)
{
    static __thread int asked;
    if (!kind) {
        char name[17] = {0};
        pthread_getname_np(pthread_self(), name, sizeof name);
        if (strstr(name, "QSGRender")) kind = 1;
        else if (++asked > 2000) kind = 2;
    }
    return kind == 1;
}

static void stack(void **out, void *caller)
{
    if (busy || !draws()) { out[0] = caller; return; }
    void *all[Depth + 2];
    busy = 1;
    const int n = backtrace(all, Depth + 2);
    busy = 0;
    for (int i = 0; i < Depth; ++i) out[i] = i + 2 < n ? all[i + 2] : 0;
}

static void show(const char *what, void **from)
{
    dprintf(2, "  %s\n", what);
    for (int i = 0; i < Depth && from[i]; ++i) {
        Dl_info d;
        if (!dladdr(from[i], &d) || !d.dli_fname) { dprintf(2, "    %p\n", from[i]); continue; }
        const char *file = strrchr(d.dli_fname, '/');
        dprintf(2, "    %s+0x%lx %s\n", file ? file + 1 : d.dli_fname, (long)((char *)from[i] - (char *)d.dli_fbase), d.dli_sname ? d.dli_sname : "");
    }
}

static void report(Block *b, const char *what, size_t at)
{
    if (__sync_fetch_and_add(&found, 1) > 3) return;
    busy = 1;
    dprintf(2, "GUARD: %s, %zu bytes into a block of %zu\n", what, at, b->size);
    show("allocated by", b->made);
    if (b->state == Dead) show("freed by", b->freed);
    busy = 0;
}

static size_t touched(const Block *b) // where, or beyond its end
{
    const unsigned char *p = (const unsigned char *)(b + 1);
    size_t i = 0;
    while (i < b->size + Zone && p[i] == Freed) ++i;
    return i;
}

static void check(Block *b)
{
    const size_t i = touched(b);
    if (i < b->size + Zone) report(b, "written after it was freed", i);
}

static inline __attribute__((always_inline)) void *make(size_t align, size_t size)
{
    if (size > (size_t)1 << 40) { errno = ENOMEM; return 0; }
    if (align < 16) align = 16;
    char *raw = __libc_malloc(size + sizeof(Block) + align + Zone);
    if (!raw) return 0;
    const uintptr_t at = ((uintptr_t)raw + sizeof(Block) + align - 1) & ~(uintptr_t)(align - 1);
    Block *b = (Block *)at - 1;
    memset(b, 0, sizeof *b);
    b->raw = raw;
    b->size = size;
    stack(b->made, __builtin_return_address(0));
    b->state = Live;
    memset((char *)at + size, Edge, Zone);
    return (void *)at;
}

void *malloc(size_t n) { return make(16, n); }
void *memalign(size_t a, size_t n) { return make(a, n); }
void *aligned_alloc(size_t a, size_t n) { return make(a, n); }
void *valloc(size_t n) { return make(4096, n); }
int posix_memalign(void **out, size_t a, size_t n) { void *p = make(a, n); if (!p) return ENOMEM; *out = p; return 0; }
size_t malloc_usable_size(void *p) { return p ? ((Block *)p - 1)->size : 0; }

void *calloc(size_t a, size_t b)
{
    size_t n;
    if (__builtin_mul_overflow(a, b, &n)) { errno = ENOMEM; return 0; }
    void *p = make(16, n);
    if (p) memset(p, 0, n);
    return p;
}

void free(void *p)
{
    if (!p) return;
    const int keep = errno;
    Block *b = (Block *)p - 1;
    if (b->state == Dead) { report(b, "freed twice", 0); return; }
    if (b->state != Live) { __libc_free(p); return; } // from before this library was there
    for (size_t i = 0; i < Zone; ++i)
        if (((unsigned char *)p)[b->size + i] != Edge) { report(b, "written past its end", b->size + i); break; }
    stack(b->freed, __builtin_return_address(0));
    b->state = Dead;
    memset(p, Freed, b->size + Zone);

    pthread_mutex_lock(&lock);
    if (tail) tail->next = b; else head = b;
    tail = b;
    held += b->size + sizeof(Block);
    Block *old = 0;
    while (held > Keep && head != tail) {
        Block *o = head;
        head = o->next;
        held -= o->size + sizeof(Block);
        o->next = old;
        old = o;
    }
    pthread_mutex_unlock(&lock);
    while (old) { Block *o = old; old = o->next; check(o); __libc_free(o->raw); }
    errno = keep;
}

void *realloc(void *p, size_t n)
{
    if (!p) return malloc(n);
    if (!n) { free(p); return 0; }
    const size_t had = ((Block *)p - 1)->size;
    void *q = make(16, n);
    if (!q) return 0;
    memcpy(q, p, had < n ? had : n);
    free(p);
    return q;
}

static void *look(void *unused)
{
    (void)unused;
    for (;;) {
        usleep(300 * 1000);
        pthread_mutex_lock(&lock);
        Block bad;
        size_t where = 0;
        int any = 0;
        for (Block *b = head; b && !any; b = b->next)
            if (b->size <= 262144 && (where = touched(b)) < b->size + Zone) { bad = *b; any = 1; }
        pthread_mutex_unlock(&lock);
        // Names of functions need the loader, and whoever loads something may be waiting for our lock.
        if (any) report(&bad, "written after it was freed", where);
        if (found) _exit(99);
    }
    return 0;
}

__attribute__((constructor)) static void start(void)
{
    unsetenv("LD_PRELOAD"); // shells and helpers started from here run as usual
    void *first[2];
    busy = 1;
    backtrace(first, 2); // loads what it needs now, not in the middle of an allocation
    busy = 0;
    if (getenv("GUARD_SELFTEST")) { // proves that a finding is a failure
        volatile char *p = malloc(50);
        free((void *)p);
        p[9] = 1;
    }
    pthread_t t;
    pthread_create(&t, 0, look, 0);
}
