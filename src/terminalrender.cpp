// itCRT - lifecycle and drawing of a pane. GPL-3.0-or-later.
//
// updatePolish() turns the rows that changed into vertices on the GUI thread;
// updatePaintNode() only copies them. A whole screen of text is one draw call.
#include "terminalview.h"
#include <QFile>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGImageNode>
#include <QSGMaterial>
#include <QSGTexture>
#include <cmath>

namespace {
class CellMaterial : public QSGMaterial {
public:
    CellMaterial() { setFlag(Blending); }
    QSGMaterialType *type() const override { static QSGMaterialType t; return &t; }
    QSGMaterialShader *createShader(QSGRendererInterface::RenderMode) const override;
    int compare(const QSGMaterial *o) const override
    {
        const auto *m = static_cast<const CellMaterial *>(o);
        return texture == m->texture ? 0 : texture < m->texture ? -1 : 1;
    }
    QSGTexture *texture = nullptr; // owned by PaneNode
};

class CellShader : public QSGMaterialShader {
public:
    CellShader()
    {
        setShaderFileName(VertexStage, ":/itcrt/shaders/cells.vert.qsb");
        setShaderFileName(FragmentStage, ":/itcrt/shaders/cells.frag.qsb");
    }
    bool updateUniformData(RenderState &s, QSGMaterial *m, QSGMaterial *) override
    {
        char *d = s.uniformData()->data();
        if (s.isMatrixDirty()) memcpy(d, s.combinedMatrix().constData(), 64);
        const QSize sz = static_cast<CellMaterial *>(m)->texture->textureSize();
        const float v[3] = {float(sz.width()), float(sz.height()), s.opacity()};
        memcpy(d + 64, v, sizeof v);
        return true;
    }
    void updateSampledImage(RenderState &s, int binding, QSGTexture **t, QSGMaterial *m, QSGMaterial *) override
    {
        if (binding != 1) return;
        auto *tex = static_cast<CellMaterial *>(m)->texture;
        tex->setFiltering(QSGTexture::Nearest);
        tex->commitTextureOperations(s.rhi(), s.resourceUpdateBatch());
        *t = tex;
    }
};

QSGMaterialShader *CellMaterial::createShader(QSGRendererInterface::RenderMode) const { return new CellShader; }

const QSGGeometry::AttributeSet &attributes()
{
    static const QSGGeometry::Attribute a[] = {
        QSGGeometry::Attribute::createWithAttributeType(0, 2, QSGGeometry::FloatType, QSGGeometry::PositionAttribute),
        QSGGeometry::Attribute::createWithAttributeType(1, 2, QSGGeometry::FloatType, QSGGeometry::TexCoordAttribute),
        QSGGeometry::Attribute::createWithAttributeType(2, 4, QSGGeometry::UnsignedByteType, QSGGeometry::ColorAttribute)};
    static const QSGGeometry::AttributeSet s = {3, sizeof(Vertex), a};
    return s;
}

class CellNode : public QSGGeometryNode {
public:
    CellNode() : m_geometry(attributes(), 0, 0, QSGGeometry::UnsignedIntType)
    {
        m_geometry.setDrawingMode(QSGGeometry::DrawTriangles);
        m_geometry.setVertexDataPattern(QSGGeometry::DynamicPattern);
        setGeometry(&m_geometry);
        setMaterial(&material);
    }
    template<typename Each> void fill(qsizetype vertices, Each each)
    {
        m_geometry.allocate(int(vertices), int(vertices / 4 * 6));
        auto *v = static_cast<Vertex *>(m_geometry.vertexData());
        each([&](const QList<Vertex> &part) {
            if (part.isEmpty()) return;
            memcpy(v, part.constData(), size_t(part.size()) * sizeof(Vertex));
            v += part.size();
        });
        auto *i = m_geometry.indexDataAsUInt();
        for (quint32 q = 0; q < quint32(vertices); q += 4)
            for (quint32 k : {0u, 1u, 2u, 2u, 1u, 3u}) *i++ = q + k;
        markDirty(DirtyGeometry);
    }
    CellMaterial material;

private:
    QSGGeometry m_geometry;
};

class PaneNode : public QSGNode {
public:
    PaneNode()
    {
        appendChildNode(&below);
        appendChildNode(&back);
        appendChildNode(&middle);
        appendChildNode(&front);
        appendChildNode(&above);
        for (QSGNode *n : std::initializer_list<QSGNode *>{&below, &back, &middle, &front, &above}) n->setFlag(OwnedByParent, false);
    }
    ~PaneNode() override { qDeleteAll(images); }
    QSGNode below, middle, above; // Kitty image layers
    CellNode back, front;
    std::unique_ptr<QSGTexture> atlas;
    const void *atlasOwner = nullptr;
    int atlasGeneration = 0;
    struct Tex { quint64 generation; std::shared_ptr<QSGTexture> texture; };
    QHash<quint32, Tex> textures;
    QList<QSGImageNode *> images;
};
} // namespace

