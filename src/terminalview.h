// axeTerm - one terminal pane: shell, screen state, input and drawing. GPL-3.0-or-later.
#pragma once
#include "agent.h"
#include "bidi.h"
#include "config.h"
#include "glyphs.h"
#include "shellpty.h"
#include "tmux.h"
#include <QElapsedTimer>
#include <QFile>
#include <QPointer>
#include <QQuickItem>
#include <QSocketNotifier>
#include <QTimer>
#include <QJsonObject>
#include <deque>
#include <optional>
#include <functional>
#include <ghostty/vt.h>

struct Vertex { float x, y, u, v; uchar r, g, b, a; };

class TerminalView : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    Q_PROPERTY(QString cwd READ cwd NOTIFY cwdChanged)
    Q_PROPERTY(QString startDirectory MEMBER m_startDir)
    Q_PROPERTY(QString command MEMBER m_command)
    Q_PROPERTY(QString folder READ folder NOTIFY cwdChanged)       // its name, ~ for home
    Q_PROPERTY(QString process READ process NOTIFY processChanged)
    Q_PROPERTY(QString sshHost READ sshHost NOTIFY sshChanged)    // while logged in somewhere
    Q_PROPERTY(QString profile READ profile WRITE setProfile NOTIFY profileChanged)
    Q_PROPERTY(QString ruleProfile READ ruleProfile WRITE setRuleProfile NOTIFY profileChanged) // goes before, while its rule holds
    Q_PROPERTY(Config *config READ config NOTIFY profileChanged)
    // One of tmux's panes: no process of its own, and as large as tmux says.
    Q_PROPERTY(QString tmuxPane MEMBER m_tmuxPane NOTIFY tmuxChanged)
    Q_PROPERTY(Tmux *tmux READ tmux WRITE setTmux NOTIFY tmuxChanged)
    Q_PROPERTY(QSize fixedGrid READ fixedGrid WRITE setFixedGrid NOTIFY gridChanged)
    Q_PROPERTY(QString paneId READ paneId WRITE setPaneId) // set only while it is made
    Q_PROPERTY(QVariantMap agent READ agent NOTIFY agentChanged)  // empty while there is none
    // Given by scripts and plugins
    Q_PROPERTY(QString givenTitle MEMBER m_givenTitle NOTIFY givenChanged)
    Q_PROPERTY(QString givenBadge MEMBER m_givenBadge NOTIFY givenChanged)
    Q_PROPERTY(QString givenColor MEMBER m_givenColor NOTIFY givenChanged)
    Q_PROPERTY(bool hold MEMBER m_hold)
    Q_PROPERTY(bool readOnly MEMBER m_readOnly NOTIFY flagsChanged)
    Q_PROPERTY(bool mouseReporting MEMBER m_mouseReporting NOTIFY flagsChanged)
    Q_PROPERTY(bool alertWhenDone MEMBER m_alertWhenDone NOTIFY flagsChanged)
    Q_PROPERTY(bool copyMode MEMBER m_copyMode NOTIFY flagsChanged)
    Q_PROPERTY(QString stickyCommand READ stickyCommand NOTIFY stickyChanged) // whose output the top of the view is in
    Q_PROPERTY(double zoomedTo READ zoomedTo NOTIFY fontSizeChanged) // by the user; 0 if it is the size of its profile
    Q_PROPERTY(QString suggestion MEMBER m_suggestion NOTIFY suggestionChanged) // Right or End types it
    Q_PROPERTY(int commandUnderMouse MEMBER m_commandRow NOTIFY commandUnderMouseChanged) // its row in view, or -1
    Q_PROPERTY(bool logging READ logging NOTIFY flagsChanged)
    Q_PROPERTY(bool coprocess READ coprocess NOTIFY flagsChanged)
    Q_PROPERTY(bool bare READ bare WRITE setBare NOTIFY flagsChanged) // leaves its background to what is behind
    Q_PROPERTY(QSizeF cellSize READ cellSize NOTIFY gridChanged)
    Q_PROPERTY(QSize gridSize READ gridSize NOTIFY gridChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
    Q_PROPERTY(double scrollPosition READ scrollPosition NOTIFY scrollChanged)
    Q_PROPERTY(double scrollSize READ scrollSize NOTIFY scrollChanged)
    Q_PROPERTY(QString hoveredLink READ hoveredLink NOTIFY hoveredLinkChanged)
    Q_PROPERTY(int searchTotal READ searchTotal NOTIFY searchChanged)
    Q_PROPERTY(int searchIndex READ searchIndex NOTIFY searchChanged)
    Q_PROPERTY(int matchesShown READ matchesShown) // in view
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(bool progressError READ progressError NOTIFY progressChanged)
    Q_PROPERTY(double fontSize READ fontSize WRITE setFontSize NOTIFY fontSizeChanged)
    Q_PROPERTY(QString preedit READ preedit NOTIFY preeditChanged)
    Q_PROPERTY(QRectF cursorRect READ cursorRect NOTIFY cursorRectChanged)
    Q_PROPERTY(double displayScale MEMBER m_displayScale WRITE setDisplayScale NOTIFY displayScaleChanged)
    // How much a pixel font is enlarged; 1 for ordinary fonts.
    Q_PROPERTY(double pixelZoom READ pixelZoom NOTIFY zoomChanged)
    Q_PROPERTY(bool soft READ soft WRITE setSoft NOTIFY softChanged)
    Q_PROPERTY(bool opaque MEMBER m_opaque NOTIFY opaqueChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
public:
    explicit TerminalView(QQuickItem *parent = nullptr);
    ~TerminalView() override;

    QString title() const;
    Tmux *tmux() const { return m_tmux; }
    void setTmux(Tmux *t) { m_tmux = t; emit tmuxChanged(); }
    QSize fixedGrid() const { return m_fixedGrid; }
    void setFixedGrid(QSize s) { if (s == m_fixedGrid) return; m_fixedGrid = s; if (isComponentComplete()) updateGrid(); }
    Q_INVOKABLE void leaveTmux() { if (m_gate) m_gate->abandon(); } // before this pane goes: tabs of tmux hang on it, maybe in another window
    void tmuxSays(const Tmux::Said &what);  // about this pane; without a process if that is on another computer
    pid_t foreground() const;               // what is in front here, as a group; 0 or less if that is not known
    pid_t mainPid() const;                  // what this pane is about: its shell, or its only program
    void printed(const QByteArray &bytes);   // by the program in the pane, wherever that runs
    void toGateway(const QByteArray &bytes) { writePty(bytes); }
    QString profile() const { return m_profile; }
    QString ruleProfile() const { return m_ruleProfile; }
    void setProfile(const QString &name) { if (name != m_profile) { m_profile = name; followProfile(); } }
    void setRuleProfile(const QString &name) { if (name != m_ruleProfile) { m_ruleProfile = name; followProfile(); } }
    Config *config() const { return m_config ? m_config.data() : Config::instance(); }
    QString sshHost() const { return m_sshHost; }
    void setSsh(const QString &host, const QStringList &args);
    Q_INVOKABLE QString sshCommand() const; // another login to the same server, in the same folder
    Q_INVOKABLE void upload(const QStringList &files);
    Q_INVOKABLE void download(const QString &file, const QString &to = {});
    static QHash<QString, TerminalView *> &panes();
    static bool harmless(const QString &command); // nothing in it would be a key, such as Return
    QString paneId() const { return m_id; }
    void setPaneId(const QString &id);
    QString tmuxPane() const { return m_tmuxPane; }
    // For the next axeTerm, see session.h
    bool unsaved() const { return m_unsaved; }
    qint64 savedAgo() const { return m_savedAt.isValid() ? m_savedAt.elapsed() : INT_MAX; }
    qint64 quietFor() const { return m_printedAt.isValid() ? m_printedAt.elapsed() : INT_MAX; }
    void setSaved() { m_unsaved = false; m_savedAt.start(); }
    void touchSaved() { m_unsaved = true; }
    void park(bool on); // only the picture stays: nothing is read, written or told about its size
    void holdAgain();
    bool alive() const { return m_pty && !m_exited; }
    QString address() const { return m_address; } // where its programs expect us
    static QByteArray lastLines(const QByteArray &contents, int most);
    bool ended() const { return m_exited && m_tmuxPane.isEmpty(); }
    // most: how many lines, by the configuration if 0. lineOf: which line of the text each row on the screen is in
    QByteArray contents(bool *alternate, int most = 0, QList<int> *lineOf = nullptr) const;
    struct Pixels { quint32 id; int width, height, depth; QByteArray raw; };
    bool pictures(QList<Pixels> *all, bool last); // of the text, the lowest first; false: the same as last time, or too soon after it, unless this is the last chance
    // Lines hidden behind one that stands for them. How many went
    Q_INVOKABLE int fold(const QString &what); // selection, output (of the command in view, or the last one), all
    Q_INVOKABLE bool unfold(int row = -1);     // the one there in view, or all
    Q_INVOKABLE int clearAbove(const QString &what); // selection, prompt
    Q_INVOKABLE QVariantMap keepsake() const;
    Q_INVOKABLE void setBefore(const QVariantMap &pane); // as keepsake() described it
    Q_INVOKABLE void typeWhenReady(const QString &text);
    QVariantMap agent() const { return m_agent.map(); }
    static void installAccess();
    quint64 contentStamp() const { return m_stamp; }
    qsizetype textAfter(const GhosttyGridRef &ref) const;
    qsizetype textAfterCursor() const;
    QList<std::pair<qsizetype, qsizetype>> chosenParts() const; // where each begins, counted from the end, and how long it is // for screen readers
    qint64 lastFocus() const { return m_lastFocus; }
    // As if the program had printed it.
    Q_INVOKABLE void printForTest(const QByteArray &b) { feed(b.constData(), size_t(b.size())); updateMeta(); damage(); }
    void watchForTest() { watchAgent(); }
    QVariantMap drawnForTest(int column, int row); // what lies in the middle of a cell: the color behind, the block of it, and where in the atlas its character is from
    void agentHook(const QString &name, const QJsonObject &event);
    void programStatus(const QString &id, const Report &r);
    void agentStatus(const QString &name, const QString &state, const QString &text, const QString &task);
    Q_INVOKABLE void agentSeen();
    // The last command: command, output, exit_code, running
    Q_INVOKABLE QVariantMap lastRun(bool withOutput = true) const;
    // Every finished command in the scrollback, or those the selection touches: command, output
    Q_INVOKABLE QVariantList runs(bool selected) const;
    Q_INVOKABLE QVariantMap runAt(int row, bool output = true) const; // the one whose prompt is there in view
    Q_INVOKABLE QString typedNow() const;         // at the prompt, up to a cursor with nothing behind it
    QString folder() const;
    QString process() const { return m_process; }
    bool logging() const { return m_log.isOpen(); }
    bool bare() const { return m_bare; }
    void setBare(bool on) { if (on == m_bare) return; m_bare = on; damage(true); emit flagsChanged(); }
    QString cwd() const { return m_sshHost.isEmpty() ? m_cwd : m_remoteDir; }
    QSizeF cellSize() const;
    QSize gridSize() const { return {m_cols, m_rows}; }
    bool hasSelection() const { return m_hasSelection; }
    double scrollPosition() const { return m_scrollPos; }
    double scrollSize() const { return m_scrollLen; }
    QString hoveredLink() const { return m_link; }
    int searchTotal() const { return m_searchTotal; }
    int searchIndex() const { return m_searchIndex; }
    int matchesShown() const { return int(m_matchSpans.size()); }
    int progress() const { return m_progress; }
    bool progressError() const { return m_progressError; }
    double fontSize() const;
    double zoomedTo() const { return m_fontOverride; }
    void setFontSize(double s);
    double pixelZoom() const { return m_zoom; }
    bool soft() const { return m_soft; }
    void setSoft(bool on);
    void setDisplayScale(double s);
    QString preedit() const { return m_preedit; }
    QRectF cursorRect() const;
    Q_INVOKABLE double rowTop(int row) const { return m_padY / m_dpr + row * cellSize().height(); }
    bool running() const { return m_commandRunning; }

    Q_INVOKABLE void copy();
    Q_INVOKABLE void paste();
    Q_INVOKABLE void pasteSelection();
    Q_INVOKABLE bool pasteText(const QString &text, bool confirmed = false);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearScreen();
    Q_INVOKABLE void resetTerminal();
    Q_INVOKABLE void scrollPages(double pages);
    Q_INVOKABLE void scrollTo(double fraction);
    Q_INVOKABLE QString momentInView() const; // when what is at the top was printed, and by which command
    Q_INVOKABLE void scrollToEdge(bool top);
    Q_INVOKABLE void jumpPrompt(int delta);
    Q_INVOKABLE bool copyLastOutput();
    Q_INVOKABLE bool selectOutput();  // of the last command
    Q_INVOKABLE bool selectCommand(); // the one at the prompt, or the last one
    Q_INVOKABLE void clearScrollback() { insert("\x1b[3J"); damage(true); } // and nothing else
    Q_INVOKABLE void resetCharset() { insert("\x1b(B\x1b)B\x0f"); damage(true); }
    Q_INVOKABLE void search(const QString &needle);
    Q_INVOKABLE void searchNext(bool older);
    Q_INVOKABLE void endSearch();
    Q_INVOKABLE bool sendBytes(const QByteArray &bytes); // false if the pane is read-only
    Q_INVOKABLE void sendEscaped(const QString &text); // understands \n \e \x1b
    Q_INVOKABLE void zoomFont(double delta) { setFontSize(fontSize() + delta); }
    Q_INVOKABLE void resetFont() { setFontSize(0); }
    Q_INVOKABLE void setPointSize(double s) { setFontSize(s); }
    Q_INVOKABLE void clearSelection() { if (m_hasSelection) setSelection(nullptr); }
    Q_INVOKABLE QString selectedText() const { return m_hasSelection ? selectionText(nullptr) : QString(); }
    Q_INVOKABLE void scrollLines(int n) { scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA, n); }
    // Selecting with the keyboard: move by a word like "left" or "page_up".
    Q_INVOKABLE void adjustSelection(const QString &how);
    Q_INVOKABLE void startCopyMode();
    Q_INVOKABLE void setMark();
    Q_INVOKABLE bool jumpMark(int step, bool notes = false, bool any = false); // any: prompts as well
    Q_INVOKABLE void pasteSlowly();
    Q_INVOKABLE QStringList completions() const; // how the word before the cursor went on elsewhere
    Q_INVOKABLE QString wordAtCursor() const;
    Q_INVOKABLE QVariantMap inspect() const;
    Q_INVOKABLE QVariantList find(const QString &needle, int limit) const; // lines, the latest first: { line, same }, same: how many like it came later
    Q_INVOKABLE void searchFor(const QString &needle, const QString &line, int same); // and goes to that one
    Q_INVOKABLE void pasteEscaped(); // quoted, so that a shell takes it as one word
    Q_INVOKABLE QString saveOutput(); // screen and scrollback to a file; its path, or nothing
    Q_INVOKABLE QString toggleLog();  // everything printed from now on; the path, or nothing when it ends
    Q_INVOKABLE QString busyProcess() const; // what would be lost if this ended now; empty while the shell is idle
    QString shellJob() const;                // the same, but of a shell only
    Q_INVOKABLE QStringList unfinished() const; // all that ends with this pane: also what is suspended, or in the background
    Q_INVOKABLE QString currentDirectory() const;
    Q_INVOKABLE QString screenText() const;
    // Marks somebody set, the latest first: note, text, row
    Q_INVOKABLE void addMark(const QString &note);
    Q_INVOKABLE QVariantList marks() const;
    Q_INVOKABLE void forgetMarks();
    Q_INVOKABLE void scrollToRow(int row);
    Q_INVOKABLE bool showSelection();
    Q_INVOKABLE QStringList links() const;
    Q_INVOKABLE QString noteAt(int row) const { return m_rowTimes.value(row); } // what is at the right edge there
    Q_INVOKABLE void follow(const QString &link) { openLink(link); }
    QRect linkCells() const { return m_linkSpans.isEmpty() ? QRect() : QRect(m_linkSpans[0].x0, m_linkSpans[0].row, m_linkSpans[0].x1 - m_linkSpans[0].x0 + 1, 1); } // the first line of the one pointed at
    Q_INVOKABLE bool copyAs(const QString &how);     // styled, html, codes, line, base64
    Q_INVOKABLE QString pasteAs(const QString &how, const QString &file = {}); // line, spaces, base64, decoded, plain, file; what went wrong
    Q_INVOKABLE void restart();
    QString stickyCommand() const { return m_sticky; }
    Q_INVOKABLE void showSticky() { if (m_stickyRow >= 0) scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW, m_stickyRow); }
    Q_INVOKABLE bool smartSelect(int column, int row);
    Q_INVOKABLE bool smartSelectAtMouse() { if (m_lastMouse.isNull()) return false; const QPoint c = cellAt(m_lastMouse); return smartSelect(c.x(), c.y()); }
    // What programs switch: { name, on }
    Q_INVOKABLE QVariantList modes() const;
    Q_INVOKABLE void setMode(const QString &name, bool on);
    Q_INVOKABLE void printPaper(const QString &what);    // screen, selection, all
    Q_INVOKABLE QString saveRecording(const QString &file = {}); // of the replay, as asciinema does; its path
    Q_INVOKABLE void forgetFrames();
    Q_INVOKABLE QString pretty(const QString &how) const; // the selection, as json, decoded or encoded; empty if it is not
    Q_INVOKABLE void listJobs();        // answers with jobsListed: pid, cpu, name
    Q_INVOKABLE void endJob(int pid);   // one of those
    Q_INVOKABLE bool startCoprocess(const QString &command);
    Q_INVOKABLE void stopCoprocess();
    bool coprocess() const { return m_co; }
    Q_INVOKABLE void typePassword(const QString &name, bool anyway = false);
    bool asksForSecret() const;
    // Instant replay: how the screen looked at, grid, data
    void remember();                 // what is on the screen now, for the replay
    void forgetPictures() { m_picturesKept.clear(); m_picturesAt.invalidate(); m_unsaved = true; } // they are not in any file
    Q_INVOKABLE int frames() const { return int(m_frames.size()); }
    Q_INVOKABLE double framesGone() const { return double(m_framesGone); } // how many made room for later ones
    Q_INVOKABLE QVariantMap frame(int i) const;
    Q_INVOKABLE void showFrame(const QByteArray &data);
    Q_INVOKABLE void showMore(const QByteArray &data) { feed(data.constData(), size_t(data.size())); damage(true); }
    QStringList visibleRows() const; // exactly what is in view, empty rows included

