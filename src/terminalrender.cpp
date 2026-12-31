// axeTerm - lifecycle and drawing of a pane. GPL-3.0-or-later.
//
// updatePolish() turns the rows that changed into vertices on the GUI thread;
// updatePaintNode() only copies them. A whole screen of text is one draw call.
#include "terminalview.h"
#include "api.h"
#include "session.h"
#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGImageNode>
#include <QSGMaterial>
#include <QSGTexture>
#include <QUuid>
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
        setShaderFileName(VertexStage, ":/axeterm/shaders/cells.vert.qsb");
        setShaderFileName(FragmentStage, ":/axeterm/shaders/cells.frag.qsb");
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
    // What the next start needs and nothing else tells: the session is only saved when something has changed.
    for (const auto changed : {&TerminalView::givenChanged, &TerminalView::profileChanged, &TerminalView::fontSizeChanged, &TerminalView::flagsChanged})
        connect(this, changed, this, [] { if (auto *s = Session::instance()) s->touch(); });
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
    installCallbacks();

    m_blink.setInterval(530);
    connect(&m_blink, &QTimer::timeout, this, [this] {
        // Rest after a while, so an idle terminal costs nothing.
        if (m_lastInput.isValid() && m_lastInput.elapsed() > 15000) { m_blinkOn = true; m_blink.stop(); }
        else m_blinkOn = !m_blinkOn;
        damage();
    });
    m_id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    panes().insert(m_id, this);
    m_agentQuiet.setSingleShot(true);
    m_agentQuiet.setInterval(4000);
    connect(&m_agentQuiet, &QTimer::timeout, this, [this] { // silence is all that says it is done
        if (m_agent.name.isEmpty() || m_agent.hooked || m_agent.reported || m_agentSigns || m_agent.state != "working") return;
        Agent a = m_agent;
        a.to("done");
        changeAgent(a);
    });
    m_textBlink.setInterval(600);
    connect(&m_textBlink, &QTimer::timeout, this, [this] { m_textBlinkOn = !m_textBlinkOn; damage(true); });
    m_idle.setSingleShot(true); // started again by whatever is typed
    connect(&m_idle, &QTimer::timeout, this, [this] {
        if (!m_readOnly && m_pty && !m_exited) sendEscaped(config()->value("idle-text").toString());
        m_idle.start();
    });
    m_slowTimer.setInterval(20);
    connect(&m_slowTimer, &QTimer::timeout, this, [this] {
        // A line at a time, and no more than a terminal of old could take.
        qsizetype n = m_slow.indexOf('\r') + 1;
        if (n <= 0 || n > 64) n = qMin<qsizetype>(64, m_slow.size());
        while (n < m_slow.size() && (uchar(m_slow[n]) & 0xC0) == 0x80) ++n; // whole characters
        if (!writeUser(m_slow.first(n))) m_slow.clear();
        else m_slow.remove(0, n);
        if (m_slow.isEmpty()) m_slowTimer.stop();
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
    m_holdEnds.setSingleShot(true);
    connect(&m_holdEnds, &QTimer::timeout, this, [this] { if (m_held) damage(); });
    m_frameTimer.setSingleShot(true);
    m_frameTimer.setInterval(300);
    connect(&m_frameTimer, &QTimer::timeout, this, &TerminalView::remember);
    m_progressTimer.setSingleShot(true);
    m_progressTimer.setInterval(15000);
    connect(&m_progressTimer, &QTimer::timeout, this, [this] { m_progress = -1; emit progressChanged(); });
    m_asking.setSingleShot(true);
    connect(&m_asking, &QTimer::timeout, this, &TerminalView::answerQuestion);
    m_metaTimer.setSingleShot(true);
    m_metaTimer.setInterval(250); // the foreground process changes without telling us
    connect(&m_metaTimer, &QTimer::timeout, this, &TerminalView::updateMeta);
    connect(Config::instance(), &Config::changed, this, &TerminalView::applyConfig);
    connect(Config::instance(), &Config::profilesChanged, this, &TerminalView::followProfile);
}

TerminalView::~TerminalView()
{
    closeLog();
    archive();
    stopCoprocess();
    if (panes().value(m_id) == this) panes().remove(m_id);
    if (auto *s = Session::instance(); s && m_pty) s->letGo(m_id);
    m_pty.reset();
    (void)m_parked.release(); // it belongs to another axeTerm, and would end with this one
    if (m_search) ghostty_search_free(m_search);
    for (const Mark &m : m_marks) drop(m);
    for (const Stamp &s : m_times) ghostty_tracked_grid_ref_free(s.ref);
    if (m_watched) ghostty_tracked_grid_ref_free(m_watched);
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
    if (m_tmuxPane == "replay") panes().remove(m_id); // only shows the past of another one
    else if (auto *api = Api::instance()) api->adopt(this);
    applyConfig();
    if (m_tmux && !m_tmuxPane.isEmpty()) {
        if (const QString d = config()->value("log-directory").toString(); !d.isEmpty()) openLog(d);
        m_tmux->adopt(m_tmuxPane, this);
    }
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

double TerminalView::fontSize() const { return m_fontOverride > 0 ? m_fontOverride : config()->value("font-size").toDouble(); }

void TerminalView::setDisplayScale(double s)
{
    if (s == m_displayScale) return;
    m_displayScale = s;
    applyConfig();
    emit displayScaleChanged();
}

void TerminalView::setSoft(bool on)
{
    if (on == m_soft) return;
    m_soft = on;
    applyConfig();
    emit softChanged();
}

void TerminalView::setFontSize(double s)
{
    m_fontOverride = s > 0 ? qBound(5.0, s, 96.0) : 0;
    applyConfig();
    emit fontSizeChanged();
}

void TerminalView::applyColors()
{
    const Theme &t = config()->theme();
    auto rgb = [](const QColor &c) { return GhosttyColorRgb{uint8_t(c.red()), uint8_t(c.green()), uint8_t(c.blue())}; };
    const GhosttyColorRgb bg = rgb(t.background), fg = rgb(t.foreground), cur = rgb(t.cursor.isValid() ? t.cursor : t.foreground);
    GhosttyColorRgb pal[256];
    for (size_t i = 0; i < 256; ++i) pal[i] = rgb(t.palette[i]);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND, &bg);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND, &fg);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_COLOR_CURSOR, &cur);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, pal);
}

