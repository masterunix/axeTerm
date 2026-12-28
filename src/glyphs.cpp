// axeTerm - font shaping and the glyph atlas. GPL-3.0-or-later.
#include "glyphs.h"
#include "fonts.h"
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QGlyphRun>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>
#include <cmath>

std::shared_ptr<GlyphCache> GlyphCache::get(const Key &key)
{
    static QList<std::pair<Key, std::weak_ptr<GlyphCache>>> all;
    all.removeIf([](const auto &p) { return p.second.expired(); });
    for (const auto &p : std::as_const(all))
        if (p.first == key) if (auto c = p.second.lock(); c && !c->full()) return c;
    auto c = std::make_shared<GlyphCache>(key);
    all.append({key, c});
    return c;
}

// Where no font has a character there are only empty boxes. They come from an engine that has neither tables nor a name, and
// up to Qt 6.10 asking it for one is a crash.
static QString nameOf(const QRawFont &font) { return font.fontTable("head").isEmpty() ? QString() : font.familyName(); }

GlyphCache::GlyphCache(const Key &key) : m_key(key)
{
    m_age.start();
    const bool pixel = key.pixels > 0;
    for (const QString &f : {key.family, key.bold, key.italic, key.boldItalic}) Fonts::need(f);
    for (int s = 0; s < 4; ++s) {
        QFont f;
        const QString own = s == (Bold | Italic) ? key.boldItalic : s == Bold ? key.bold : s == Italic ? key.italic : QString();
        f.setFamilies({own.isEmpty() ? key.family : own, key.family, QStringLiteral("JetBrainsMono Nerd Font Mono"), QStringLiteral("monospace")});
        f.setStyleHint(QFont::Monospace);
        f.setPixelSize(pixel ? key.pixels : qMax(4, int(std::lround(key.pixelSize))));
        f.setBold(s & Bold);
        f.setItalic(s & Italic);
        f.setKerning(false);
        f.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
        if (pixel) f.setStyleStrategy(QFont::StyleStrategy(QFont::NoAntialias | QFont::NoSubpixelAntialias));
        else if (key.width != 1) f.setStretch(qBound(25, int(std::lround(key.width * 100)), 400));
        f.setHintingPreference(!pixel && key.pixelSize < 24 ? QFont::PreferVerticalHinting : pixel ? QFont::PreferDefaultHinting : QFont::PreferNoHinting);
        if (!key.ligatures) {
            f.setFeature("liga", 0);
            f.setFeature("calt", 0);
            f.setFeature("clig", 0);
        }
        if (const QString name = s ? key.styles[s - 1] : key.styleName; !name.isEmpty()) {
            if (name == "none") {
                f.setBold(false);
                f.setItalic(false);
                if (!key.styleName.isEmpty()) f.setStyleName(key.styleName);
            } else f.setStyleName(name);
        }
        for (const QString &v : key.variation.split(',', Qt::SkipEmptyParts)) { // "wght=450"
            bool ok = false;
            const auto axis = QFont::Tag::fromString(v.section('=', 0, 0).trimmed());
            const float to = v.section('=', 1).toFloat(&ok);
            if (axis && ok) f.setVariableAxis(*axis, to);
        }
        for (QString t : key.features.split(',', Qt::SkipEmptyParts)) { // "ss01, cv02=3, -calt"
            t = t.trimmed();
            const bool off = t.startsWith('-');
            if (off || t.startsWith('+')) t.remove(0, 1);
            const auto tag = QFont::Tag::fromString(t.section('=', 0, 0).trimmed());
            if (tag) f.setFeature(*tag, off ? 0 : t.contains('=') ? t.section('=', 1).toUInt() : 1);
        }
        m_fonts[s] = f;
    }
    for (const QString &part : key.ranges.split(',', Qt::SkipEmptyParts)) { // "U+E000-U+F8FF=Symbols Nerd Font"
        const QString span = part.section('=', 0, 0).trimmed().toUpper().remove("U+");
        bool a = false, b = false;
        const uint from = span.section('-', 0, 0).toUInt(&a, 16), to = span.section('-', -1).toUInt(&b, 16);
        const QString family = part.section('=', 1).trimmed();
        if (a && b && from <= to && !family.isEmpty()) { Fonts::need(family); m_ranges.append({from, to, family}); }
    }
    const QRawFont raw = QRawFont::fromFont(m_fonts[0]);
    m_primary = nameOf(raw);
    const QFontMetricsF fm(m_fonts[0]);
    const double advance = fm.horizontalAdvance(QLatin1Char('M'));
    const QFontMetrics whole(m_fonts[0]); // whole pixels, or rows drift apart
    const double ascent = whole.ascent(), natural = whole.height();
    m_cw = qBound(2, int(std::lround(advance + key.letterSpacing)), 4000);
    m_ch = qBound(4, int(std::lround(natural * key.lineHeight)), 4000);
    m_baseline = int(std::lround(ascent)) + int(std::lround((m_ch - natural) / 2 + key.baselineShift));
    m_thick = key.underlineThickness > 0 ? qMin(key.underlineThickness, m_ch / 2) : qMax(1, int(std::lround(key.pixelSize / 14)));
    m_underline = qBound(0, m_baseline + qMax(m_thick + 1, int(std::lround(raw.descent() * 0.45))) + int(std::lround(key.underlineOffset)), m_ch - m_thick);
    m_image = QImage(1024, 512, QImage::Format_RGBA8888_Premultiplied);
    m_image.fill(Qt::transparent);
    // The top left corner is solid white; plain rectangles sample from it.
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) m_image.setPixelColor(x, y, Qt::white);
    m_penX = 6;
    m_shelf = 6;
}

