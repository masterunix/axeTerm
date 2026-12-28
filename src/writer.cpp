// axeTerm - puts things on the disk, so that nobody has to wait for it. GPL-3.0-or-later.
#include "writer.h"
#include <QDir>
#include <QFileInfo>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <system_error>
#include <unistd.h>

Writer &Writer::disk()
{
    static Writer w;
    return w;
}

Writer::~Writer()
{
    {
        const std::lock_guard<std::mutex> l(m_lock);
        m_ends = true;
    }
    m_more.notify_one();
    if (m_thread.joinable()) m_thread.join();
}

void Writer::start(std::function<Then()> what, const QString &name, Place place)
{
    if (!m_thread.joinable()) {
        try { m_thread = std::thread(&Writer::run, this); }
        catch (const std::system_error &) {
            if (const Then then = what()) then();
            return;
        }
    }
    {
        const std::lock_guard<std::mutex> l(m_lock);
        const auto old = name.isEmpty() ? m_all.end() : std::find_if(m_all.begin(), m_all.end(), [&](const Work &w) { return w.name == name; });
        if (old != m_all.end() && place == Same) { old->what = std::move(what); return; }
        if (old != m_all.end()) m_all.erase(old);
        m_all.push_back({name, std::move(what)});
    }
    m_more.notify_one();
}

void Writer::waitFor(const QString &name)
{
    std::unique_lock<std::mutex> l(m_lock);
    m_done.wait(l, [&] { return !(m_busy && m_now == name) && std::none_of(m_all.begin(), m_all.end(), [&](const Work &w) { return w.name == name; }); });
}

void Writer::waitForDone()
{
    {
        std::unique_lock<std::mutex> l(m_lock);
        m_done.wait(l, [&] { return m_all.empty() && !m_busy; });
    }
    settle();
}

bool Writer::write(const QString &file, const QByteArray &all, bool sure, const std::function<bool()> &still)
{
    static std::atomic<int> count = 0;
    const QFileInfo at(file), real(at.isSymLink() ? at.symLinkTarget() : file); // somebody may keep it elsewhere
    QDir().mkpath(real.absolutePath());
    const QByteArray to = QFile::encodeName(real.absoluteFilePath()), next = QFile::encodeName(real.absolutePath()) + "/.new-" + QByteArray::number(getpid()) + '-' + QByteArray::number(++count);
    const int fd = open(next.constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    bool ok = true;
    for (qsizetype done = 0; ok && done < all.size();) {
        const ssize_t n = ::write(fd, all.constData() + done, size_t(all.size() - done));
        if (n > 0) done += n;
        else ok = n < 0 && errno == EINTR;
    }
    if (ok && sure && !disk().hurry && fsync(fd) != 0) ok = errno != EIO && errno != ENOSPC && errno != EDQUOT; // some file systems do not know how
    ok &= close(fd) == 0;
    if (ok && still && !still()) { unlink(next.constData()); return true; }
    ok = ok && rename(next.constData(), to.constData()) == 0;
    if (!ok) unlink(next.constData());
    return ok;
}

void Writer::settle()
{
    std::deque<Then> all;
    {
        const std::lock_guard<std::mutex> l(m_lock);
        all.swap(m_after);
    }
    for (const Then &then : all) then();
}

void Writer::run()
{
    std::unique_lock<std::mutex> l(m_lock);
    for (;;) {
        m_more.wait(l, [&] { return m_ends || !m_all.empty(); });
        if (m_all.empty()) return;
        Work work = std::move(m_all.front());
        m_all.pop_front();
        m_now = work.name;
        m_busy = true;
        l.unlock();
        Then then = work.what();
        l.lock();
        m_busy = false;
        // What it was given goes back as well, to be taken apart where it comes from. Not everything may be touched here.
        m_after.push_back([then = std::move(then), given = std::move(work.what)] { if (then) then(); });
        QMetaObject::invokeMethod(this, &Writer::settle, Qt::QueuedConnection);
        m_done.notify_all();
    }
}