void TerminalView::followProfile()
{
    Config *root = Config::instance(), *to = root->profile(m_ruleProfile.isEmpty() ? m_profile : m_ruleProfile);
    if (to != m_config) {
        if (m_config && m_config != root) m_config->disconnect(this);
        m_config = to;
        if (to != root) connect(to, &Config::changed, this, &TerminalView::applyConfig);
        applyConfig();
    }
    emit profileChanged();
}

void TerminalView::applyConfig()
{
    if (!isComponentComplete()) return;
    auto *cfg = config();
    if (const qsizetype limit = framesLimit(cfg)) keepFrames(limit); else forgetFrames();
    m_dpr = window() ? window()->effectiveDevicePixelRatio() : qGuiApp->devicePixelRatio();
    // Pixel fonts count in font pixels, soft text in unscaled ones. Pane.qml
    // enlarges the finished picture.
    if (cfg->value("font-pixels").toInt() > 0 || m_soft) m_dpr = 1;
    const int px = qBound(0, cfg->value("font-pixels").toInt(), 64);
#ifdef Q_OS_MACOS
    const double zoom = px ? qMax(1.0, fontSize() / px) : 1;
#else
    const double zoom = px ? qMax(1.0, fontSize() * 96 / 72 / px) : 1;
#endif
    if (zoom != m_zoom) { m_zoom = zoom; emit zoomChanged(); }
    GlyphCache::Key k;
    k.family = cfg->value("font-family").toString();
#ifdef Q_OS_MACOS
    k.pixelSize = fontSize() * m_dpr;
#else
    k.pixelSize = fontSize() * 96 / 72 * m_dpr;
#endif
    k.pixelSize = qBound(3.0, k.pixelSize, 1000.0);
    k.lineHeight = qBound(0.7, cfg->value("line-height").toDouble(), 3.0);
    k.letterSpacing = cfg->value("letter-spacing").toDouble() * m_dpr;
    k.ligatures = cfg->value("ligatures").toBool();
    k.bold = cfg->value("font-family-bold").toString();
    k.italic = cfg->value("font-family-italic").toString();
    k.boldItalic = cfg->value("font-family-bold-italic").toString();
    k.features = cfg->value("font-feature").toString();
    k.styleName = cfg->value("font-style").toString();
    k.styles[0] = cfg->value("font-style-bold").toString();
    k.styles[1] = cfg->value("font-style-italic").toString();
    k.styles[2] = cfg->value("font-style-bold-italic").toString();
    k.ranges = cfg->value("font-codepoint-map").toString();
    k.variation = cfg->value("font-variation").toString();
    k.thicken = cfg->value("font-thicken").toBool();
    k.underlineOffset = cfg->value("underline-offset").toDouble() * m_dpr;
    k.underlineThickness = int(std::lround(cfg->value("underline-thickness").toInt() * m_dpr));
    k.pixels = px;
    k.baselineShift = cfg->value("baseline-shift").toDouble() * m_dpr;
    if (k.pixels) k.pixelSize = k.pixels; // Pane.qml enlarges the finished picture
    else k.width = qBound(0.25, cfg->value("font-width").toDouble(), 4.0);
    m_font = GlyphCache::get(k);
    m_phosphor = qBound(0.0, cfg->value("phosphor").toDouble(), 1.0);
    applyColors();

    m_look.contrast = qBound(1.0, cfg->value("minimum-contrast").toDouble(), 21.0);
    m_look.faint = qBound(0.0, cfg->value("faint-opacity").toDouble(), 1.0);
    m_look.cursorOpacity = qBound(0.0, cfg->value("cursor-opacity").toDouble(), 1.0);
    m_look.cursorThickness = qMax(0, cfg->value("cursor-thickness").toInt());
    m_look.boldBright = cfg->value("bold-is-bright").toBool();
    m_look.guide = cfg->value("cursor-guide").toBool();
    m_look.bidi = cfg->value("right-to-left").toBool();
    m_look.hideUnfocused = cfg->value("cursor-hide-unfocused").toBool();
    m_look.times = cfg->value("command-times").toBool();
    m_look.bold = cfg->colorOption("bold-color");
    m_look.search = cfg->colorOption("search-background");
    m_look.searchText = cfg->colorOption("search-foreground");
    m_look.searchSelectedText = cfg->colorOption("search-selected-foreground");
    m_look.link = cfg->colorOption("link-color");
    m_look.underline = cfg->colorOption("underline-color");
    m_look.guideColor = cfg->colorOption("cursor-guide-color");
    m_look.searchSelected = cfg->colorOption("search-selected-background");
    m_look.textBlink = cfg->value("text-blink").toBool();
    m_look.smartCursor = cfg->value("smart-cursor-color").toBool();
    m_look.lineTimes = cfg->value("line-times").toBool();
    // Emoji made of several characters, flags, accents: one of them takes the room of one. Resets do not change it.
    if (const int now = cfg->value("grapheme-width-method").toString() != "legacy"; std::exchange(m_clusters, now) != now) {
        const GhosttyTerminalModeConfig c{GHOSTTY_MODE_GRAPHEME_CLUSTER, now != 0};
        ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_MODE_DEFAULT, &c); // the current value as well
    }
    m_look.trail = cfg->value("cursor-trail").toBool();
    m_look.reach = cfg->value("window-padding-color").toString() != "background";
    m_look.cellOpacity = cfg->value("background-opacity-cells").toBool() ? qBound(0.0, cfg->value("background-opacity").toDouble(), 1.0) : 1;
    m_look.strike = cfg->value("strikethrough-offset").toDouble() * m_dpr;
    const bool report = cfg->value("title-report").toBool();
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_TITLE_REPORT, &report);
    if (cfg->value("idle-text").toString().isEmpty()) m_idle.stop();
    else m_idle.start(qMax(1, cfg->value("idle-after").toInt()) * 1000);
    m_look.highlights.clear();
    for (const Trigger &t : cfg->triggers())
        if (t.kind.startsWith("highlight")) m_look.highlights << t;
    m_blink.setInterval(qBound(100, cfg->value("cursor-blink-interval").toInt(), 5000));
    const uint64_t images = uint64_t(qBound(0, cfg->value("image-storage-limit").toInt(), 4096)) << 20;
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_STORAGE_LIMIT, &images);

    const QString style = cfg->value("cursor-style").toString();
    const GhosttyCursorStyle cs = style == "bar" ? GHOSTTY_CURSOR_STYLE_BAR : style == "underline" ? GHOSTTY_CURSOR_STYLE_UNDERLINE
                                                                                                    : GHOSTTY_CURSOR_STYLE_BLOCK;
    const bool blink = cfg->value("cursor-blink").toBool();
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_DEFAULT_CURSOR_STYLE, &cs);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_DEFAULT_CURSOR_BLINK, &blink);
    if (const auto barred = cfg->value("programs-may-not").toString().split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts); barred != m_barred) {
        const QString was = title();
        m_barred = barred;
        if (title() != was) emit titleChanged();
    }
    m_look.ownCursor = barred("cursor");
    m_look.cursorStyle = cs;
    m_look.cursorBlink = blink;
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
    auto pad = [&](const char *key) { // -1: the same as window-padding
        const double own = config()->value(key).toDouble();
        return int(std::lround((own >= 0 ? own : config()->value("window-padding").toDouble()) * m_dpr / pixelZoom()));
    };
    m_padX = pad("window-padding-x");
    m_padY = pad("window-padding-y");
    if (!m_tmuxPane.isEmpty()) m_padX = m_padY = qMin(m_padX, int(std::lround(4 * m_dpr))); // its cells have to fit in between
    const int cols = m_fixedGrid.isValid() ? m_fixedGrid.width() : qBound(2, int((width() * m_dpr - 2 * m_padX) / m_font->cellWidth()), 2000);
    const int rows = m_fixedGrid.isValid() ? m_fixedGrid.height() : qBound(1, int((height() * m_dpr - 2 * m_padY) / m_font->cellHeight()), 1000);
    if (config()->value("window-padding-balance").toBool() && !m_fixedGrid.isValid()) { // what is left over goes to all sides
        m_padX = qMax(0, int((width() * m_dpr - cols * m_font->cellWidth()) / 2));
        m_padY = qMax(0, int((height() * m_dpr - rows * m_font->cellHeight()) / 2));
    }
    const bool changed = cols != m_cols || rows != m_rows || !m_pty;
    if (cols != m_cols || rows != m_rows) {
        logSize(cols, rows);
        if (!m_frames.empty()) m_frameTimer.start(); // that is another picture
    }
    m_cols = cols;
    m_rows = rows;
    ghostty_terminal_resize(m_term, uint16_t(cols), uint16_t(rows), uint32_t(m_font->cellWidth()), uint32_t(m_font->cellHeight()));
    m_disturbed.start();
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
    const int x = m_cursor.viewport_y < m_lines.size() ? m_lines[m_cursor.viewport_y].order.shown(m_cursor.viewport_x) : m_cursor.viewport_x;
    return {m_padX / m_dpr + x * c.width(), m_padY / m_dpr + m_cursor.viewport_y * c.height(), c.width(), c.height()};
}