signals:
    void titleChanged();
    void processChanged();
    void flagsChanged();
    void framesForgotten();
    void inputBlocked();
    void commandStarted(const QString &command);
    void copied(const QString &text);
    void agentChanged();
    void sshChanged();
    void profileChanged();
    void tmuxChanged();
    void tmuxStarted(Tmux *tmux);
    void uploadAsked(const QStringList &files);
    void said(const QString &text);
    void agentTurned(const QString &from, const QString &to); // a new state
    void givenChanged();
    void cwdChanged();
    void gridChanged();
    void selectionChanged();
    void scrollChanged();
    void hoveredLinkChanged();
    void searchChanged();
    void progressChanged();
    void fontSizeChanged();
    void opaqueChanged();
    void zoomChanged();
    void softChanged();
    void displayScaleChanged();
    void preeditChanged();
    void cursorRectChanged();
    void cursorJumped(const QRectF &from, const QRectF &to); // in this item's units
    void runningChanged();
    void finished(int code);
    void bell();
    void painted();
    void printed(); // by the program, and not because of something we did: news for whoever is not looking
    void takenUp(); // what runs in here went on without us
    void typed(const QByteArray &bytes);
    void captured(const QString &line);
    void jobsListed(const QVariantList &jobs);
    void pageWanted(const QString &url);
    void passwordDoubtful(const QString &name);
    void secretWanted();
    void suggestionChanged();
    void commandUnderMouseChanged();
    void commandDoubtful(const QString &command); // nothing was sent yet
    void stickyChanged();
    void contextMenuRequested(double x, double y);
    void pasteNeedsConfirmation(const QString &text);
    void notification(const QString &title, const QString &body);
    void commandFinished(int exitCode, int seconds, const QString &command);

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
    struct Row { QList<Vertex> back, front; bool blinks = false; Bidi order; };
    struct Placement { quint32 image; int layer, z; QRectF target, source; };
    struct Image { quint64 generation = 0; QImage pixels; };
    struct Mark { GhosttyTrackedGridRef ref = nullptr; int exit = -1; qint64 at = 0; int ms = -1; bool manual = false; QString note, command; QByteArray fold; GhosttyTrackedGridRef end = nullptr; bool whole = false; }; // fold: the lines this one stands for. end: the cell behind the output, or with "whole" its last one
    static void drop(const Mark &m) { ghostty_tracked_grid_ref_free(m.ref); ghostty_tracked_grid_ref_free(m.end); }
    void outputEnds();
    QByteArray m_longCommand;
    bool m_outputEnds = false, m_halfCode = false; // seen in what is being read; a code (OSC) goes on in the next piece
    struct Frame { qint64 at; QSize grid; QByteArray packed; };
    struct Span { int row, x0, x1; bool current; bool operator==(const Span &) const = default; };
    static QString trimmedLink(QString link); // without what belongs to the sentence around it

    // session
    void start();
    void listenToPty();
    void showPast(const QByteArray &text, const QByteArray &alternate, const QByteArray &pictures, bool lives);
    void takeUp(int fd, pid_t pid);
    QByteArray agreed() const;
    void resumeBare(const QJsonObject &h);
    int lastRowWithText(int none = 0) const; // of the screen, not the scrollback
    GhosttyTrackedGridRef m_watched = nullptr;
    struct Text { QJsonObject head; QList<QByteArray> lines; QList<QJsonObject> marks; int watch = -1; QMap<int, QByteArray> pictures; }; // watch: the line to have in view
    static Text parse(const QByteArray &contents);
    static QList<QByteArray> styles(const QList<QByteArray> &lines, qsizetype count);
    static int hide(Text &t, const QList<std::pair<int, int>> &ranges);
    bool wraps(GhosttyPointTag where, uint32_t y) const;
    std::pair<int, int> typedIn(GhosttyPointTag where, uint32_t y) const;
    void sayWhatWasTyped(const QJsonArray &typed);
    void replay(const Text &t);
    void resume(const Text &t);
    static QMap<int, QByteArray> placed(const QJsonArray &places, const QByteArray &pictures); // by line: the codes that put them there
    bool rework(const std::function<int(Text &, const QList<int> &)> &edit, int *result = nullptr);
    void typeLater();
    bool readPty();
    void feed(const char *data, size_t len);
    void vt(const char *data, size_t len);
    void dropPlaces();
    QByteArray halfway() const; // what there is of a code, or of a character, whose end has not come yet
    QByteArray setAside();      // the same, to be written again after codes of ours
    void insert(const QByteArray &codes); // ours, between two of the program's
    bool m_feeding = false;
    void inlineImage(const QByteArray &args, const QByteArray &base64);
    void writePty(const QByteArray &bytes);
    void flushPty();
    void childExited(int code);
    void afterPrompt(const GhosttyTerminalSemanticPrompt &p);
    void installCallbacks();
    bool mode(GhosttyMode m) const;
    bool writeUser(const QByteArray &bytes); // what the user does, unlike the terminal's own answers
    bool pull(const Trigger &t, const QRegularExpressionMatch &m, const QString &line);
    QByteArray formatted(GhosttyFormatterFormat how, const GhosttySelection &s) const;
    void tellCoprocess(const char *data, size_t len);
    void stampTime();
    void lookForSticky();
    void lookForMarks();
    void holdPicture(bool on);
    bool capture();
    void writeLog(const char *data, size_t len);
    void closeLog();
    void archive() const;
    QStringList scpOptions() const;
    void copyFiles(const QStringList &args, const QString &before, const QString &after, const QString &failed);
    void watchOutput(const char *data, size_t len);
    void answerQuestion();
    QString shownLine(const QByteArray &raw) const; // as it stands on the screen: without codes and what was painted over
    QString openLog(const QString &dir, const QString &program = {});
    // As it reads, and in which cells each unit of it is: y * columns + x, from and to
    struct Line { QString text; QList<std::pair<int, int>> cells; qsizetype written = 0; }; // written: up to the last cell that has something
    Line lineText(int first, int last) const;
    Line lineAt(int row) const; // with the rows it is wrapped onto
    static int unitAt(const Line &l, int cell); // -1 behind its end
    QList<Span> spansOf(const Line &l, int from, int to) const;
    void startsTyping();
    void moveCursorTo(QPoint cell);
    void openLink(const QString &link);
    void copyModeKey(QKeyEvent *e);
    bool lastOutput(GhosttySelection &s) const;
    bool commandOf(const Mark &m, GhosttySelection &s, uint32_t until) const;
    bool outputOf(const Mark &m, GhosttySelection &s, uint32_t until) const; // until: the row of the next prompt
    QString typedCommand(bool toCursor = false) const;
    Mark *lastPrompt();
    static QString cluster(const GhosttyGridRef &r);
    void changeAgent(const Agent &to);
    void watchAgent();
    void showReports();
    bool settleReports();
    void tellAccess();
    QPoint m_toldCursor{-1, -1};
    int m_clusters = -1; // whether joined characters are one, as last told to the terminal
    void selectAt(GhosttySelection &s);
    void put(const QString &text);
    QColor readable(QColor f, const QColor &b) const;
    void applyColors();
    void applyConfig();
    void updateGrid();
    void updateMeta();
    // input
    void key(QKeyEvent *e, GhosttyKeyAction action);
    bool sendMouse(GhosttyMouseAction action, int button, QPointF pos, Qt::KeyboardModifiers mods, bool anyPressed);
    bool mouseTracked(Qt::KeyboardModifiers mods, bool wheel = false) const;
    bool barred(const char *what) const { return m_barred.contains(QLatin1String(what)); } // programs-may-not
    QStringList m_barred;
    QPoint cellAt(QPointF pos, bool clamp = true) const;
    bool gestureEvent(GhosttySelectionGestureEventType type, QPointF pos, Qt::KeyboardModifiers mods);
    void setSelection(const GhosttySelection *s);
    void checkSelection();
    void beginAtCursor(); // of copy mode
    void selected(); // with the mouse, and done
    QString selectionText(const GhosttySelection *s) const;
    void updateLink(QPointF pos, Qt::KeyboardModifiers mods);
    QString linkAt(QPoint cell, QList<Span> *spans) const;
    void scrollBy(GhosttyTerminalScrollViewportTag tag, qint64 delta);
    void searchTick();
    // drawing
    void damage(bool all = false);
    bool buildRow(int y, GhosttyRenderStateRowCells cells, const GhosttyRenderStateRowSelection *sel, Line line, bool ordered); // false: some of it runs from right to left, once more please
    Bidi orderOf(const Line &l) const;
    Bidi orderAt(uint32_t row) const; // of the screen with its scrollback
    QList<QList<GhosttySelection>> blockRows(const GhosttySelection &s, bool *turned) const;
    Line shownText(int y, GhosttyRenderStateRowCells cells) const;
    QPointF meant(QPointF pos) const; // where that would be if all text ran from left to right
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

    std::unique_ptr<Pty> m_pty, m_parked; // parked: another axeTerm has it now, or will have in a moment
    std::optional<int> m_endedMeanwhile;
    QSocketNotifier *m_readable = nullptr, *m_writable = nullptr;
    QByteArray m_later;              // typed once the shell is ready
    bool m_replaying = false;        // what is written now is old: prompts in it are no news
    bool m_byLine = false, m_answered = false; // a question at the end of m_line has been dealt with
    QTimer m_asking;
    static constexpr qint64 kAnswerRest = 200; // ms between two answers of one trigger
    bool m_leaving = false, m_unsaved = false;
    struct { bool direct = false; QString title, command; QVariantList reports; QString log; bool readOnly = false; QString jobs; bool gate = false, alert = false, noMouse = false; QString address; QByteArray rest, tail, unsent, slow; QVariantMap agent; QByteArray bare; } m_before; // of a program that is taken over
    QElapsedTimer m_savedAt, m_printedAt, m_disturbed; // the last: a new size, the keyboard gone. Programs draw again then
    bool m_news = false;
    QByteArray m_out, m_tail, m_itermArgs, m_itermData;
    QString m_startDir, m_command, m_title, m_cwd, m_process;
    bool m_exited = false, m_waitKey = false, m_commandRunning = false;
    QElapsedTimer m_age, m_commandTimer, m_holdTimer, m_lastInput;
    qint64 m_ranBefore = 0; // how long the command had run when it was taken over
    QList<GhosttyTerminalSemanticPrompt> m_prompts;
    std::deque<Mark> m_marks;
    bool m_held = false, m_captured = false, m_metaDirty = false; // a program asked us to wait; what it had finished before is not drawn yet

    std::shared_ptr<GlyphCache> m_font;
    double m_fontOverride = 0, m_dpr = 1;
    int m_cols = 80, m_rows = 24, m_padX = 0, m_padY = 0;
    QList<Row> m_lines;
    bool m_all = true, m_geometryDirty = true;
    GhosttyRenderStateColors m_colors{};
    GhosttyRenderStateCursor m_cursor{};
    QRectF m_cursorShown; // where the window was told that it is
    int m_cursorRow = -1;
    double m_phosphor = 0;
    bool m_opaque = false, m_soft = false;
    double m_zoom = 1, m_displayScale = 0;
    QTimer m_blink, m_scrollTimer, m_searchTimer, m_metaTimer;
    bool m_blinkOn = true, m_blinkDrawn = true;
    QList<Placement> m_placements;
    QHash<quint32, Image> m_images;
    quint64 m_imageGeneration = 0;
    QByteArray m_picturesKept = "?"; // which ones are on the disk
    QElapsedTimer m_picturesAt;
    qint64 m_picturesRest = 0; // ms until it is their turn again
    QList<std::pair<uint32_t, QJsonObject>> places() const; // of the pictures on this screen: the row, and what else there is to know
    QHash<int, int> m_rowMarks; // viewport row -> exit code of the command there

    bool m_smart = false, m_hasSelection = false, m_selecting = false;
    QPointF m_lastMouse;
    QPoint m_pressCell{-1, -1};
    bool m_copyMode = false, m_copyAnchored = false, m_textBlinkOn = true;
    QByteArray m_slow;
    QTimer m_slowTimer, m_textBlink, m_idle;
    QList<QByteArray> m_promptCommands;
    bool m_blockDrag = false; // begun with Alt
    bool m_blockChosen = false; // the selection is one, and its columns are those on the screen
    QString m_lastKey, m_lastCommand, m_sshHost, m_remoteDir;
    QStringList m_sshArgs;
    bool m_pwdFresh = false, m_direct = false, m_hold = false;
    pid_t m_first = 0; // of a pane of tmux on this computer: the process it began with,
    QString m_tty;     // and its terminal
    QList<int> m_shellJobs; // groups of processes that the shell calls its jobs, as of its last prompt
    void setShellJobs(const QString &numbers);
    struct { GhosttyCursorStyle style = GHOSTTY_CURSOR_STYLE_BLOCK_HOLLOW; bool blinks = false; } m_shape; // of the cursor as the program wants it; hollow: not known yet
    QByteArray manner() const; // the codes for it, and for the colors a program has set
    QString inFront() const;
    bool leadsToTmux() const; // tmux -CC runs in here, although it did not begin with us
    void openGate();          // from now on tmux speaks here, and no program
    QString m_profile, m_ruleProfile;
    QPointer<Config> m_config;
    void followProfile();
    QString m_tmuxPane;
    QPointer<Tmux> m_tmux;  // whose pane this is
    Tmux *m_gate = nullptr; // whose gateway this is
    QSize m_fixedGrid;
    QList<QByteArray> m_unknown;
    int m_lastExit = -1;
    QString m_id, m_givenTitle, m_givenBadge, m_givenColor;
    QString m_address; // where the program in here expects axeTerm
    Agent m_agent;
    QList<std::pair<QString, Report>> m_reports; // by id, the latest last
    quint64 m_stamp = 1;
    qint64 m_lastFocus = 0;
    bool m_agentSigns = false;          // its title shows whether it works
    QElapsedTimer m_agentBurst, m_agentOutput, m_agentAge;
    bool m_agentAsked = false;          // somebody typed something into it
    QTimer m_agentQuiet;
    bool m_readOnly = false, m_mouseReporting = true, m_alertWhenDone = false, m_bare = false;
    QFile m_log;
    QByteArray m_line;           // the line of output that triggers wait for
    QHash<QString, qint64> m_pulled; // when each trigger last did something
    class QProcess *m_co = nullptr;
    QSet<int> m_jobs;                // as last listed
    bool m_listing = false;
    QString m_sticky;
    qint64 m_stickyRow = -1;
    bool m_secret = false;
    QByteArray m_logLine;
    bool m_logPart = false; // the file has the beginning of this line already
    void logLine(QByteArray b, bool whole);
    void logSize(int cols, int rows);
    bool logHolds();
    QString m_logFormat;
    QStringDecoder m_logText{QStringDecoder::Utf8};
    QElapsedTimer m_logClock;
    int m_run = 0;                   // counts restarts
    std::deque<Frame> m_frames;
    void keepFrames(qsizetype limit);
    static qsizetype framesLimit(const Config *c); // bytes; 0: none are kept
    qsizetype m_framesSize = 0;
    quint64 m_framesGone = 0;
    size_t m_lastFrame = 0;
    QTimer m_frameTimer, m_holdEnds;
    struct Stamp { GhosttyTrackedGridRef ref; qint64 at; };
    std::deque<Stamp> m_times;       // what is printed below one, until the next, is as old as it says
    // Options the drawing code asks for in every row
    struct Drawing {
        double contrast = 1, faint = 0.5, cursorOpacity = 1;
        int cursorThickness = 0;
        bool textBlink = true, smartCursor = false, ownCursor = false, cursorBlink = true;
        GhosttyCursorStyle cursorStyle = GHOSTTY_CURSOR_STYLE_BLOCK;
        double strike = 0, cellOpacity = 1;
        bool reach = true, trail = false;
        bool bidi = true, boldBright = false, guide = false, hideUnfocused = false, times = false, lineTimes = false;
        QColor bold, search, searchSelected, searchText, searchSelectedText, link, underline, guideColor;
        QList<Trigger> highlights;
    } m_look;
    QHash<int, QString> m_rowTimes;
    Qt::MouseButtons m_pressed;
    bool m_unechoed = false; // typed, and nothing was printed since
    bool m_reported = false; // the program knows of a button that is down
    QString m_suggestion;
    int m_commandRow = -1, m_hoverRow = -1;
    void lookForCommand(QPointF pos);
    bool m_rightAlt = false;         // the one held down
    double m_wheel = 0;
    QString m_link, m_preedit;
    QList<Span> m_linkSpans, m_matchSpans;
    bool m_searchNew = false; // nothing chosen yet
    int m_searchTotal = 0, m_searchIndex = 0;
    QString m_searchLine; // still to go to
    int m_searchSame = 0;
    void goToSearchedLine();
    int m_progress = -1;
    QTimer m_progressTimer;          // without news for so long, whoever reported it is gone
    bool m_progressError = false;
    double m_scrollPos = 0, m_scrollLen = 1;
};