TerminalView::TerminalView(QQuickItem *parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    setFlag(ItemAcceptsInputMethod);
    setFlag(ItemAcceptsDrops);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton | Qt::MiddleButton);
    setAcceptHoverEvents(true);
    setCursor(Qt::IBeamCursor);

    ghostty_terminal_new(nullptr, &m_term, uint16_t(m_cols), uint16_t(m_rows));
    ghostty_render_state_new(nullptr, &m_state);
    ghostty_render_state_row_iterator_new(nullptr, &m_rowIt);
    ghostty_render_state_row_cells_new(nullptr, &m_cellIt);
    ghostty_render_state_image_iterator_new(nullptr, &m_imageIt);
    ghostty_key_encoder_new(nullptr, &m_keyEnc);
    ghostty_key_event_new(nullptr, &m_keyEv);
    ghostty_mouse_encoder_new(nullptr, &m_mouseEnc);
    ghostty_mouse_event_new(nullptr, &m_mouseEv);
    ghostty_selection_gesture_new(nullptr, &m_gesture);
    for (int i = 0; i < 4; ++i) ghostty_selection_gesture_event_new(nullptr, &m_gestureEv[i], GhosttySelectionGestureEventType(i));
    const uint64_t images = 256u << 20;
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_STORAGE_LIMIT, &images);
    installCallbacks();

    m_blink.setInterval(530);
    connect(&m_blink, &QTimer::timeout, this, [this] {
        // Rest after a while, so an idle terminal costs nothing.
        if (m_lastInput.isValid() && m_lastInput.elapsed() > 15000) { m_blinkOn = true; m_blink.stop(); }
        else m_blinkOn = !m_blinkOn;
        damage();
    });
    m_scrollTimer.setInterval(40);
    connect(&m_scrollTimer, &QTimer::timeout, this, [this] {
        if (!m_selecting) { m_scrollTimer.stop(); return; }
        const double over = m_lastMouse.y() < 0 ? m_lastMouse.y() : m_lastMouse.y() - height();
        scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA, qBound(-10, int(over / 12) + (over < 0 ? -1 : 1), 10));
        gestureEvent(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG, m_lastMouse, QGuiApplication::keyboardModifiers());
    });
    m_searchTimer.setInterval(16);
    connect(&m_searchTimer, &QTimer::timeout, this, &TerminalView::searchTick);
    m_metaTimer.setSingleShot(true);
    m_metaTimer.setInterval(250); // the foreground process changes without telling us
    connect(&m_metaTimer, &QTimer::timeout, this, &TerminalView::updateMeta);
    connect(Config::instance(), &Config::changed, this, &TerminalView::applyConfig);
}

TerminalView::~TerminalView()
{
    m_pty.reset();
    if (m_search) ghostty_search_free(m_search);
    for (const Mark &m : m_marks) ghostty_tracked_grid_ref_free(m.ref);
    for (auto e : m_gestureEv) ghostty_selection_gesture_event_free(e);
    ghostty_selection_gesture_free(m_gesture, m_term);
    ghostty_mouse_event_free(m_mouseEv);
    ghostty_mouse_encoder_free(m_mouseEnc);
    ghostty_key_event_free(m_keyEv);
    ghostty_key_encoder_free(m_keyEnc);
    ghostty_render_state_image_iterator_free(m_imageIt);
    ghostty_render_state_row_cells_free(m_cellIt);
    ghostty_render_state_row_iterator_free(m_rowIt);
    ghostty_render_state_free(m_state);
    ghostty_terminal_free(m_term);
}

void TerminalView::componentComplete()
{
    QQuickItem::componentComplete();
    applyConfig();
}

void TerminalView::itemChange(ItemChange change, const ItemChangeData &data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemDevicePixelRatioHasChanged || (change == ItemSceneChange && data.window)) {
        if (isComponentComplete()) applyConfig();
    } else if (change == ItemVisibleHasChanged && data.boolValue) {
        damage(true);
    }
}

void TerminalView::geometryChange(const QRectF &n, const QRectF &o)
{
    QQuickItem::geometryChange(n, o);
    if (n.size() != o.size()) updateGrid();
}

double TerminalView::fontSize() const { return m_fontOverride > 0 ? m_fontOverride : Config::instance()->value("font-size").toDouble(); }

double TerminalView::pixelZoom() const
{
    const int px = qBound(0, Config::instance()->value("font-pixels").toInt(), 64);
#ifdef Q_OS_MACOS
    return px ? qMax(1.0, fontSize() / px) : 1;
#else
    return px ? qMax(1.0, fontSize() * 96 / 72 / px) : 1;
#endif
}

void TerminalView::setFontSize(double s)
{
    m_fontOverride = s > 0 ? qBound(5.0, s, 96.0) : 0;
    applyConfig();
    emit fontSizeChanged();
}

void TerminalView::applyColors()
{
    const Theme &t = Config::instance()->theme();
    auto rgb = [](const QColor &c) { return GhosttyColorRgb{uint8_t(c.red()), uint8_t(c.green()), uint8_t(c.blue())}; };
    const GhosttyColorRgb bg = rgb(t.background), fg = rgb(t.foreground), cur = rgb(t.cursor.isValid() ? t.cursor : t.foreground);
    GhosttyColorRgb pal[256];
    for (size_t i = 0; i < 256; ++i) pal[i] = rgb(t.palette[i]);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND, &bg);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND, &fg);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_COLOR_CURSOR, &cur);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, pal);
}