void TerminalView::damage(bool all)
{
    m_all |= all;
    polish();
}

static double luma(const GhosttyColorRgb &c) { return (0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b) / 255.0; }

static constexpr int kManualMark = 1000, kNoMark = 1001; // beside exit codes

// WCAG contrast, as Ghostty's minimum-contrast counts it.
static double contrast(const QColor &a, const QColor &b)
{
    auto lum = [](const QColor &c) {
        auto lin = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * lin(c.redF()) + 0.7152 * lin(c.greenF()) + 0.0722 * lin(c.blueF());
    };
    const double x = lum(a), y = lum(b);
    return (qMax(x, y) + 0.05) / (qMin(x, y) + 0.05);
}

static QColor mixed(const QColor &a, const QColor &b, double t)
{
    auto m = [&](int x, int y) { return int(std::lround(x * (1 - t) + y * t)); };
    return QColor(m(a.red(), b.red()), m(a.green(), b.green()), m(a.blue(), b.blue()));
}

// Moves text away from what it sits on, no further than needed, and towards
// the screen's own colors first, so that a look keeps its color.
QColor TerminalView::readable(QColor f, const QColor &b) const
{
    if (m_look.contrast <= 1 || contrast(f, b) >= m_look.contrast) return f;
    const QColor fg(m_colors.foreground.r, m_colors.foreground.g, m_colors.foreground.b);
    const QColor bg(m_colors.background.r, m_colors.background.g, m_colors.background.b);
    QColor to = contrast(fg, b) >= contrast(bg, b) ? fg : bg;
    if (contrast(to, b) < m_look.contrast) to = contrast(Qt::white, b) >= contrast(Qt::black, b) ? Qt::white : Qt::black;
    for (double t = 0.1; t < 1; t += 0.1)
        if (const QColor c = mixed(f, to, t); contrast(c, b) >= m_look.contrast) return c;
    return to;
}

