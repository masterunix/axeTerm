// axeTerm - puts things on the disk, so that nobody has to wait for it. GPL-3.0-or-later.
#pragma once
#include <QObject>
#include <QString>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

// With a disk that has a lot to do it takes seconds until something is really on it. A window that waits for that hangs, and the
// desktop offers to end it. So writing is done here, one after the other, in a thread of its own. QThreadPool begins one
// whenever there is something to do, and if there is no room for it, its waitForDone() never returns. Here it stays, or else the
// work is done at once.
class Writer : public QObject {
public:
    using Then = std::function<void()>;      // what is to happen afterwards, in the main thread again; may be empty
    static Writer &disk();                   // the one for everything
    ~Writer() override;                      // does what is left
    // What it holds is taken apart in the main thread, too. It must not copy anything of the script engine: hand that on in a shared_ptr.
    // name: what still waits under the same one has no use any more. The new one gets its place, or the last one.
    enum Place { Last, Same };
    void start(std::function<Then()> what, const QString &name = {}, Place place = Last);
    void waitFor(const QString &name);
    void waitForDone();                      // everything is written, and what is to happen afterwards has happened
    // Whole or not at all, and for this user only. sure: it is on the disk then, which takes its time. Otherwise it may still be on
    // its way there: enough for every other program, and if we crash, but not if the power fails. still: is it still wanted?
    static bool write(const QString &file, const QByteArray &all, bool sure = true, const std::function<bool()> &still = {});
    std::atomic<bool> hurry = false;         // somebody waits, and another axeTerm goes on with it at once: nothing has to be sure
private:
    void run();
    void settle();
    struct Work { QString name; std::function<Then()> what; };
    std::mutex m_lock;
    std::condition_variable m_more, m_done;
    std::deque<Work> m_all;
    std::deque<Then> m_after;
    QString m_now;                           // the name of what is being done
    bool m_busy = false, m_ends = false;
    std::thread m_thread;
};
