// axeTerm - the fonts that come with it, loaded when somebody wants them. GPL-3.0-or-later.
#include "fonts.h"
#include <QDirIterator>
#include <QFontDatabase>
#include <QSet>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>

// The first one of a family is the regular one. A test compares this with what is in the files.
static const struct { const char *family, *file; } kFonts[] = {
    {"JetBrainsMono Nerd Font Mono", "JetBrainsMonoNerdFontMono-Regular.ttf"},
    {"JetBrainsMono Nerd Font Mono", "JetBrainsMonoNerdFontMono-Bold.ttf"},
    {"JetBrainsMono Nerd Font Mono", "JetBrainsMonoNerdFontMono-Italic.ttf"},
    {"JetBrainsMono Nerd Font Mono", "JetBrainsMonoNerdFontMono-BoldItalic.ttf"},
    {"IosevkaTerm Nerd Font Mono", "IosevkaTermNerdFontMono-Regular.ttf"},
    {"FiraCode Nerd Font Mono", "FiraCodeNerdFontMono-Regular.ttf"},
    {"Hack Nerd Font Mono", "HackNerdFontMono-Regular.ttf"},
    {"3270 Nerd Font Mono", "3270NerdFontMono-Regular.ttf"},
    {"SauceCodePro Nerd Font Mono", "SauceCodeProNerdFontMono-Regular.ttf"},
    {"OpenDyslexicM Nerd Font Mono", "OpenDyslexicMNerdFontMono-Regular.otf"},
    {"Terminess Nerd Font Mono", "TerminessNerdFontMono-Regular.ttf"},
    {"BigBlueTerm437 Nerd Font Mono", "BigBlueTerm437NerdFontMono-Regular.ttf"},
    {"DepartureMono Nerd Font Mono", "DepartureMonoNerdFontMono-Regular.otf"},
    {"GohuFont 11 Nerd Font Mono", "GohuFont11NerdFontMono-Regular.ttf"},
    {"CozetteVector", "CozetteVector.ttf"},
    {"Fixedsys Excelsior 3.01-L2", "FSEX301-L2.ttf"},
    {"Greybeard 16px", "Greybeard-16px.ttf"},
    {"unscii-8", "unscii-8.ttf"},
    {"unscii-8-thin", "unscii-8-thin.ttf"},
    {"unscii", "unscii-16-full.ttf"},
    {"Print Char 21", "PrintChar21.ttf"},
    {"Atari Classic", "AtariClassic-Regular.ttf"},
    {"Pet Me", "PetMe.ttf"},
    {"Pet Me 64", "PetMe64.ttf"},
    {"PxPlus IBM EGA 8x8", "PxPlus_IBM_EGA_8x8.ttf"},
    {"PxPlus IBM VGA 8x16", "PxPlus_IBM_VGA_8x16.ttf"},
};

static struct {
    std::thread thread;
    std::mutex lock;
    std::condition_variable more;
    std::deque<std::function<void()>> all;
    bool on = false, ends = false;
} g_early;

// True if the thread does it, now or in a moment
static bool leave(const std::function<void()> &what)
{
    if (!g_early.on || std::this_thread::get_id() == g_early.thread.get_id()) return false;
    {
        const std::lock_guard<std::mutex> l(g_early.lock);
        g_early.all.push_back(what);
    }
    g_early.more.notify_one();
    return true;
}

void Fonts::early()
{
    try {
        g_early.thread = std::thread([] {
            QFontDatabase::hasFamily(QLatin1String(kFonts[0].family)); // looks at every font of the system, which takes longest
            std::unique_lock<std::mutex> l(g_early.lock);
            for (;;) {
                g_early.more.wait(l, [] { return g_early.ends || !g_early.all.empty(); });
                if (g_early.all.empty()) return;
                const auto what = std::move(g_early.all.front());
                g_early.all.pop_front();
                l.unlock();
                what();
                l.lock();
            }
        });
        g_early.on = true;
    } catch (const std::system_error &) {} // no room for it: everything in its turn
}

void Fonts::settle()
{
    if (!g_early.on) return;
    {
        const std::lock_guard<std::mutex> l(g_early.lock);
        g_early.ends = true;
    }
    g_early.more.notify_one();
    g_early.thread.join();
    g_early.on = false;
}

static bool ourFallback = false;

static void load(const char *file)
{
    static QSet<QString> loaded;
    const QString path = QStringLiteral(":/axeterm/fonts/") + QLatin1String(file);
    if (loaded.contains(path) || !Fonts::pack()) return;
    loaded << path;
    QFontDatabase::addApplicationFont(path);
}

void Fonts::need(const QString &family)
{
    if (family.isEmpty() || leave([family] { need(family); })) return;
    static QSet<QString> seen;
    if (seen.contains(family)) return;
    seen << family;
    // Of the fallback one weight may be there already, and by us.
    const bool there = QFontDatabase::hasFamily(family) && !(ourFallback && !family.compare(QLatin1String(kFonts[0].family), Qt::CaseInsensitive));
    QString name = family; // Nerd Fonts have a short one as well, and which of them counts differs between systems
    if (name.endsWith(" NFM")) name = name.chopped(3) + "Nerd Font Mono";
    for (const auto &f : kFonts)
        if (!name.compare(QLatin1String(f.family), Qt::CaseInsensitive) && !there) load(f.file);
}

void Fonts::fallback()
{
    if (leave([] { fallback(); }) || QFontDatabase::hasFamily(QLatin1String(kFonts[0].family))) return;
    ourFallback = true;
    load(kFonts[0].file);
}

void Fonts::all()
{
    settle();
    pack();
    for (QDirIterator it(":/axeterm/fonts", QDir::Files); it.hasNext();) load(it.nextFileInfo().fileName().toLatin1().constData());
}