void TerminalView::applyConfig()
{
    if (!isComponentComplete()) return;
    auto *cfg = Config::instance();
    m_dpr = window() ? window()->effectiveDevicePixelRatio() : qGuiApp->devicePixelRatio();
    if (cfg->value("font-pixels").toInt() > 0) m_dpr = 1; // font pixels, not screen pixels
    GlyphCache::Key k;
    k.family = cfg->value("font-family").toString();
#ifdef Q_OS_MACOS
    k.pixelSize = fontSize() * m_dpr;
#else
    k.pixelSize = fontSize() * 96 / 72 * m_dpr;
#endif
    k.lineHeight = qBound(0.7, cfg->value("line-height").toDouble(), 3.0);
    k.letterSpacing = cfg->value("letter-spacing").toDouble() * m_dpr;
    k.ligatures = cfg->value("ligatures").toBool();
    k.pixels = qBound(0, cfg->value("font-pixels").toInt(), 64);
    k.baselineShift = cfg->value("baseline-shift").toDouble() * m_dpr;
    if (k.pixels) k.pixelSize = k.pixels; // Pane.qml enlarges the finished picture
    else k.width = qBound(0.25, cfg->value("font-width").toDouble(), 4.0);
    m_font = GlyphCache::get(k);
    m_phosphor = qBound(0.0, cfg->value("phosphor").toDouble(), 1.0);
    applyColors();

    const QString style = cfg->value("cursor-style").toString();
    const GhosttyCursorStyle cs = style == "bar" ? GHOSTTY_CURSOR_STYLE_BAR : style == "underline" ? GHOSTTY_CURSOR_STYLE_UNDERLINE
                                                                                                    : GHOSTTY_CURSOR_STYLE_BLOCK;
    const bool blink = cfg->value("cursor-blink").toBool();
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_DEFAULT_CURSOR_STYLE, &cs);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_DEFAULT_CURSOR_BLINK, &blink);
    const size_t maxLines = size_t(qMax(0, cfg->value("scrollback-lines").toInt())), maxBytes = SIZE_MAX;
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES, &maxBytes);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_LINES, &maxLines);
    updateGrid();
    damage(true);
    emit gridChanged();
}

void TerminalView::updateGrid()
{
    if (!m_font || width() < 20 || height() < 20 || !window()) return;
    m_pad = int(std::lround(Config::instance()->value("window-padding").toDouble() * m_dpr / pixelZoom()));
    const int cols = qBound(2, int((width() * m_dpr - 2 * m_pad) / m_font->cellWidth()), 2000);
    const int rows = qBound(1, int((height() * m_dpr - 2 * m_pad) / m_font->cellHeight()), 1000);
    const bool changed = cols != m_cols || rows != m_rows || !m_pty;
    m_cols = cols;
    m_rows = rows;
    ghostty_terminal_resize(m_term, uint16_t(cols), uint16_t(rows), uint32_t(m_font->cellWidth()), uint32_t(m_font->cellHeight()));
    if (m_pty) m_pty->resize(cols, rows, cols * m_font->cellWidth(), rows * m_font->cellHeight());
    else if (!m_exited) start();
    damage(true);
    if (changed) emit gridChanged();
}

QSizeF TerminalView::cellSize() const
{
    return m_font ? QSizeF(m_font->cellWidth() / m_dpr, m_font->cellHeight() / m_dpr) : QSizeF(8, 16);
}

QRectF TerminalView::cursorRect() const
{
    const QSizeF c = cellSize();
    return {m_pad / m_dpr + m_cursor.viewport_x * c.width(), m_pad / m_dpr + m_cursor.viewport_y * c.height(), c.width(), c.height()};
}

void TerminalView::damage(bool all)
{
    m_all |= all;
    polish();
}

static double luma(const GhosttyColorRgb &c) { return (0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b) / 255.0; }

// Single-color looks: place an arbitrary color on the background-foreground
// axis by brightness, and keep text far enough from what it sits on.
QColor TerminalView::phosphor(const GhosttyColorRgb &c, bool text, double against) const
{
    if (const Tint &tint = Config::instance()->tint(); tint.on) return tint.map(QColor(c.r, c.g, c.b));
    const GhosttyColorRgb &bg = m_colors.background, &fg = m_colors.foreground;
    double t = luma(bg) < 0.5 ? luma(c) : 1 - luma(c);
    if (text) {
        t = 0.3 + 0.7 * t;
        if (std::abs(t - against) < 0.42) t = against > 0.5 ? against - 0.5 : against + 0.42;
        t = qBound(0.0, t, 1.0);
    }
    const double m = m_phosphor;
    auto mix = [&](uint8_t own, uint8_t b, uint8_t f) { return int(std::lround(own * (1 - m) + (b * (1 - t) + f * t) * m)); };
    return QColor(mix(c.r, bg.r, fg.r), mix(c.g, bg.g, fg.g), mix(c.b, bg.b, fg.b));
}

void TerminalView::rect(QList<Vertex> &out, double x, double y, double w, double h, QColor c) const
{
    const float k = float(1 / m_dpr), x0 = float(x) * k, y0 = float(y) * k, x1 = float(x + w) * k, y1 = float(y + h) * k;
    const int a = c.alpha();
    const uchar r = uchar(c.red() * a / 255), g = uchar(c.green() * a / 255), b = uchar(c.blue() * a / 255);
    out << Vertex{x0, y0, 2, 2, r, g, b, uchar(a)} << Vertex{x1, y0, 2, 2, r, g, b, uchar(a)}
        << Vertex{x0, y1, 2, 2, r, g, b, uchar(a)} << Vertex{x1, y1, 2, 2, r, g, b, uchar(a)};
}