// Single-color looks: place an arbitrary color on the background-foreground
// axis by brightness, and keep text far enough from what it sits on.
QColor TerminalView::phosphor(const GhosttyColorRgb &c, bool text, double against) const
{
    if (const Tint &tint = config()->tint(); tint.on) return tint.map(QColor(c.r, c.g, c.b));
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

QVariantMap TerminalView::drawnForTest(int column, int row)
{
    updatePolish(); // not when the next frame comes
    const float x = float((m_padX + (column + 0.5) * m_font->cellWidth()) / m_dpr), y = float((m_padY + (row + 0.5) * m_font->cellHeight()) / m_dpr);
    if (row < 0 || row >= m_lines.size()) return {};
    QColor back = QColor(m_colors.background.r, m_colors.background.g, m_colors.background.b);
    const auto &b = m_lines[row].back, &f = m_lines[row].front;
    QRectF block;
    for (qsizetype i = 0; i + 3 < b.size(); i += 4)
        if (b[i].x <= x && b[i + 3].x > x && b[i].y <= y && b[i + 3].y > y) { // premultiplied, one over the other
            const int rest = 255 - b[i].a;
            block = QRectF(QPointF(b[i].x, b[i].y), QPointF(b[i + 3].x, b[i + 3].y));
            back = QColor(b[i].r + back.red() * rest / 255, b[i].g + back.green() * rest / 255, b[i].b + back.blue() * rest / 255);
        }
    QRectF glyph;
    for (qsizetype i = 0; i + 3 < f.size(); i += 4)
        if (f[i].x <= x && f[i + 3].x > x && f[i + 3].u > 2) glyph = QRectF(QPointF(f[i].u, f[i].v), QPointF(f[i + 3].u, f[i + 3].v));
    return {{"back", back}, {"block", block}, {"glyph", glyph}};
}

// The text of a row like lineText(), but of the frame that is shown: a program may be in the middle of the next one.
TerminalView::Line TerminalView::shownText(int y, GhosttyRenderStateRowCells cells) const
{
    Line l;
    QVarLengthArray<uint32_t, 16> cps(16);
    for (int x = 0; x < m_cols && ghostty_render_state_row_cells_next(cells); ++x) {
        GhosttyCell c = 0;
        uint32_t cp = 0;
        GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
        ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW, &c);
        ghostty_cell_get(c, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
        ghostty_cell_get(c, GHOSTTY_CELL_DATA_WIDE, &wide);
        if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL || wide == GHOSTTY_CELL_WIDE_SPACER_HEAD) continue;
        QString text = QStringLiteral(" ");
        if (cp >= 0x20) {
            GhosttyCodepointBuffer g{cps.data(), size_t(cps.size()), 0};
            if (ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_BUF, &g) == GHOSTTY_OUT_OF_SPACE) {
                cps.resize(qsizetype(g.len));
                g = {cps.data(), size_t(cps.size()), 0};
                ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_BUF, &g);
            }
            text = QString::fromUcs4(reinterpret_cast<const char32_t *>(cps.constData()), qsizetype(qMin(g.len, g.cap)));
        }
        const int at = y * m_cols + x;
        l.text += text;
        l.cells.insert(l.cells.size(), text.size(), {at, at + (wide == GHOSTTY_CELL_WIDE_WIDE ? 1 : 0)});
        if (cp) l.written = l.text.size();
    }
    return l;
}

Bidi TerminalView::orderOf(const Line &l) const
{
    QList<Bidi::Cell> row(m_cols);
    for (qsizetype i = 0; i < l.text.size();) {
        const auto [first, last] = l.cells[i];
        const bool pair = l.text[i].isHighSurrogate() && i + 1 < l.text.size();
        const int x = first % m_cols;
        row[x] = {pair ? QChar::surrogateToUcs4(l.text[i], l.text[i + 1]) : char32_t(l.text[i].unicode()), last - first + 1};
        if (last > first && x + 1 < m_cols) row[x + 1] = {U' ', 0};
        while (i < l.text.size() && l.cells[i].first == first) ++i;
    }
    return Bidi(row);
}

Bidi TerminalView::orderAt(uint32_t row) const
{
    if (!config()->value("right-to-left").toBool()) return {};
    QList<Bidi::Cell> all(m_cols);
    bool any = false;
    for (int x = 0; x < m_cols; ++x) {
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_SCREEN;
        pt.value.coordinate = {uint16_t(x), row};
        GhosttyGridRef r{};
        GhosttyCell c = 0;
        uint32_t cp = 0;
        GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
        if (ghostty_terminal_grid_ref(m_term, pt, &r) != GHOSTTY_SUCCESS || ghostty_grid_ref_cell(&r, &c) != GHOSTTY_SUCCESS) return {};
        ghostty_cell_get(c, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
        ghostty_cell_get(c, GHOSTTY_CELL_DATA_WIDE, &wide);
        if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL || wide == GHOSTTY_CELL_WIDE_SPACER_HEAD) { all[x] = {U' ', wide == GHOSTTY_CELL_WIDE_SPACER_HEAD}; continue; }
        all[x] = {cp >= 0x20 ? char32_t(cp) : U' ', wide == GHOSTTY_CELL_WIDE_WIDE ? 2 : 1};
        any |= Bidi::matters(all[x].c);
    }
    return any ? Bidi(all) : Bidi();
}