AtlasRect GlyphCache::allocate(int w, int h)
{
    if (w + 1 > m_image.width()) { // a ligature of a very large font; what is there stays where it is
        QImage wider(w + 8, m_image.height(), m_image.format());
        wider.fill(Qt::transparent);
        for (int y = 0; y < m_image.height(); ++y) memcpy(wider.scanLine(y), m_image.constScanLine(y), size_t(m_image.width()) * 4);
        m_image = wider;
    }
    if (m_penX + w + 1 > m_image.width()) {
        m_penX = 0;
        m_penY += m_shelf + 1;
        m_shelf = 0;
    }
    if (m_penY + h + 1 > m_image.height()) {
        // Growing downwards keeps every coordinate handed out so far valid.
        QImage bigger(m_image.width(), qMax(m_image.height() * 2, m_penY + h + 1), m_image.format());
        bigger.fill(Qt::transparent);
        for (int y = 0; y < m_image.height(); ++y) memcpy(bigger.scanLine(y), m_image.constScanLine(y), size_t(m_image.width()) * 4);
        m_image = bigger;
    }
    AtlasRect r;
    r.x = m_penX;
    r.y = m_penY;
    r.w = w;
    r.h = h;
    m_penX += w + 1;
    m_shelf = qMax(m_shelf, h);
    return r;
}

AtlasRect GlyphCache::blit(const QImage &img, int dx, int dy, bool color)
{
    AtlasRect r = allocate(img.width(), img.height());
    r.dx = dx;
    r.dy = dy;
    r.color = color;
    for (int y = 0; y < img.height(); ++y)
        memcpy(m_image.scanLine(r.y + y) + r.x * 4, img.constScanLine(y), size_t(img.width()) * 4);
    ++m_generation;
    return r;
}