void TerminalView::quad(QList<Vertex> &out, double x, double y, const AtlasRect &a, QColor c) const
{
    const float k = float(1 / m_dpr), sign = a.color ? -1.f : 1.f;
    const float x0 = float(x) * k, y0 = float(y) * k, x1 = float(x + a.w) * k, y1 = float(y + a.h) * k;
    const float u0 = float(a.x) * sign, u1 = float(a.x + a.w) * sign, v0 = float(a.y), v1 = float(a.y + a.h);
    const int al = c.alpha();
    const uchar r = uchar(c.red() * al / 255), g = uchar(c.green() * al / 255), b = uchar(c.blue() * al / 255);
    out << Vertex{x0, y0, u0, v0, r, g, b, uchar(al)} << Vertex{x1, y0, u1, v0, r, g, b, uchar(al)}
        << Vertex{x0, y1, u0, v1, r, g, b, uchar(al)} << Vertex{x1, y1, u1, v1, r, g, b, uchar(al)};
}

void TerminalView::buildRow(int y, GhosttyRenderStateRowCells cells, const GhosttyRenderStateRowSelection *sel, bool)
{
    Row &row = m_lines[y];
    row.back.clear();
    row.front.clear();
    const int cw = m_font->cellWidth(), ch = m_font->cellHeight(), top = m_pad + y * ch;
    const Theme &theme = Config::instance()->theme();
    const bool boldBright = Config::instance()->value("bold-is-bright").toBool();
    const auto &col = m_colors;
    auto q = [](const GhosttyColorRgb &c) { return QColor(c.r, c.g, c.b); };
    const double bgLuma = luma(col.background);

    const bool cursorHere = m_cursor.viewport_has_value && m_cursor.visible && m_cursor.viewport_y == y;
    const bool block = cursorHere && hasActiveFocus() && m_cursor.visual_style == GHOSTTY_CURSOR_STYLE_BLOCK
        && (m_blinkOn || !m_cursor.blinking);

    // Text collects into runs of one style, so that ligatures can form.
    QString run;
    QList<quint16> runCells;
    QList<QColor> runColors;
    int runStart = 0, runStyle = 0, runLen = 0;
    auto flush = [&](bool wide = false) {
        if (run.isEmpty()) return;
        for (const ShapedGlyph &g : m_font->shape(run, runCells, runStyle, wide)) {
            const double x = m_pad + (runStart + g.cell) * cw + std::lround(double(g.dx)) + g.rect.dx;
            quad(row.front, x, top + m_font->baseline() + g.rect.dy, g.rect, runColors.value(g.cell, q(col.foreground)));
        }
        run.clear();
        runCells.clear();
        runColors.clear();
        runLen = 0;
    };

    int bgFrom = 0;
    QColor bgRun;
    bool bgIsCursor = false;
    auto flushBg = [&](int to) {
        if (bgRun.isValid() && to > bgFrom) {
            // Reach into the padding at the edges, as full-screen apps expect.
            const bool reach = !bgIsCursor;
            const int x0 = bgFrom == 0 && reach ? 0 : m_pad + bgFrom * cw, x1 = to == m_cols && reach ? int(width() * m_dpr) : m_pad + to * cw;
            const int y0 = y == 0 && reach ? 0 : top, y1 = y == m_rows - 1 && reach ? int(height() * m_dpr) : top + ch;
            rect(row.back, x0, y0, x1 - x0, y1 - y0, bgRun);
        }
        bgFrom = to;
    };

    for (int x = 0; x < m_cols && ghostty_render_state_row_cells_next(cells); ++x) {
        GhosttyCell raw = 0;
        ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW, &raw);
        bool hasText = false, styled = false;
        GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
        ghostty_cell_get(raw, GHOSTTY_CELL_DATA_HAS_TEXT, &hasText);
        ghostty_cell_get(raw, GHOSTTY_CELL_DATA_WIDE, &wide);
        ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_HAS_STYLING, &styled);

        GhosttyStyle st{};
        GhosttyColorRgb fg = col.foreground, bg = col.background;
        bool ownBg = false, literalFg = false, literalBg = false;
        ownBg = ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_BG_COLOR, &bg) == GHOSTTY_SUCCESS;
        if (!ownBg) bg = col.background;
        if (styled) {
            ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_STYLE, &st);
            if (ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_FG_COLOR, &fg) != GHOSTTY_SUCCESS)
                fg = col.foreground;
            if (boldBright && (st.flags & GHOSTTY_STYLE_FLAG_BOLD) && st.fg_color.tag == GHOSTTY_STYLE_COLOR_PALETTE && st.fg_color.value.palette < 8)
                fg = col.palette[st.fg_color.value.palette + 8];
            // The look's own sixteen colors are already right.
            literalFg = st.fg_color.tag == GHOSTTY_STYLE_COLOR_RGB
                || (st.fg_color.tag == GHOSTTY_STYLE_COLOR_PALETTE && st.fg_color.value.palette > 15);
            literalBg = st.bg_color.tag == GHOSTTY_STYLE_COLOR_RGB
                || (st.bg_color.tag == GHOSTTY_STYLE_COLOR_PALETTE && st.bg_color.value.palette > 15);
        }
        if (ownBg && st.bg_color.tag == GHOSTTY_STYLE_COLOR_NONE) literalBg = true; // erased with a color
        QColor f, b;
        if (Config::instance()->tint().on) {
            // Cells still carry what the program asked for; the defaults do not.
            b = ownBg ? phosphor(bg, false, 0) : q(col.background);
            const bool plain = !styled || (st.fg_color.tag == GHOSTTY_STYLE_COLOR_NONE);
            f = plain || (boldBright && st.fg_color.tag == GHOSTTY_STYLE_COLOR_PALETTE && (st.flags & GHOSTTY_STYLE_FLAG_BOLD)
                          && st.fg_color.value.palette < 8) ? q(fg) : phosphor(fg, true, 0);
        } else if (m_phosphor > 0) {
            b = literalBg ? phosphor(bg, false, 0) : q(bg);
            const GhosttyColorRgb shown{uint8_t(b.red()), uint8_t(b.green()), uint8_t(b.blue())};
            const double span = luma(col.foreground) - bgLuma;
            const double against = std::abs(span) > 0.05 ? (luma(shown) - bgLuma) / span : 0;
            f = literalFg ? phosphor(fg, true, qBound(0.0, against, 1.0)) : q(fg);
            // Default text on a bright block, or the reverse, must stay legible.
            if (ownBg && !literalFg) {
                const double lf = luma(fg), lb = luma(shown);
                if (std::abs(lf - lb) < 0.28) f = std::abs(bgLuma - lb) > std::abs(luma(col.foreground) - lb) ? q(col.background) : q(col.foreground);
            }
        } else {
            f = q(fg);
            b = q(bg);
        }
        if (st.flags & GHOSTTY_STYLE_FLAG_INVERSE) { std::swap(f, b); ownBg = true; }
        if (st.flags & GHOSTTY_STYLE_FLAG_FAINT) f = QColor((f.red() + b.red()) / 2, (f.green() + b.green()) / 2, (f.blue() + b.blue()) / 2);

        for (const Span &s : std::as_const(m_matchSpans)) {
            if (s.row != y || x < s.x0 || x > s.x1) continue;
            b = s.current ? q(col.palette[11]) : q(col.palette[3]);
            if (!s.current) b = QColor((b.red() + col.background.r) / 2, (b.green() + col.background.g) / 2, (b.blue() + col.background.b) / 2);
            f = b.lightnessF() > 0.45 ? QColor(16, 16, 16) : QColor(245, 245, 245);
            ownBg = true;
        }
        if (sel && x >= sel->start_x && x <= sel->end_x) {
            b = theme.selectionBackground.isValid() ? theme.selectionBackground : q(col.foreground);
            f = theme.selectionForeground.isValid() ? theme.selectionForeground : theme.selectionBackground.isValid() ? f : q(col.background);
            ownBg = true;
        }
        const bool underCursor = block && (x == m_cursor.viewport_x || (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL && x == m_cursor.viewport_x + 1));
        if (underCursor) {
            b = col.cursor_has_value ? q(col.cursor) : q(col.foreground);
            f = theme.cursorText.isValid() ? theme.cursorText : q(col.background);
            ownBg = true;
        }

        const QColor want = ownBg ? b : QColor();
        if (want != bgRun || underCursor != bgIsCursor) { flushBg(x); bgRun = want; bgIsCursor = underCursor; }

        const int style = (st.flags & GHOSTTY_STYLE_FLAG_BOLD ? GlyphCache::Bold : 0) | (st.flags & GHOSTTY_STYLE_FLAG_ITALIC ? GlyphCache::Italic : 0);
        if (hasText && !(st.flags & GHOSTTY_STYLE_FLAG_INVISIBLE)) {
            uint32_t cps[16];
            GhosttyCodepointBuffer g{cps, 16, 0};
            ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_BUF, &g);
            const size_t n = qMin(g.len, g.cap);
            if (n == 1 && GlyphCache::isSprite(cps[0])) {
                flush();
                quad(row.front, m_pad + x * cw, top, m_font->sprite(cps[0]), f);
            } else if (n == 0 || (n == 1 && cps[0] == ' ') || cps[0] == 0x10EEEE) {
                flush(); // U+10EEEE holds a place for a Kitty image
            } else {
                const bool isWide = wide == GHOSTTY_CELL_WIDE_WIDE;
                if (isWide || style != runStyle || underCursor) flush();
                if (run.isEmpty()) { runStart = x; runStyle = style; }
                const QString s = QString::fromUcs4(reinterpret_cast<const char32_t *>(cps), qsizetype(n));
                run += s;
                for (qsizetype i = 0; i < s.size(); ++i) runCells << quint16(x - runStart);
                runColors << f;
                ++runLen;
                if (isWide || underCursor) flush(isWide);
            }
        } else if (wide != GHOSTTY_CELL_WIDE_SPACER_TAIL) {
            flush();
        }

        // Lines
        const int ul = GHOSTTY_STYLE_UNDERLINE(st), lx = m_pad + x * cw, t = m_font->lineThickness(), uy = top + m_font->underlineY();
        bool link = false;
        for (const Span &s : std::as_const(m_linkSpans)) link |= s.row == y && x >= s.x0 && x <= s.x1;
        if (ul || link) {
            QColor c = f;
            if (st.underline_color.tag == GHOSTTY_STYLE_COLOR_RGB) c = m_phosphor > 0 || Config::instance()->tint().on ? phosphor(st.underline_color.value.rgb, true, 0) : q(st.underline_color.value.rgb);
            else if (st.underline_color.tag == GHOSTTY_STYLE_COLOR_PALETTE) c = q(col.palette[st.underline_color.value.palette]);
            if (ul == 3 && !link) quad(row.front, lx, qMin(uy - 1, top + ch - m_font->undercurl().h), m_font->undercurl(), c);
            else if (ul == 4 && !link) for (int i = 0; i < cw; i += 2 * t) rect(row.front, lx + i, uy, qMin(t, cw - i), t, c);
            else if (ul == 5 && !link) { rect(row.front, lx, uy, cw / 3, t, c); rect(row.front, lx + cw - cw / 3, uy, cw / 3, t, c); }
            else {
                rect(row.front, lx, uy, cw, t, c);
                if (ul == 2) rect(row.front, lx, uy - 2 * t, cw, t, c);
            }
        }
        if (st.flags & GHOSTTY_STYLE_FLAG_STRIKETHROUGH) rect(row.front, lx, top + m_font->baseline() * 0.68, cw, t, f);
        if (st.flags & GHOSTTY_STYLE_FLAG_OVERLINE) rect(row.front, lx, top, cw, t, f);
    }
    flush();
    flushBg(m_cols);

    if (cursorHere && !block && (m_blinkOn || !m_cursor.blinking || !hasActiveFocus())) {
        const QColor c = col.cursor_has_value ? q(col.cursor) : q(col.foreground);
        const int x = m_pad + m_cursor.viewport_x * cw, t = qMax(1, int(std::lround(1.5 * m_dpr)));
        if (!hasActiveFocus() || m_cursor.visual_style == GHOSTTY_CURSOR_STYLE_BLOCK_HOLLOW) {
            const int h = qMax(1, int(m_dpr));
            rect(row.front, x, top, cw, h, c);
            rect(row.front, x, top + ch - h, cw, h, c);
            rect(row.front, x, top + h, h, ch - 2 * h, c);
            rect(row.front, x + cw - h, top + h, h, ch - 2 * h, c);
        } else if (m_cursor.visual_style == GHOSTTY_CURSOR_STYLE_BAR) {
            rect(row.front, x, top, t, ch, c);
        } else if (m_cursor.visual_style == GHOSTTY_CURSOR_STYLE_UNDERLINE) {
            rect(row.front, x, top + ch - t, cw, t, c);
        }
    }

    // iTerm2-style marks: a tick beside each prompt, red if the command failed.
    if (auto it = m_rowMarks.constFind(y); it != m_rowMarks.cend() && m_pad >= 6) {
        QColor c = it.value() > 0 ? q(col.palette[1]) : q(col.foreground);
        if (it.value() <= 0) c.setAlphaF(it.value() == 0 ? 0.45f : 0.2f);
        const int w = qMax(2, int(2 * m_dpr));
        rect(row.front, qMax(1, m_pad / 2 - w), top + ch * 0.2, w, ch * 0.6, c);
    }
}

