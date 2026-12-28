// axeTerm - how "axectl keep" is told which terminals to hold on to. GPL-3.0-or-later.
// Free of Qt, axectl uses it as well.
#pragma once
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

// To the keeper: 'a' add (with the terminal), 'd' let go of it, 'q' axeTerm ends as it should, 'r' it is gone in a moment and
// another one takes over, or somebody has ended it on purpose. Without either it has crashed.
// 'c' asks how many it has; it answers with the same, the number in pid.
// From it, to the axeTerm that takes over: 'a' for each, 'e' that was all. 'k' says they arrived.
struct KeepMessage {
    char op = 0;
    char id[43] = {};
    int32_t pid = 0;
};

inline bool keepSend(int sock, const KeepMessage &m, int fd = -1)
{
    KeepMessage copy = m;
    iovec io{&copy, sizeof copy};
    alignas(cmsghdr) char room[CMSG_SPACE(sizeof(int))] = {};
    msghdr h{};
    h.msg_iov = &io;
    h.msg_iovlen = 1;
    if (fd >= 0) {
        h.msg_control = room;
        h.msg_controllen = sizeof room;
        cmsghdr *c = CMSG_FIRSTHDR(&h);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c), &fd, sizeof fd);
    }
    ssize_t n;
#ifdef MSG_NOSIGNAL
    do n = sendmsg(sock, &h, MSG_NOSIGNAL); while (n < 0 && errno == EINTR);
#else
    do n = sendmsg(sock, &h, 0); while (n < 0 && errno == EINTR);
#endif
    return n == ssize_t(sizeof copy);
}

// False at the end. *fd is -1 if none came along.
inline bool keepReceive(int sock, KeepMessage &m, int *fd)
{
    *fd = -1;
    size_t got = 0;
    while (got < sizeof m) {
        iovec io{reinterpret_cast<char *>(&m) + got, sizeof m - got};
        alignas(cmsghdr) char room[CMSG_SPACE(sizeof(int))] = {};
        msghdr h{};
        h.msg_iov = &io;
        h.msg_iovlen = 1;
        h.msg_control = room;
        h.msg_controllen = sizeof room;
        const ssize_t n = recvmsg(sock, &h, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        for (cmsghdr *c = CMSG_FIRSTHDR(&h); c; c = CMSG_NXTHDR(&h, c))
            if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) memcpy(fd, CMSG_DATA(c), sizeof *fd);
        got += size_t(n);
    }
    m.id[sizeof m.id - 1] = 0;
    return true;
}
