// itCRT - one terminal pane: shell, screen state, input and drawing. GPL-3.0-or-later.
#pragma once
#include "config.h"
#include "glyphs.h"
#include "shellpty.h"
#include <QElapsedTimer>
#include <QQuickItem>
#include <QSocketNotifier>
#include <QTimer>
#include <deque>
#include <ghostty/vt.h>

struct Vertex { float x, y, u, v; uchar r, g, b, a; };

class TerminalView : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    Q_PROPERTY(QString cwd READ cwd NOTIFY cwdChanged)
    Q_PROPERTY(QString startDirectory MEMBER m_startDir)
    Q_PROPERTY(QString command MEMBER m_command)
    Q_PROPERTY(QSizeF cellSize READ cellSize NOTIFY gridChanged)
    Q_PROPERTY(QSize gridSize READ gridSize NOTIFY gridChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
    Q_PROPERTY(double scrollPosition READ scrollPosition NOTIFY scrollChanged)
    Q_PROPERTY(double scrollSize READ scrollSize NOTIFY scrollChanged)
    Q_PROPERTY(QString hoveredLink READ hoveredLink NOTIFY hoveredLinkChanged)
    Q_PROPERTY(int searchTotal READ searchTotal NOTIFY searchChanged)
    Q_PROPERTY(int searchIndex READ searchIndex NOTIFY searchChanged)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(bool progressError READ progressError NOTIFY progressChanged)
    Q_PROPERTY(double fontSize READ fontSize WRITE setFontSize NOTIFY fontSizeChanged)
    Q_PROPERTY(QString preedit READ preedit NOTIFY preeditChanged)
    Q_PROPERTY(QRectF cursorRect READ cursorRect NOTIFY preeditChanged)
    // How much a pixel font is enlarged; 1 for ordinary fonts.
    Q_PROPERTY(double pixelZoom READ pixelZoom NOTIFY gridChanged)
    Q_PROPERTY(bool opaque MEMBER m_opaque NOTIFY opaqueChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
public:
    explicit TerminalView(QQuickItem *parent = nullptr);
    ~TerminalView() override;

    QString title() const;
    QString cwd() const { return m_cwd; }
    QSizeF cellSize() const;
    QSize gridSize() const { return {m_cols, m_rows}; }
    bool hasSelection() const { return m_hasSelection; }
    double scrollPosition() const { return m_scrollPos; }
    double scrollSize() const { return m_scrollLen; }
    QString hoveredLink() const { return m_link; }
    int searchTotal() const { return m_searchTotal; }
    int searchIndex() const { return m_searchIndex; }
    int progress() const { return m_progress; }
    bool progressError() const { return m_progressError; }
    double fontSize() const;
    void setFontSize(double s);
    double pixelZoom() const;
    QString preedit() const { return m_preedit; }
    QRectF cursorRect() const;
    bool running() const { return m_commandRunning; }

    Q_INVOKABLE void copy();
    Q_INVOKABLE void paste();
    Q_INVOKABLE void pasteSelection();
    Q_INVOKABLE void pasteText(const QString &text, bool confirmed = false);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearScreen();
    Q_INVOKABLE void resetTerminal();
    Q_INVOKABLE void scrollPages(double pages);
    Q_INVOKABLE void scrollTo(double fraction);
    Q_INVOKABLE void scrollToEdge(bool top);
    Q_INVOKABLE void jumpPrompt(int delta);
    Q_INVOKABLE bool copyLastOutput();
    Q_INVOKABLE void search(const QString &needle);
    Q_INVOKABLE void searchNext(bool older);
    Q_INVOKABLE void endSearch();
    Q_INVOKABLE void sendBytes(const QByteArray &bytes);
    Q_INVOKABLE void sendEscaped(const QString &text); // understands \n \e \x1b
    Q_INVOKABLE void zoomFont(double delta) { setFontSize(fontSize() + delta); }
    Q_INVOKABLE void resetFont() { setFontSize(0); }
    Q_INVOKABLE QString busyProcess() const; // empty while the shell is idle
    Q_INVOKABLE QString currentDirectory() const;
    Q_INVOKABLE QString screenText() const;

signals:
    void titleChanged();
    void cwdChanged();
    void gridChanged();
    void selectionChanged();
    void scrollChanged();
    void hoveredLinkChanged();
    void searchChanged();
    void progressChanged();
    void fontSizeChanged();
    void opaqueChanged();
    void preeditChanged();
    void runningChanged();
    void finished(int code);
    void bell();
    void painted();
    void typed(const QByteArray &bytes);
    void contextMenuRequested(double x, double y);
    void pasteNeedsConfirmation(const QString &text);
    void notification(const QString &title, const QString &body);
    void commandFinished(int exitCode, int seconds);

protected:
    void componentComplete() override;
    void geometryChange(const QRectF &n, const QRectF &o) override;
    void itemChange(ItemChange change, const ItemChangeData &data) override;
    void updatePolish() override;
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void keyPressEvent(QKeyEvent *e) override { key(e, e->isAutoRepeat() ? GHOSTTY_KEY_ACTION_REPEAT : GHOSTTY_KEY_ACTION_PRESS); }
    void keyReleaseEvent(QKeyEvent *e) override { if (!e->isAutoRepeat()) key(e, GHOSTTY_KEY_ACTION_RELEASE); }
    void inputMethodEvent(QInputMethodEvent *e) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery q) const override;
    void focusInEvent(QFocusEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override { mousePressEvent(e); }
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void hoverMoveEvent(QHoverEvent *e) override;
    void hoverLeaveEvent(QHoverEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    struct Row { QList<Vertex> back, front; };
    struct Placement { quint32 image; int layer, z; QRectF target, source; };
    struct Image { quint64 generation = 0; QImage pixels; };
    struct Mark { GhosttyTrackedGridRef ref; int exit = -1; };
    struct Span { int row, x0, x1; bool current; };

    // session
    void start();
    void readPty();
    void feed(const char *data, size_t len);
    void vt(const char *data, size_t len);
    void inlineImage(const QByteArray &args, const QByteArray &base64);
    void writePty(const QByteArray &bytes);
    void flushPty();
    void childExited(int code);
    void afterPrompt(const GhosttyTerminalSemanticPrompt &p);
    void installCallbacks();
    bool mode(GhosttyMode m) const;
    void applyColors();
    void applyConfig();
    void updateGrid();
    void updateMeta();
    // input
    void key(QKeyEvent *e, GhosttyKeyAction action);
    bool sendMouse(GhosttyMouseAction action, int button, QPointF pos, Qt::KeyboardModifiers mods, bool anyPressed);
    bool mouseTracked(Qt::KeyboardModifiers mods) const;
    QPoint cellAt(QPointF pos, bool clamp = true) const;
    bool gestureEvent(GhosttySelectionGestureEventType type, QPointF pos, Qt::KeyboardModifiers mods);
    void setSelection(const GhosttySelection *s);
    QString selectionText(const GhosttySelection *s) const;
    void updateLink(QPointF pos, Qt::KeyboardModifiers mods);
    QString linkAt(QPoint cell, QList<Span> *spans) const;
    void scrollBy(GhosttyTerminalScrollViewportTag tag, qint64 delta);
    void searchTick();
    // drawing
    void damage(bool all = false);
    void buildRow(int y, GhosttyRenderStateRowCells cells, const GhosttyRenderStateRowSelection *sel, bool prompt);
    void readImages();
    QColor phosphor(const GhosttyColorRgb &c, bool text, double against) const;
    void rect(QList<Vertex> &out, double x, double y, double w, double h, QColor c) const;
    void quad(QList<Vertex> &out, double x, double y, const AtlasRect &r, QColor c) const;

    GhosttyTerminal m_term = nullptr;
    GhosttyRenderState m_state = nullptr;
    GhosttyRenderStateRowIterator m_rowIt = nullptr;
    GhosttyRenderStateRowCells m_cellIt = nullptr;
    GhosttyRenderStateImageIterator m_imageIt = nullptr;
    GhosttyKeyEncoder m_keyEnc = nullptr;
    GhosttyKeyEvent m_keyEv = nullptr;
    GhosttyMouseEncoder m_mouseEnc = nullptr;
    GhosttyMouseEvent m_mouseEv = nullptr;
    GhosttySelectionGesture m_gesture = nullptr;
    GhosttySelectionGestureEvent m_gestureEv[4] = {};
    GhosttySearch m_search = nullptr;

    std::unique_ptr<Pty> m_pty;
    QSocketNotifier *m_readable = nullptr, *m_writable = nullptr;
    QByteArray m_out, m_tail, m_itermArgs, m_itermData;
    QString m_startDir, m_command, m_title, m_cwd, m_process;
    bool m_exited = false, m_waitKey = false, m_commandRunning = false;
    QElapsedTimer m_age, m_commandTimer, m_holdTimer, m_lastInput;
    QList<GhosttyTerminalSemanticPrompt> m_prompts;
    std::deque<Mark> m_marks;
    bool m_held = false, m_metaDirty = false;

    std::shared_ptr<GlyphCache> m_font;
    double m_fontOverride = 0, m_dpr = 1;
    int m_cols = 80, m_rows = 24, m_pad = 0;
    QList<Row> m_lines;
    bool m_all = true, m_geometryDirty = true;
    GhosttyRenderStateColors m_colors{};
    GhosttyRenderStateCursor m_cursor{};
    int m_cursorRow = -1;
    double m_phosphor = 0;
    bool m_opaque = false;
    QTimer m_blink, m_scrollTimer, m_searchTimer, m_metaTimer;
    bool m_blinkOn = true;
    QList<Placement> m_placements;
    QHash<quint32, Image> m_images;
    quint64 m_imageGeneration = 0;
    QHash<int, int> m_rowMarks; // viewport row -> exit code of the command there

    bool m_hasSelection = false, m_selecting = false;
    QPointF m_lastMouse;
    Qt::MouseButtons m_pressed;
    double m_wheel = 0;
    QString m_link, m_preedit;
    QList<Span> m_linkSpans, m_matchSpans;
    int m_searchTotal = 0, m_searchIndex = 0;
    int m_progress = -1;
    bool m_progressError = false;
    double m_scrollPos = 0, m_scrollLen = 1;
};