bool TerminalView::buildRow(int y, GhosttyRenderStateRowCells cells, const GhosttyRenderStateRowSelection *sel, Line line, bool ordered)
{
    Row &row = m_lines[y];
    row.order = ordered ? orderOf(line) : Bidi();
    const Bidi &order = row.order;
    const bool turned = !order.plain();
    row.back.clear();
    row.front.clear();
    row.blinks = false;
    const int cw = m_font->cellWidth(), ch = m_font->cellHeight(), top = m_padY + y * ch;
    const Theme &theme = config()->theme();
    const bool boldBright = m_look.boldBright;
    const auto &col = m_colors;
    auto q = [](const GhosttyColorRgb &c) { return QColor(c.r, c.g, c.b); };
    const double bgLuma = luma(col.background);

    const bool cursorHere = m_cursor.viewport_has_value && m_cursor.visible && m_cursor.viewport_y == y;
    const bool block = cursorHere && hasActiveFocus() && m_cursor.visual_style == GHOSTTY_CURSOR_STYLE_BLOCK
        && (m_blinkOn || !m_cursor.blinking);

    if (m_look.guide && cursorHere && hasActiveFocus()) {
        QColor c = m_look.guideColor.isValid() ? m_look.guideColor : q(col.foreground);
        c.setAlphaF(m_look.guideColor.isValid() ? 0.35f : 0.08f);
        rect(row.back, 0, top, width() * m_dpr, ch, c);
    }
    QList<std::pair<Span, QColor>> marked;
    if (!m_look.highlights.isEmpty()) {
        line.text.truncate(line.written); // the end of the text, not of the window
        for (const Trigger &t : std::as_const(m_look.highlights))
            for (auto it = t.pattern.globalMatch(line.text); it.hasNext();) {
                const auto m = it.next();
                if (t.kind == "highlight-line") { marked.append({{y, 0, m_cols - 1, false}, t.color}); break; }
                if (m.capturedLength() > 0) for (const Span &s : spansOf(line, int(m.capturedStart()), int(m.capturedEnd()) - 1)) marked.append({s, t.color});
            }
    }
    int lastText = -1;

    // Text collects into runs of one style, so that ligatures can form.
    QString run;
    QList<quint16> runCells;
    QList<QColor> runColors;
    int runStart = 0, runStyle = 0, runLen = 0;
    auto flush = [&](bool wide = false) {
        if (run.isEmpty()) return;
        for (const ShapedGlyph &g : m_font->shape(run, runCells, runStyle, wide, order.back(runStart))) {
            const double x = m_padX + order.shown(runStart + g.cell) * cw + std::lround(double(g.dx)) + g.rect.dx;
            quad(row.front, x, top + m_font->baseline() + std::lround(double(g.dy)) + g.rect.dy, g.rect, runColors.value(g.cell, q(col.foreground)));
        }
        run.clear();
        runCells.clear();
        runColors.clear();
        runLen = 0;
    };

    // As with Ghostty the first and the last row lend their color to the edge above and below only if all of the row has one, and
    // nothing in it fills its cell with a shape: below the round end of a status line a block stuck out.
    bool whole = m_look.reach && (y == 0 || y == m_rows - 1);
    QList<qsizetype> lent;
    const auto shape = [](uint32_t c) { return c >= 0xe0b0 && c <= 0xe0d4 && c != 0xe0c9 && c != 0xe0cb && c != 0xe0d3; };

    QList<std::pair<int, QColor>> veils; // cells under a see-through cursor
    int bgFrom = 0;
    QColor bgRun;
    bool bgIsCursor = false;
    auto flushBg = [&](int to) {
        if (bgRun.isValid() && to > bgFrom) {
            // Reach into the padding at the edges, as full-screen apps expect.
            const bool reach = !bgIsCursor && m_look.reach;
            const int from = order.shown(bgFrom), until = turned ? from + 1 : to; // cell by cell then
            const int x0 = from == 0 && reach ? 0 : m_padX + from * cw, x1 = until == m_cols && reach ? int(width() * m_dpr) : m_padX + until * cw;
            const int y0 = y == 0 && reach ? 0 : top, y1 = y == m_rows - 1 && reach ? int(height() * m_dpr) : top + ch;
            if (!bgIsCursor && m_look.cellOpacity < 1 && !m_opaque) bgRun.setAlphaF(float(m_look.cellOpacity));
            if (y0 != top || y1 != top + ch) lent << row.back.size();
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
        if (config()->tint().on) {
            // Cells still carry what the program asked for; the defaults do not.
            auto shown = [&](const GhosttyStyleColor &c, const GhosttyColorRgb &rgb, bool text) {
                return c.tag == GHOSTTY_STYLE_COLOR_PALETTE && config()->literal(c.value.palette) ? q(col.palette[c.value.palette]) : phosphor(rgb, text, 0);
            };
            b = ownBg ? shown(st.bg_color, bg, false) : q(col.background);
            const bool plain = !styled || (st.fg_color.tag == GHOSTTY_STYLE_COLOR_NONE);
            f = plain || (boldBright && st.fg_color.tag == GHOSTTY_STYLE_COLOR_PALETTE && (st.flags & GHOSTTY_STYLE_FLAG_BOLD)
                          && st.fg_color.value.palette < 8) ? q(fg) : shown(st.fg_color, fg, true);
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
        if (!ownBg || b == q(col.background)) whole = false;
        if (m_look.bold.isValid() && (st.flags & GHOSTTY_STYLE_FLAG_BOLD) && !(st.flags & GHOSTTY_STYLE_FLAG_INVERSE)
            && st.fg_color.tag == GHOSTTY_STYLE_COLOR_NONE) f = m_look.bold;
        for (const auto &h : std::as_const(marked)) {
            if (x < h.first.x0 || x > h.first.x1) continue;
            b = h.second;
            f = b.lightnessF() > 0.45 ? QColor(16, 16, 16) : QColor(245, 245, 245);
            ownBg = true;
        }
        if (hasText) { f = readable(f, b); lastText = qMax(lastText, order.shown(x)); }
        if (st.flags & GHOSTTY_STYLE_FLAG_FAINT) f = mixed(b, f, m_look.faint);

        for (const Span &s : std::as_const(m_matchSpans)) {
            if (s.row != y || x < s.x0 || x > s.x1) continue;
            b = s.current ? q(col.palette[11]) : q(col.palette[3]);
            if (!s.current) b = QColor((b.red() + col.background.r) / 2, (b.green() + col.background.g) / 2, (b.blue() + col.background.b) / 2);
            if (const QColor &own = s.current ? m_look.searchSelected : m_look.search; own.isValid()) b = own;
            f = b.lightnessF() > 0.45 ? QColor(16, 16, 16) : QColor(245, 245, 245);
            if (const QColor &own = s.current ? m_look.searchSelectedText : m_look.searchText; own.isValid()) f = own;
            ownBg = true;
        }
        if (const int at = m_blockChosen ? order.shown(x) : x; sel && at >= sel->start_x && at <= sel->end_x) {
            b = theme.selectionBackground.isValid() ? theme.selectionBackground : q(col.foreground);
            f = theme.selectionForeground.isValid() ? theme.selectionForeground : theme.selectionBackground.isValid() ? f : q(col.background);
            ownBg = true;
        }
        const bool underCursor = block && (x == m_cursor.viewport_x || (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL && x == m_cursor.viewport_x + 1));
        const bool solid = underCursor && m_look.cursorOpacity >= 1;
        if (underCursor) {
            const QColor under = b, was = f;
            QColor c = col.cursor_has_value ? q(col.cursor) : q(col.foreground);
            f = theme.cursorText.isValid() ? theme.cursorText : q(col.background);
            if (m_look.smartCursor) { c = was; f = under; } // iTerm2's: the cell turned around
            if (solid) { b = c; ownBg = true; }
            else { // see-through: it lies over the cell, and the text turns only as far as the block does
                f = mixed(was, f, m_look.cursorOpacity);
                c.setAlphaF(float(m_look.cursorOpacity));
                if (c.alpha()) veils.append({x, c});
            }
        }

        const QColor want = ownBg ? b : QColor();
        if (want != bgRun || solid != bgIsCursor || turned) { flushBg(x); bgRun = want; bgIsCursor = solid; }

        const int style = (st.flags & GHOSTTY_STYLE_FLAG_BOLD ? GlyphCache::Bold : 0) | (st.flags & GHOSTTY_STYLE_FLAG_ITALIC ? GlyphCache::Italic : 0);
        const bool blinks = m_look.textBlink && (st.flags & GHOSTTY_STYLE_FLAG_BLINK);
        row.blinks |= blinks;
        if (hasText && !(st.flags & GHOSTTY_STYLE_FLAG_INVISIBLE) && (!blinks || m_textBlinkOn)) {
            uint32_t cps[16];
            GhosttyCodepointBuffer g{cps, 16, 0};
            ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_BUF, &g);
            const size_t n = qMin(g.len, g.cap);
            if (!ordered && n && m_look.bidi && Bidi::matters(cps[0])) return false;
            if (n && shape(cps[0])) whole = false;
            if (n == 1 && GlyphCache::isSprite(cps[0]) && !m_font->mapped(cps[0])) {
                flush();
                quad(row.front, m_padX + order.shown(x) * cw, top, m_font->sprite(cps[0]), f);
            } else if (n == 0 || (n == 1 && cps[0] == ' ') || cps[0] == 0x10EEEE) {
                flush(); // U+10EEEE holds a place for a Kitty image
            } else {
                const bool isWide = wide == GHOSTTY_CELL_WIDE_WIDE;
                const bool alone = isWide || (underCursor && !order.back(x)); // letters that join do so under the cursor, too
                if (alone || style != runStyle || order.level(x) != order.level(runStart)) flush();
                if (run.isEmpty()) { runStart = x; runStyle = style; }
                const QString s = QString::fromUcs4(reinterpret_cast<const char32_t *>(cps), qsizetype(n));
                run += s;
                for (qsizetype i = 0; i < s.size(); ++i) runCells << quint16(x - runStart);
                runColors << f;
                ++runLen;
                if (alone) flush(isWide);
            }
        } else if (wide != GHOSTTY_CELL_WIDE_SPACER_TAIL) {
            flush();
        }

        // Lines
        const int ul = GHOSTTY_STYLE_UNDERLINE(st), lx = m_padX + order.shown(x) * cw, t = m_font->lineThickness(), uy = top + m_font->underlineY();
        bool link = false;
        for (const Span &s : std::as_const(m_linkSpans)) link |= s.row == y && x >= s.x0 && x <= s.x1;
        if (ul || link) {
            QColor c = link && m_look.link.isValid() ? m_look.link : !link && m_look.underline.isValid() ? m_look.underline : f;
            if (st.underline_color.tag == GHOSTTY_STYLE_COLOR_RGB) c = m_phosphor > 0 || config()->tint().on ? phosphor(st.underline_color.value.rgb, true, 0) : q(st.underline_color.value.rgb);
            else if (st.underline_color.tag == GHOSTTY_STYLE_COLOR_PALETTE) c = m_phosphor > 0 && !config()->tint().on ? phosphor(col.palette[st.underline_color.value.palette], true, 0) : q(col.palette[st.underline_color.value.palette]);
            if (ul == 3 && !link) quad(row.front, lx, qMin(uy - 1, top + ch - m_font->undercurl().h), m_font->undercurl(), c);
            else if (ul == 4 && !link) for (int i = 0; i < cw; i += 2 * t) rect(row.front, lx + i, uy, qMin(t, cw - i), t, c);
            else if (ul == 5 && !link) { rect(row.front, lx, uy, cw / 3, t, c); rect(row.front, lx + cw - cw / 3, uy, cw / 3, t, c); }
            else {
                rect(row.front, lx, uy, cw, t, c);
                if (ul == 2) rect(row.front, lx, uy - 2 * t, cw, t, c);
            }
        }
        if (st.flags & GHOSTTY_STYLE_FLAG_STRIKETHROUGH) rect(row.front, lx, top + m_font->baseline() * 0.68 + m_look.strike, cw, t, f);
        if (st.flags & GHOSTTY_STYLE_FLAG_OVERLINE) rect(row.front, lx, top, cw, t, f);
    }
    flush();
    flushBg(m_cols);
    if (!whole) for (const qsizetype i : std::as_const(lent)) {
        row.back[i].y = row.back[i + 1].y = float(top / m_dpr);
        row.back[i + 2].y = row.back[i + 3].y = float((top + ch) / m_dpr);
    }
    for (const auto &[x, c] : std::as_const(veils)) rect(row.back, m_padX + order.shown(x) * cw, top, cw, ch, c);

    if (cursorHere && !block && (hasActiveFocus() || !m_look.hideUnfocused) && (m_blinkOn || !m_cursor.blinking || !hasActiveFocus())) {
        QColor c = col.cursor_has_value ? q(col.cursor) : q(col.foreground);
        c.setAlphaF(float(m_look.cursorOpacity));
        const int x = m_padX + order.shown(m_cursor.viewport_x) * cw;
        const int t = qMin(cw, qMax(1, int(std::lround((m_look.cursorThickness > 0 ? m_look.cursorThickness : 1.5) * m_dpr))));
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
    if (auto it = m_rowMarks.constFind(y); it != m_rowMarks.cend() && m_padX >= 6) {
        QColor c = it.value() == kManualMark ? config()->accent() : it.value() == kNoMark ? QColor(Qt::transparent)
            : it.value() > 0 ? q(col.palette[1]) : q(col.foreground);
        if (it.value() <= 0) c.setAlphaF(it.value() == 0 ? 0.45f : 0.2f);
        const int w = qMax(2, int(2 * m_dpr));
        rect(row.front, qMax(1, m_padX / 2 - w), top + ch * 0.2, w, ch * 0.6, c);
    }

    // When a command ran and how long it took, where the line leaves room.
    if (const QString when = m_rowTimes.value(y); !when.isEmpty() && lastText + when.size() + 2 < m_cols) {
        QList<quint16> at;
        for (qsizetype i = 0; i < when.size(); ++i) at << quint16(i);
        const QColor c = mixed(q(col.background), q(col.foreground), 0.45);
        const int from = m_cols - int(when.size());
        for (const ShapedGlyph &g : m_font->shape(when, at, 0, false))
            quad(row.front, m_padX + (from + g.cell) * cw + std::lround(double(g.dx)) + g.rect.dx, top + m_font->baseline() + g.rect.dy, g.rect, c);
    }
    return true;
}

// Where the prompts are that can be seen, how they ended, and the times beside them
void TerminalView::lookForMarks()
{
    uint16_t rows = 0;
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_ROWS, &rows);
    QHash<int, int> marks;
    QHash<int, QString> times;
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
    const bool ticks = config()->value("command-marks").toBool();
    {
        for (auto it = m_marks.rbegin(); it != m_marks.rend(); ++it) {
            GhosttyPointCoordinate a{}, v{};
            if (ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_VIEWPORT, &v) == GHOSTTY_SUCCESS) {
                // Many prompts begin with an empty line; mark the text instead.
                while (v.y + 1 < rows && blank(v.y)) ++v.y;
                if (v.y < rows && !marks.contains(int(v.y))) {
                    if (!it->manual && !ticks) { if (!m_look.times) continue; }
                    marks.insert(int(v.y), it->manual ? kManualMark : ticks ? it->exit : kNoMark);
                    if (!it->note.isEmpty()) times.insert(int(v.y), it->note);
                    else if (m_look.times && it->at) {
                        QString s = QDateTime::fromMSecsSinceEpoch(it->at).toString("HH:mm:ss");
                        const int ms = it->ms;
                        if (ms >= 3600'000) s += QString("  %1h %2m").arg(ms / 3600'000).arg(ms / 60'000 % 60);
                        else if (ms >= 60'000) s += QString("  %1m %2s").arg(ms / 60'000).arg(ms / 1000 % 60);
                        else if (ms >= 0) s += QString("  %1s").arg(ms / 1000.0, 0, 'f', 1);
                        times.insert(int(v.y), s);
                    }
                }
            } else if (!marks.isEmpty() || ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_SCREEN, &a) != GHOSTTY_SUCCESS) {
                if (!marks.isEmpty()) break; // above the viewport: so are the rest
            }
        }
    }
    lookForSticky();
    if (m_look.lineTimes) {
        GhosttyTerminalScrollbar bar{};
        ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar);
        qint64 below = qint64(bar.offset) + rows; // rows from here on have theirs
        for (auto it = m_times.rbegin(); it != m_times.rend() && below > qint64(bar.offset); ++it) {
            GhosttyPointCoordinate at{};
            if (ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS || qint64(at.y) >= below) continue;
            const QString s = QDateTime::fromMSecsSinceEpoch(it->at).toString("HH:mm:ss");
            const qint64 from = qMax(qint64(at.y), qint64(bar.offset));
            for (qint64 y = from; y < below; ++y)
                if (const int row = int(y - qint64(bar.offset)); !times.contains(row) && !blank(uint32_t(row))) times.insert(row, s);
            below = from;
        }
    }
    if (marks != m_rowMarks || times != m_rowTimes) { m_rowMarks = marks; m_rowTimes = times; m_all = true; }
}