const AtlasRect &GlyphCache::glyph(const QRawFont &font, quint32 index, double scale, double across)
{
    const GlyphKey key{font, index, int(std::lround(scale * 256)), int(std::lround(across * 256))};
    across *= scale;
    if (auto it = m_glyphs.constFind(key); it != m_glyphs.cend()) return *it;
    const QRectF b = font.boundingRect(index);
    if (b.isEmpty()) return *m_glyphs.insert(key, AtlasRect());
    const QRect box = QRectF(b.x() * across, b.y() * scale, b.width() * across, b.height() * scale)
                          .toAlignedRect().adjusted(-1, -1, 1, 1);
    QImage img(box.size(), QImage::Format_RGBA8888_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform, m_key.pixels == 0);
    p.setPen(Qt::white);
    p.translate(-box.topLeft());
    p.scale(across, scale);
    QGlyphRun run;
    run.setRawFont(font);
    run.setGlyphIndexes({index});
    run.setPositions({QPointF(0, 0)});
    p.drawGlyphRun(QPointF(0, 0), run);
    if (m_key.thicken && m_key.pixels == 0) p.drawGlyphRun(QPointF(0.4 / across, 0), run);
    p.end();
    // White text gives equal channels; anything else is a color glyph.
    bool color = false;
    for (int y = 0; y < img.height() && !color; ++y) {
        const uchar *s = img.constScanLine(y);
        for (int x = 0; x < img.width() && !color; ++x, s += 4)
            color = std::abs(s[0] - s[3]) > 6 || std::abs(s[1] - s[3]) > 6 || std::abs(s[2] - s[3]) > 6;
    }
    return *m_glyphs.insert(key, blit(img, box.x(), box.y(), color));
}

// Arabic and others are written in one go: does this character reach the one after it?
static bool reaches(const QString &text, qsizetype end)
{
    const auto at = [&](qsizetype &i, int step) { // the next one that is not a mark
        for (; i >= 0 && i < text.size(); i += step) {
            const bool pair = step > 0 ? text[i].isHighSurrogate() && i + 1 < text.size() : text[i].isLowSurrogate() && i > 0;
            const char32_t c = !pair ? text[i].unicode() : step > 0 ? QChar::surrogateToUcs4(text[i], text[i + 1]) : QChar::surrogateToUcs4(text[i - 1], text[i]);
            if (const auto how = QChar::joiningType(c); how != QChar::Joining_Transparent) return how;
            if (pair) i += step;
        }
        return QChar::Joining_None;
    };
    qsizetype before = end - 1, after = end;
    const auto one = at(before, -1), next = at(after, 1);
    return (one == QChar::Joining_Dual || one == QChar::Joining_Causing || one == QChar::Joining_Left)
        && (next == QChar::Joining_Dual || next == QChar::Joining_Right || next == QChar::Joining_Causing);
}