void TerminalView::updatePolish()
{
    if (!m_font || !window()) return;
    // A program drawing a frame asks us to wait; do not let it hang forever.
    if (m_held && m_holdTimer.elapsed() < 500) {
        QTimer::singleShot(520 - int(m_holdTimer.elapsed()), this, [this] { if (m_held) damage(); });
        return;
    }
    if (ghostty_render_state_update(m_state, m_term) != GHOSTTY_SUCCESS) return;

    GhosttyRenderStateDirty dirty = GHOSTTY_RENDER_STATE_DIRTY_FALSE;
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_DIRTY, &dirty);
    m_colors = GHOSTTY_INIT_SIZED(GhosttyRenderStateColors);
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_COLORS, &m_colors);
    if (const Tint &tint = Config::instance()->tint(); tint.on) {
        auto shade = [&](GhosttyColorRgb &c) {
            const QColor o = tint.map(QColor(c.r, c.g, c.b));
            c = {uint8_t(o.red()), uint8_t(o.green()), uint8_t(o.blue())};
        };
        for (auto *c : {&m_colors.background, &m_colors.foreground, &m_colors.cursor}) shade(*c);
        for (auto &c : m_colors.palette) shade(c);
    }
    auto cur = GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_CURSOR, &cur);
    m_cursor = cur;
    uint16_t rows = 0, cols = 0;
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_ROWS, &rows);
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_COLS, &cols);
    if (m_lines.size() != rows) { m_lines.resize(rows); m_all = true; }

    if (m_search) {
        ghostty_search_feed(m_search);
        QList<GhosttySelection> found(1024);
        GhosttySelectionBuffer buf{found.data(), size_t(found.size()), 0};
        GhosttySelection current{};
        const bool has = ghostty_search_get(m_search, GHOSTTY_SEARCH_DATA_SELECTED_MATCH, &current) == GHOSTTY_SUCCESS;
        const qsizetype before = m_matchSpans.size();
        m_matchSpans.clear();
        if (ghostty_search_get(m_search, GHOSTTY_SEARCH_DATA_VIEWPORT_MATCHES, &buf) == GHOSTTY_SUCCESS) {
            for (size_t i = 0; i < qMin(buf.len, buf.cap); ++i) {
                GhosttyPointCoordinate a{}, b{};
                if (ghostty_terminal_point_from_grid_ref(m_term, &found[qsizetype(i)].start, GHOSTTY_POINT_TAG_VIEWPORT, &a) != GHOSTTY_SUCCESS
                    || ghostty_terminal_point_from_grid_ref(m_term, &found[qsizetype(i)].end, GHOSTTY_POINT_TAG_VIEWPORT, &b) != GHOSTTY_SUCCESS)
                    continue;
                bool same = false;
                if (has) ghostty_terminal_selection_equal(m_term, &current, &found[qsizetype(i)], &same);
                for (uint32_t y = a.y; y <= b.y && y < rows; ++y)
                    m_matchSpans.append({int(y), y == a.y ? a.x : 0, y == b.y ? b.x : cols - 1, same});
            }
        }
        if (before || !m_matchSpans.isEmpty()) m_all = true;
    }

    // Prompt marks move with the text, so look them up again when it did.
    if (dirty != GHOSTTY_RENDER_STATE_DIRTY_FALSE || m_all) {
        QHash<int, int> marks;
        auto blank = [&](uint32_t y) {
            for (int x = 0; x < qMin(m_cols, 40); ++x) {
                GhosttyPoint pt{};
                pt.tag = GHOSTTY_POINT_TAG_VIEWPORT;
                pt.value.coordinate = {uint16_t(x), y};
                GhosttyGridRef r{};
                GhosttyCell c = 0;
                uint32_t cp = 0;
                if (ghostty_terminal_grid_ref(m_term, pt, &r) == GHOSTTY_SUCCESS && ghostty_grid_ref_cell(&r, &c) == GHOSTTY_SUCCESS)
                    ghostty_cell_get(c, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
                if (cp > ' ') return false;
            }
            return true;
        };
        if (Config::instance()->value("command-marks").toBool()) {
            for (auto it = m_marks.rbegin(); it != m_marks.rend(); ++it) {
                GhosttyPointCoordinate a{}, v{};
                if (ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_VIEWPORT, &v) == GHOSTTY_SUCCESS) {
                    // Many prompts begin with an empty line; mark the text instead.
                    while (v.y + 1 < rows && blank(v.y)) ++v.y;
                    if (v.y < rows && !marks.contains(int(v.y))) marks.insert(int(v.y), it->exit);
                } else if (!marks.isEmpty() || ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_SCREEN, &a) != GHOSTTY_SUCCESS) {
                    if (!marks.isEmpty()) break; // above the viewport: so are the rest
                }
            }
        }
        if (marks != m_rowMarks) { m_rowMarks = marks; m_all = true; }
    }

    const bool everything = m_all || dirty == GHOSTTY_RENDER_STATE_DIRTY_FULL;
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, &m_rowIt);
    bool changed = everything;
    for (int y = 0; y < rows && ghostty_render_state_row_iterator_next(m_rowIt); ++y) {
        bool d = false;
        ghostty_render_state_row_get(m_rowIt, GHOSTTY_RENDER_STATE_ROW_DATA_DIRTY, &d);
        if (!everything && !d && y != m_cursorRow && y != m_cursor.viewport_y) continue;
        changed |= d;
        auto sel = GHOSTTY_INIT_SIZED(GhosttyRenderStateRowSelection);
        const bool selected = ghostty_render_state_row_get(m_rowIt, GHOSTTY_RENDER_STATE_ROW_DATA_SELECTION, &sel) == GHOSTTY_SUCCESS;
        if (ghostty_render_state_row_get(m_rowIt, GHOSTTY_RENDER_STATE_ROW_DATA_CELLS, &m_cellIt) != GHOSTTY_SUCCESS) continue;
        buildRow(y, m_cellIt, selected ? &sel : nullptr, false);
    }
    m_cursorRow = m_cursor.viewport_has_value ? m_cursor.viewport_y : -1;
    ghostty_render_state_clean(m_state);
    m_all = false;
    readImages();

    GhosttyTerminalScrollbar bar{};
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar);
    const double pos = bar.total ? double(bar.offset) / double(bar.total) : 0, len = bar.total ? double(bar.len) / double(bar.total) : 1;
    if (pos != m_scrollPos || len != m_scrollLen) {
        m_scrollPos = pos;
        m_scrollLen = len;
        emit scrollChanged();
    }
    m_geometryDirty = true;
    update();
    if (changed) emit painted();
}