// A program that draws a frame asks us to wait until it is done. At that moment the screen holds the frame before, complete, and that is what
// has to be seen meanwhile: one that draws without a pause asks again before we get to draw, and nothing it had finished was ever shown.
void TerminalView::holdPicture(bool on)
{
    if (on) { m_captured = capture(); m_holdTimer.start(); }
    m_held = on;
}

// Takes what is to be seen from the core. What changed adds up until it is drawn.
bool TerminalView::capture()
{
    if (ghostty_render_state_update(m_state, m_term) != GHOSTTY_SUCCESS) return false;
    GhosttyRenderStateDirty dirty = GHOSTTY_RENDER_STATE_DIRTY_FALSE;
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_DIRTY, &dirty);
    if (dirty != GHOSTTY_RENDER_STATE_DIRTY_FALSE || m_all) lookForMarks(); // they move with the text
    return true;
}

void TerminalView::updatePolish()
{
    if (!m_font || !window()) return;
    if (m_font->full()) { m_font = GlyphCache::get(m_font->key()); m_all = true; }
    if (m_held && m_holdTimer.elapsed() < 500) { // do not let it hang forever
        if (!m_holdEnds.isActive()) m_holdEnds.start(520 - int(m_holdTimer.elapsed()));
        if (!m_captured && !m_all && m_blinkOn == m_blinkDrawn) return; // that was seen already
    } else if (!capture()) return;
    m_captured = false;

    GhosttyRenderStateDirty dirty = GHOSTTY_RENDER_STATE_DIRTY_FALSE;
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_DIRTY, &dirty);
    m_colors = GHOSTTY_INIT_SIZED(GhosttyRenderStateColors);
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_COLORS, &m_colors);
    if (const Tint &tint = config()->tint(); tint.on) {
        auto shade = [&](GhosttyColorRgb &c) {
            const QColor o = tint.map(QColor(c.r, c.g, c.b));
            c = {uint8_t(o.red()), uint8_t(o.green()), uint8_t(o.blue())};
        };
        // Hand-picked ones stay, unless a program has put its own in their place.
        const Theme &t = config()->theme();
        auto picked = [&](int which, const GhosttyColorRgb &c, const QColor &own) {
            return config()->literal(which) && own.red() == c.r && own.green() == c.g && own.blue() == c.b;
        };
        if (!picked(Config::Background, m_colors.background, t.background)) shade(m_colors.background);
        if (!picked(Config::Foreground, m_colors.foreground, t.foreground)) shade(m_colors.foreground);
        if (!picked(Config::Cursor, m_colors.cursor, t.cursor)) shade(m_colors.cursor);
        for (int i = 0; i < 256; ++i)
            if (!picked(i, m_colors.palette[i], t.palette[size_t(i)])) shade(m_colors.palette[i]);
    }
    auto cur = GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_CURSOR, &cur);
    m_shape = {cur.visual_style, cur.blinking};
    if (m_look.ownCursor) { // whatever the program asked for
        cur.visual_style = m_look.cursorStyle;
        cur.blinking = m_look.cursorBlink;
    }
    // A cursor that moves or blinks leaves a trail just like text does.
    const bool cursorMoved = cur.viewport_x != m_cursor.viewport_x || cur.viewport_y != m_cursor.viewport_y
        || cur.visible != m_cursor.visible || cur.viewport_has_value != m_cursor.viewport_has_value
        || cur.visual_style != m_cursor.visual_style || m_blinkOn != m_blinkDrawn;
    m_blinkDrawn = m_blinkOn;
    const QRectF cursorWas = m_cursor.viewport_has_value && m_cursor.visible ? cursorRect() : QRectF();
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
        GhosttyResult got = ghostty_search_get(m_search, GHOSTTY_SEARCH_DATA_VIEWPORT_MATCHES, &buf);
        if (got == GHOSTTY_OUT_OF_SPACE && buf.len > buf.cap && buf.len < 4'000'000) { // it says how many there are
            found.resize(qsizetype(buf.len));
            buf = {found.data(), size_t(found.size()), 0};
            got = ghostty_search_get(m_search, GHOSTTY_SEARCH_DATA_VIEWPORT_MATCHES, &buf);
        }
        if (got == GHOSTTY_SUCCESS) {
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

    GhosttySelection chosen{};
    m_blockChosen = m_hasSelection && ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &chosen) == GHOSTTY_SUCCESS && chosen.rectangle;
    const bool everything = m_all || dirty == GHOSTTY_RENDER_STATE_DIRTY_FULL;
    ghostty_render_state_get(m_state, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, &m_rowIt);
    bool changed = everything || cursorMoved;
    for (int y = 0; y < rows && ghostty_render_state_row_iterator_next(m_rowIt); ++y) {
        bool d = false;
        ghostty_render_state_row_get(m_rowIt, GHOSTTY_RENDER_STATE_ROW_DATA_DIRTY, &d);
        if (!everything && !d && y != m_cursorRow && y != m_cursor.viewport_y) continue;
        changed |= d;
        auto sel = GHOSTTY_INIT_SIZED(GhosttyRenderStateRowSelection);
        const bool selected = ghostty_render_state_row_get(m_rowIt, GHOSTTY_RENDER_STATE_ROW_DATA_SELECTION, &sel) == GHOSTTY_SUCCESS;
        const auto cells = [&] { return ghostty_render_state_row_get(m_rowIt, GHOSTTY_RENDER_STATE_ROW_DATA_CELLS, &m_cellIt) == GHOSTTY_SUCCESS; }; // from the first one
        const auto text = [&] { return cells() ? shownText(y, m_cellIt) : Line(); };
        const Line line = m_look.highlights.isEmpty() ? Line() : text();
        if (!cells() || buildRow(y, m_cellIt, selected ? &sel : nullptr, line, false)) continue;
        const Line whole = m_look.highlights.isEmpty() ? text() : line;
        if (cells()) buildRow(y, m_cellIt, selected ? &sel : nullptr, whole, true);
    }
    // Only now: the order of its row may be another one
    const QRectF cursorNow = cursorRect();
    if (m_look.trail && cursorWas.isValid() && cur.visible && cur.viewport_has_value && hasActiveFocus()
        && (std::abs(cursorNow.x() - cursorWas.x()) > 2.5 * cursorNow.width() || std::abs(cursorNow.y() - cursorWas.y()) > 0.5 * cursorNow.height())) emit cursorJumped(cursorWas, cursorNow);
    if (cursorNow != m_cursorShown) { m_cursorShown = cursorNow; emit cursorRectChanged(); }
    if (const bool blink = isVisible() && std::any_of(m_lines.cbegin(), m_lines.cend(), [](const Row &r) { return r.blinks; }); blink != m_textBlink.isActive()) {
        blink ? m_textBlink.start() : m_textBlink.stop();
        if (!blink) m_textBlinkOn = true;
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
    const bool news = std::exchange(m_news, false);
    if (changed) { tellAccess(); emit painted(); }
    if (changed && news) emit printed();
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
        const double x = m_padX + get(GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_COL, int32_t(0)) * m_font->cellWidth()
            + get(GHOSTTY_RENDER_STATE_IMAGE_DATA_CELL_OFFSET_X, uint32_t(0));
        const double y = m_padY + get(GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_ROW, int32_t(0)) * m_font->cellHeight()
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
        if (m_bare) bg.setAlpha(0);
        else if (!m_opaque) bg.setAlphaF(float(qBound(0.0, config()->value("background-opacity").toDouble(), 1.0)));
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
