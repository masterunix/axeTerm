// axeTerm - font shaping and the glyph atlas. GPL-3.0-or-later.
#pragma once
#include <QElapsedTimer>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QRawFont>
#include <memory>

struct AtlasRect {
    // Position in the atlas and offset from the pen (baseline origin), device px.
    int x = 0, y = 0, w = 0, h = 0, dx = 0, dy = 0;
    bool color = false;
};

struct ShapedGlyph {
    AtlasRect rect;
    int cell = 0;    // cell within the run the glyph belongs to
    float dx = 0, dy = 0; // extra pen offset inside that cell, down from the baseline
};
using ShapedRun = QList<ShapedGlyph>;

// One font at one size. Shared by every pane that looks the same.
class GlyphCache {
public:
    struct Key {
        QString family, bold, italic, boldItalic, features, styleName, variation, ranges;
        QString styles[3]; // of bold, italic, and both
        double pixelSize = 16, lineHeight = 1, letterSpacing = 0;
        bool ligatures = true;
        int pixels = 0;    // pixel fonts: drawn at this height, without smoothing
        double width = 1, baselineShift = 0, underlineOffset = 0;
        int underlineThickness = 0; // 0: by size
        bool thicken = false;
        bool operator==(const Key &) const = default;
    };
    static std::shared_ptr<GlyphCache> get(const Key &key);
    explicit GlyphCache(const Key &key);

    int cellWidth() const { return m_cw; }
    int cellHeight() const { return m_ch; }
    int baseline() const { return m_baseline; }
    int underlineY() const { return m_underline; }
    int lineThickness() const { return m_thick; }

    // `cells` holds the cell index of every UTF-16 unit of `text`. back: it runs from right to left, so that the next cell is to
    // the left; where a glyph stands is still counted from the left edge of its cell.
    const ShapedRun &shape(const QString &text, const QList<quint16> &cells, int style, bool wide, bool back = false);
    // Box drawing, blocks, braille and powerline shapes that must tile exactly.
    static bool isSprite(char32_t c);
    bool mapped(char32_t c);
    const AtlasRect &sprite(char32_t c);
    const AtlasRect &undercurl();

    const QImage &image() const { return m_image; }
    const Key &key() const { return m_key; }
    int generation() const { return m_generation; }
    // Thousands of different characters later: no graphics card takes a picture of any size. Whoever draws with it gets
    // a new one, and it is gone with the last of them. Not right after it was made: a screen may need that much.
    bool full() const { return m_penY > 7000 && m_age.elapsed() > 2000; }

    enum Style { Regular = 0, Bold = 1, Italic = 2 };

private:
    AtlasRect allocate(int w, int h);
    const AtlasRect &glyph(const QRawFont &font, quint32 index, double scale, double across = 1); // across: of its width alone
    AtlasRect blit(const QImage &img, int dx, int dy, bool color);

    Key m_key;
    QFont m_fonts[4];
    struct Range { uint from, to; QString family; };
    QList<Range> m_ranges; // characters with a font of their own
    QString m_primary;
    int m_cw = 1, m_ch = 1, m_baseline = 1, m_underline = 1, m_thick = 1;
    QImage m_image;
    QElapsedTimer m_age;
    int m_penX = 0, m_penY = 0, m_shelf = 0, m_generation = 1;
    struct GlyphKey {
        QRawFont font;
        quint32 index;
        int scale, across;
        bool operator==(const GlyphKey &o) const { return index == o.index && scale == o.scale && across == o.across && font == o.font; }
        friend size_t qHash(const GlyphKey &k, size_t seed = 0) { return qHashMulti(seed, k.font, k.index, k.scale, k.across); }
    };
    QHash<GlyphKey, AtlasRect> m_glyphs;
    QHash<char32_t, AtlasRect> m_sprites;
    QHash<QString, ShapedRun> m_runs;
    QHash<char32_t, bool> m_mapped;
};