void TerminalView::readImages()
{
    uint64_t gen = 0;
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_IMAGE_PLACEMENTS_GENERATION, &gen);
    GhosttyKittyGraphics kitty = nullptr;
    if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS, &kitty) != GHOSTTY_SUCCESS || !kitty) return;
    if (gen == m_imageGeneration && m_placements.isEmpty()) return;
    m_imageGeneration = gen;
    m_placements.clear();
    QSet<quint32> used;
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_IMAGE_ITERATOR, &m_imageIt);
    while (ghostty_render_state_image_iterator_next(m_imageIt)) {
        auto get = [&](GhosttyRenderStateImageData d, auto init) { ghostty_render_state_image_get(m_imageIt, d, &init); return init; };
        const uint32_t id = get(GHOSTTY_RENDER_STATE_IMAGE_DATA_IMAGE_ID, uint32_t(0));
        const uint64_t g = get(GHOSTTY_RENDER_STATE_IMAGE_DATA_IMAGE_GENERATION, uint64_t(0));
        Image &im = m_images[id];
        if (im.pixels.isNull() || im.generation != g) {
            GhosttyKittyGraphicsImage src = ghostty_kitty_graphics_image(kitty, id);
            if (!src) continue;
            uint32_t w = 0, h = 0;
            GhosttyKittyImageFormat fmt = GHOSTTY_KITTY_IMAGE_FORMAT_RGBA;
            GhosttyString px{};
            ghostty_kitty_graphics_image_get(src, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_WIDTH, &w);
            ghostty_kitty_graphics_image_get(src, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_HEIGHT, &h);
            ghostty_kitty_graphics_image_get(src, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_FORMAT, &fmt);
            if (ghostty_kitty_graphics_image_get(src, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_PIXELS, &px) != GHOSTTY_SUCCESS) continue;
            const int bpp = fmt == GHOSTTY_KITTY_IMAGE_FORMAT_RGB ? 3 : fmt == GHOSTTY_KITTY_IMAGE_FORMAT_RGBA ? 4
                : fmt == GHOSTTY_KITTY_IMAGE_FORMAT_GRAY_ALPHA    ? 2 : 1;
            if (px.len < size_t(w) * h * size_t(bpp)) continue;
            QImage out(int(w), int(h), QImage::Format_RGBA8888);
            for (uint32_t y = 0; y < h; ++y) {
                const uint8_t *s = px.ptr + size_t(y) * w * size_t(bpp);
                uchar *d = out.scanLine(int(y));
                for (uint32_t x = 0; x < w; ++x, s += bpp, d += 4) {
                    d[0] = s[0];
                    d[1] = bpp >= 3 ? s[1] : s[0];
                    d[2] = bpp >= 3 ? s[2] : s[0];
                    d[3] = bpp == 4 ? s[3] : bpp == 2 ? s[1] : 255;
                }
            }
            im.pixels = out.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            im.generation = g;
        }
        used.insert(id);
        Placement p;
        p.image = id;
        p.layer = get(GHOSTTY_RENDER_STATE_IMAGE_DATA_LAYER, GhosttyImageLayer(0));
        p.z = get(GHOSTTY_RENDER_STATE_IMAGE_DATA_Z, int32_t(0));
        const double x = m_pad + get(GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_COL, int32_t(0)) * m_font->cellWidth()
            + get(GHOSTTY_RENDER_STATE_IMAGE_DATA_CELL_OFFSET_X, uint32_t(0));
        const double y = m_pad + get(GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_ROW, int32_t(0)) * m_font->cellHeight()
            + get(GHOSTTY_RENDER_STATE_IMAGE_DATA_CELL_OFFSET_Y, uint32_t(0));
        p.target = QRectF(x / m_dpr, y / m_dpr, get(GHOSTTY_RENDER_STATE_IMAGE_DATA_PIXEL_WIDTH, uint32_t(0)) / m_dpr,
                          get(GHOSTTY_RENDER_STATE_IMAGE_DATA_PIXEL_HEIGHT, uint32_t(0)) / m_dpr);
        p.source = QRectF(get(GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_X, uint32_t(0)), get(GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_Y, uint32_t(0)),
                          get(GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_WIDTH, uint32_t(0)), get(GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_HEIGHT, uint32_t(0)));
        m_placements.append(p);
    }
    std::stable_sort(m_placements.begin(), m_placements.end(), [](auto &a, auto &b) { return a.z < b.z; });
    m_images.removeIf([&](const auto &it) { return !used.contains(it.key()); });
}