const ShapedRun &GlyphCache::shape(const QString &text, const QList<quint16> &cells, int style, bool wide, bool back)
{
    const QString key = text + QChar(style | (wide ? 8 : 0) | (back ? 16 : 0));
    if (auto it = m_runs.constFind(key); it != m_runs.cend()) return *it;
    if (m_runs.size() > 20000) m_runs.clear();

    ShapedRun out;
    QTextLayout layout(text, m_fonts[style & 3]);
    layout.setCacheEnabled(false);
    if (back) {
        QTextOption o(Qt::AlignLeft | Qt::AlignAbsolute);
        o.setTextDirection(Qt::RightToLeft);
        layout.setTextOption(o);
    }
    if (!m_ranges.isEmpty()) {
        QList<QTextLayout::FormatRange> own;
        for (qsizetype i = 0; i < text.size();) {
            const bool pair = text[i].isHighSurrogate() && i + 1 < text.size();
            const uint c = pair ? QChar::surrogateToUcs4(text[i], text[i + 1]) : text[i].unicode();
            const int n = pair ? 2 : 1;
            for (const Range &r : std::as_const(m_ranges)) {
                if (c < r.from || c > r.to) continue;
                QTextCharFormat f;
                QFont font = m_fonts[style & 3];
                font.setFamilies(QStringList{r.family} + font.families());
                f.setFont(font);
                own.append({int(i), n, f});
                break;
            }
            i += n;
        }
        layout.setFormats(own);
    }
    layout.beginLayout();
    QTextLine line = layout.createLine();
    line.setLineWidth(1e7);
    layout.endLayout();
    const auto runs = line.glyphRuns(-1, -1, QTextLayout::RetrieveGlyphIndexes | QTextLayout::RetrieveGlyphPositions
                                                 | QTextLayout::RetrieveStringIndexes);
    // Which cell each glyph belongs to
    QList<QList<int>> all;
    QSet<int> owned;
    for (const QGlyphRun &run : runs) {
        const auto pos = run.positions();
        const auto str = run.stringIndexes();
        int last = 0;
        QList<int> where(pos.size());
        for (qsizetype i = 0; i < pos.size(); ++i) {
            int at = int(str.value(i));
            // Behind a character from another font Qt 6.12 calls everything the first character of the text.
            // Where a glyph is says it as well.
            if (runs.size() > 1) {
                at = line.xToCursor(pos[i].x() + 0.25, QTextLine::CursorOnCharacter);
                if (!run.isRightToLeft()) at = qMax(at, last); // an accent may reach back over the one before
                last = at = qBound(0, at, int(text.size()) - 1);
            }
            where[i] = cells.value(at, 0);
            owned << where[i];
        }
        all << where;
    }
    QSet<int> done; // whatever another font adds to these are signs for the letter that is there
    for (qsizetype r = 0; r < runs.size(); ++r) {
        const QRawFont font = runs[r].rawFont();
        const auto idx = runs[r].glyphIndexes();
        const auto pos = runs[r].positions();
        const auto adv = font.advancesForGlyphIndexes(idx);
        const QList<int> &where = all[r];
        const bool fallback = nameOf(font) != m_primary;
        for (qsizetype i = 0, end = 0; i < idx.size(); i = end) {
            const int cell = where[i];
            double origin = pos[i].x(), over = origin, start = 0, scale = 1, across = 1;
            bool stands = false;
            const qsizetype letter = i;
            for (end = i; end < idx.size() && where[end] == cell; ++end) {
                if (end > letter && !idx[end]) continue; // no font has this sign: the letter without it, and no empty box on the next one
                if (fallback || back) origin = qMin(origin, pos[end].x());
                over = qMax(over, pos[end].x() + adv[end].x());
                stands |= adv[end].x() > 1;
            }
            stands &= !fallback || !done.contains(cell);
            const qsizetype first = std::lower_bound(cells.cbegin(), cells.cend(), quint16(cell)) - cells.cbegin();
            qsizetype behind = std::upper_bound(cells.cbegin(), cells.cend(), quint16(cell)) - cells.cbegin();
            int span = 1; // lam and alef are one sign for two cells
            while (back && stands && behind < cells.size() && !owned.contains(cells[behind])) {
                const int more = cells[behind];
                while (behind < cells.size() && cells[behind] == more) ++behind;
                ++span;
            }
            const double room = m_cw * (wide ? 2 : 1) * span, size = over - origin;
            const bool pair = first + 1 < text.size() && text[first].isHighSurrogate();
            const char32_t begins = pair ? QChar::surrogateToUcs4(text[first], text[first + 1]) : first < text.size() ? text[first].unicode() : U' ';
            const auto script = QChar::script(begins);
            const bool written = back && QChar::joiningType(begins) != QChar::Joining_None; // in one go
            if ((fallback || written) && stands) {
                // Borrowed glyphs rarely match the grid: shrink wide ones, center narrow ones, and all parts of a character
                // together. Letters only get narrower. Where a line on top connects them it has to reach the next one.
                const bool joined = script == QChar::Script_Devanagari || script == QChar::Script_Bengali || script == QChar::Script_Gurmukhi;
                const bool letters = back || (script >= QChar::Script_Hebrew && script <= QChar::Script_Khmer);
                if (size > room * 1.02) (letters ? across : scale) = room / size;
                else if (joined || written) across = qMin(1.3, room / size);
                if (written) start = room - size * across;
                else if (!joined) start = (room - size * scale * across) / 2;
            }
            if (back) start -= m_cw * (span - 1);
            for (; i < end; ++i) {
                if (i > letter && !idx[i]) continue;
                ShapedGlyph g;
                g.cell = cell;
                g.dx = float(start + (pos[i].x() - origin) * scale * across);
                if (fallback && !stands) g.dx = float(room / 2 - font.boundingRect(idx[i]).center().x()); // an accent for a letter of another font
                g.dy = float((pos[i].y() - line.y() - line.ascent()) * scale);
                g.rect = glyph(font, idx[i], scale, across);
                if (g.rect.w) out.append(g);
            }
            // What is missing up to the next letter is the stroke that connects them.
            const double from = -m_cw * (span - 1), gap = start - from;
            if (written && gap > 0.5 && reaches(text, behind)) {
                const auto stroke = font.glyphIndexesForString(QString(QChar(0x640)));
                const auto length = font.advancesForGlyphIndexes(stroke);
                if (stroke.size() == 1 && stroke[0] && length[0].x() > 0) {
                    ShapedGlyph g;
                    g.cell = cell;
                    g.dx = float(from - 0.5);
                    g.rect = glyph(font, stroke[0], 1, (gap + 1) / length[0].x());
                    if (g.rect.w) out.append(g);
                }
            }
        }
        for (const int cell : where) done << cell;
    }
    return *m_runs.insert(key, out);
}

