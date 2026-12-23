// axeTerm - the fonts that come with it, loaded when somebody wants them. GPL-3.0-or-later.
#include "fonts.h"
#include <QDirIterator>
#include <QFontDatabase>
#include <QSet>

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

static bool ourFallback = false;

static void load(const char *file)
{
    static QSet<QString> loaded;
    const QString path = QStringLiteral(":/axeterm/fonts/") + QLatin1String(file);
    if (loaded.contains(path)) return;
    loaded << path;
    QFontDatabase::addApplicationFont(path);
}

void Fonts::need(const QString &family)
{
    if (family.isEmpty()) return;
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
    if (QFontDatabase::hasFamily(QLatin1String(kFonts[0].family))) return;
    ourFallback = true;
    load(kFonts[0].file);
}

void Fonts::all()
{
    for (QDirIterator it(":/axeterm/fonts", QDir::Files); it.hasNext();) load(it.nextFileInfo().fileName().toLatin1().constData());
}