QSGNode *TerminalView::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *n = static_cast<PaneNode *>(old);
    if (!m_font || width() <= 0 || height() <= 0) { delete n; return nullptr; }
    if (!n) n = new PaneNode;

    if (n->atlasOwner != m_font.get() || n->atlasGeneration != m_font->generation()) {
        n->atlas.reset(window()->createTextureFromImage(m_font->image(), QQuickWindow::TextureHasAlphaChannel));
        n->atlasOwner = m_font.get();
        n->atlasGeneration = m_font->generation();
        n->back.material.texture = n->front.material.texture = n->atlas.get();
        n->back.markDirty(QSGNode::DirtyMaterial);
        n->front.markDirty(QSGNode::DirtyMaterial);
    }
    if (m_geometryDirty || !old) {
        m_geometryDirty = false;
        qsizetype back = 4, front = 0;
        for (const Row &r : std::as_const(m_lines)) { back += r.back.size(); front += r.front.size(); }
        QList<Vertex> ground;
        QColor bg(m_colors.background.r, m_colors.background.g, m_colors.background.b);
        if (!m_opaque) bg.setAlphaF(float(qBound(0.0, Config::instance()->value("background-opacity").toDouble(), 1.0)));
        rect(ground, 0, 0, width() * m_dpr, height() * m_dpr, bg);
        n->back.fill(back, [&](auto put) { put(ground); for (const Row &r : std::as_const(m_lines)) put(r.back); });
        n->front.fill(front, [&](auto put) { for (const Row &r : std::as_const(m_lines)) put(r.front); });

        for (auto *i : std::as_const(n->images)) { i->parent()->removeChildNode(i); delete i; }
        n->images.clear();
        n->textures.removeIf([&](const auto &it) { return !m_images.contains(it.key()); });
        for (const Placement &p : std::as_const(m_placements)) {
            const Image im = m_images.value(p.image);
            if (im.pixels.isNull()) continue;
            auto &t = n->textures[p.image];
            if (!t.texture || t.generation != im.generation)
                t = {im.generation, std::shared_ptr<QSGTexture>(window()->createTextureFromImage(im.pixels, QQuickWindow::TextureHasAlphaChannel))};
            QSGImageNode *i = window()->createImageNode();
            i->setTexture(t.texture.get());
            i->setOwnsTexture(false);
            i->setFiltering(QSGTexture::Linear);
            i->setRect(p.target);
            i->setSourceRect(p.source);
            (p.layer == GHOSTTY_IMAGE_LAYER_ABOVE_TEXT ? n->above : p.layer == GHOSTTY_IMAGE_LAYER_BELOW_TEXT ? n->middle : n->below).appendChildNode(i);
            n->images.append(i);
        }
    }
    return n;
}