// Does "font-codepoint-map" give this one to a font that has it? Then that is wanted, not our own drawing.
bool GlyphCache::mapped(char32_t c)
{
    for (const Range &r : std::as_const(m_ranges)) {
        if (c < r.from || c > r.to) continue;
        if (const auto known = m_mapped.constFind(c); known != m_mapped.cend()) return *known;
        QFont f = m_fonts[0];
        f.setFamilies({r.family});
        const QRawFont raw = QRawFont::fromFont(f);
        return *m_mapped.insert(c, QFontDatabase::hasFamily(r.family) && raw.supportsCharacter(c));
    }
    return false;
}

bool GlyphCache::isSprite(char32_t c)
{
    return (c >= 0x2500 && c <= 0x259F) || (c >= 0x2800 && c <= 0x28FF) || (c >= 0xE0B0 && c <= 0xE0B7)
        || (c >= 0x1FB00 && c <= 0x1FB3B);
}

namespace {
// Arms of U+2500..U+257F as up, right, down, left: 0 none, 1 light, 2 heavy, 3 double.
constexpr const char *kBox[128] = {
    "0101","0202","1010","2020",nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,"0110","0210","0120","0220",
    "0011","0012","0021","0022","1100","1200","2100","2200","1001","1002","2001","2002","1110","1210","2110","1120",
    "2120","2210","1220","2220","1011","1012","2011","1021","2021","2012","1022","2022","0111","0112","0211","0212",
    "0121","0122","0221","0222","1101","1102","1201","1202","2101","2102","2201","2202","1111","1112","1211","1212",
    "2111","1121","2121","2112","2211","1122","1221","2212","1222","2122","2221","2222",nullptr,nullptr,nullptr,nullptr,
    "0303","3030","0310","0130","0330","0013","0031","0033","1300","3100","3300","1003","3001","3003","1310","3130",
    "3330","1013","3031","3033","0313","0131","0333","1303","3101","3303","1313","3131","3333",nullptr,nullptr,nullptr,
    nullptr,nullptr,nullptr,nullptr,"0001","1000","0100","0010","0002","2000","0200","0020","0201","1020","0102","2010"};
}

const AtlasRect &GlyphCache::sprite(char32_t c)
{
    if (auto it = m_sprites.constFind(c); it != m_sprites.cend()) return *it;
    const int W = m_cw, H = m_ch;
    QImage img(W, H, QImage::Format_RGBA8888_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    const QColor ink(Qt::white);
    auto fill = [&](double x0, double y0, double x1, double y1) {
        // Round shared edges the same way so that neighbours always meet.
        const int l = int(std::lround(x0)), t = int(std::lround(y0));
        p.fillRect(l, t, int(std::lround(x1)) - l, int(std::lround(y1)) - t, ink);
    };
    auto shade = [&](int alpha) { p.fillRect(0, 0, W, H, QColor(255, 255, 255, alpha)); };

    if (c >= 0x2580 && c <= 0x259F) {
        const double w2 = W / 2.0, h2 = H / 2.0;
        if (c == 0x2580) fill(0, 0, W, h2);
        else if (c <= 0x2588) fill(0, H - H * (c - 0x2580) / 8.0, W, H);
        else if (c <= 0x258F) fill(0, 0, W * (0x2590 - c) / 8.0, H);
        else if (c == 0x2590) fill(w2, 0, W, H);
        else if (c <= 0x2593) shade(int(c - 0x2590) * 64);
        else if (c == 0x2594) fill(0, 0, W, H / 8.0);
        else if (c == 0x2595) fill(W - W / 8.0, 0, W, H);
        else {
            static constexpr int q[] = {4, 8, 1, 13, 9, 7, 11, 2, 6, 14}; // tl 1, tr 2, bl 4, br 8
            const int m = q[c - 0x2596];
            if (m & 1) fill(0, 0, w2, h2);
            if (m & 2) fill(w2, 0, W, h2);
            if (m & 4) fill(0, h2, w2, H);
            if (m & 8) fill(w2, h2, W, H);
        }
    } else if (c >= 0x1FB00 && c <= 0x1FB3B) {
        int bits = int(c - 0x1FB00) + 1;
        if (bits >= 21) ++bits;
        if (bits >= 42) ++bits;
        for (int i = 0; i < 6; ++i)
            if (bits & (1 << i)) fill(W / 2.0 * (i % 2), H / 3.0 * (i / 2), W / 2.0 * (i % 2 + 1), H / 3.0 * (i / 2 + 1));
    } else if (c >= 0x2800 && c <= 0x28FF) {
        p.setRenderHint(QPainter::Antialiasing, m_key.pixels == 0);
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        static constexpr int col[] = {0, 0, 0, 1, 1, 1, 0, 1}, row[] = {0, 1, 2, 0, 1, 2, 3, 3};
        const double r = qMax(0.8, qMin(W / 2.0, H / 4.0) * 0.32);
        for (int i = 0; i < 8; ++i)
            if ((c - 0x2800) & (1u << i)) p.drawEllipse(QPointF(W * (0.25 + 0.5 * col[i]), H * (0.125 + 0.25 * row[i])), r, r);
    } else if (c >= 0xE0B0 && c <= 0xE0B7) {
        p.setRenderHint(QPainter::Antialiasing, m_key.pixels == 0);
        QPainterPath path;
        const bool left = c & 2, outline = c & 1;
        if (c < 0xE0B4) {
            path.moveTo(0, 0);
            path.lineTo(W, H / 2.0);
            path.lineTo(0, H);
        } else {
            path.moveTo(0, 0);
            path.cubicTo(W * 1.33, 0, W * 1.33, H, 0, H);
        }
        if (left) { p.translate(W, 0); p.scale(-1, 1); }
        if (outline) p.strokePath(path, QPen(ink, m_thick));
        else p.fillPath(path, ink);
    } else {
        const int light = m_thick, heavy = m_thick * 2 + (m_thick & 1 ? 1 : 0);
        const int cx = (W - light) / 2, cy = (H - light) / 2; // edge of the light stroke
        auto span = [&](int kind) { return kind == 2 ? heavy : light; };
        auto hline = [&](int x0, int x1, int kind) {
            const int t = span(kind), o = (t - light) / 2;
            if (kind == 3) {
                p.fillRect(x0, cy - light, x1 - x0, light, ink);
                p.fillRect(x0, cy + light, x1 - x0, light, ink);
            } else p.fillRect(x0, cy - o, x1 - x0, t, ink);
        };
        auto vline = [&](int y0, int y1, int kind) {
            const int t = span(kind), o = (t - light) / 2;
            if (kind == 3) {
                p.fillRect(cx - light, y0, light, y1 - y0, ink);
                p.fillRect(cx + light, y0, light, y1 - y0, ink);
            } else p.fillRect(cx - o, y0, t, y1 - y0, ink);
        };
        if (const char *a = kBox[c - 0x2500]) {
            const int u = a[0] - '0', r = a[1] - '0', d = a[2] - '0', l = a[3] - '0';
            const int v = qMax(u, d), h = qMax(l, r);
            // How far an arm reaches past the center to close the corner.
            const int ox = v == 3 ? light : (span(v) - light) / 2, oy = h == 3 ? light : (span(h) - light) / 2;
            if (l) hline(0, cx + light + (v ? ox : 0), l);
            if (r) hline(cx - (v ? ox : 0), W, r);
            if (u) vline(0, cy + light + (h ? oy : 0), u);
            if (d) vline(cy - (h ? oy : 0), H, d);
            if (v == 3 || h == 3) {
                // Hollow out the crossing, leaving only the walls that bound it.
                p.setCompositionMode(QPainter::CompositionMode_Source);
                const int x0 = v == 3 ? cx : -1, y0 = h == 3 ? cy : -1;
                if (v == 3 && h == 3) {
                    p.fillRect(x0, y0, light, light, Qt::transparent);
                    if (u) p.fillRect(cx, 0, light, cy, Qt::transparent);
                    if (d) p.fillRect(cx, cy + light, light, H, Qt::transparent);
                    if (l) p.fillRect(0, cy, cx, light, Qt::transparent);
                    if (r) p.fillRect(cx + light, cy, W, light, Qt::transparent);
                } else if (v == 3 && !(u && d && l && r)) {
                    p.fillRect(cx, u && d ? 0 : cy + light, light, H, (l && r && !(u && d)) || (u && d) || true ? QColor(Qt::transparent) : ink);
                    if (l && r) hline(0, W, h);
                    else if (!(u && d)) hline(l ? 0 : cx - light, r ? W : cx + 2 * light, h);
                }
            }
        } else if (c >= 0x256D && c <= 0x2570) {
            p.setRenderHint(QPainter::Antialiasing, m_key.pixels == 0);
            const double x = cx + light / 2.0, y = cy + light / 2.0, r = qMin(W, H) / 2.0;
            const bool right = c == 0x256D || c == 0x2570, down = c == 0x256D || c == 0x256E;
            const double sx = right ? 1 : -1, sy = down ? 1 : -1;
            QPainterPath path;
            path.moveTo(x, down ? H + 1 : -1);
            path.lineTo(x, y + sy * r);
            path.quadTo(x, y, x + sx * r, y);
            path.lineTo(right ? W + 1 : -1, y);
            p.strokePath(path, QPen(ink, light, Qt::SolidLine, Qt::FlatCap));
        } else if (c >= 0x2571 && c <= 0x2573) {
            p.setRenderHint(QPainter::Antialiasing, m_key.pixels == 0);
            p.setPen(QPen(ink, light, Qt::SolidLine, Qt::SquareCap));
            if (c != 0x2572) p.drawLine(QPointF(W, 0), QPointF(0, H));
            if (c != 0x2571) p.drawLine(QPointF(0, 0), QPointF(W, H));
        } else { // dashes
            const bool four = c >= 0x2508 && c <= 0x250B, two = c >= 0x254C && c <= 0x254F;
            const int n = two ? 2 : four ? 4 : 3, k = c & 1 ? 2 : 1;
            const bool vertical = c & 2;
            const int len = vertical ? H : W, gap = qMax(1, len / (n * 4));
            for (int i = 0; i < n; ++i) {
                const int a0 = len * i / n + gap / 2, a1 = len * (i + 1) / n - (gap - gap / 2);
                vertical ? vline(a0, a1, k) : hline(a0, a1, k);
            }
        }
    }
    p.end();
    return *m_sprites.insert(c, blit(img, 0, 0, false));
}

const AtlasRect &GlyphCache::undercurl()
{
    if (auto it = m_sprites.constFind(1); it != m_sprites.cend()) return *it;
    const int amp = qMax(2, m_thick * 2), h = amp + m_thick + 2;
    QImage img(m_cw, h, QImage::Format_RGBA8888_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, m_key.pixels == 0);
    p.setPen(QPen(Qt::white, m_thick));
    QPainterPath path;
    for (int x = -1; x <= m_cw + 1; ++x) {
        const QPointF pt(x, h / 2.0 + std::sin(x * 2 * M_PI / m_cw) * amp / 2.0);
        x < 0 ? path.moveTo(pt) : path.lineTo(pt);
    }
    p.drawPath(path);
    p.end();
    return *m_sprites.insert(1, blit(img, 0, 0, false));
}
