// axeTerm - configuration file, themes and key bindings. GPL-3.0-or-later.
#pragma once
#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QKeyCombination>
#include <QKeyEvent>
#include <QQmlPropertyMap>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <array>
#include <functional>
#include <optional>

struct Theme {
    QColor background{"#0d1017"}, foreground{"#d5d9e0"}, cursor, cursorText, selectionBackground, selectionForeground;
    std::array<QColor, 256> palette;
};

// How a look colors its screen. Programs see an ordinary black terminal; what
// they draw becomes light of one color, as in cool-retro-term.
struct Tint {
    bool on = false;
    double background[3] = {}, font[3] = {1, 1, 1};
    double chroma = 0; // 0: a single color, 1: programs' own hues shine through
    QColor map(const QColor &c) const;
};

// A built-in look, or one of the user's from the looks folder.
struct Look {
    QString name, title;
    QHash<QString, QVariant> values;
    QList<QPair<QString, QString>> colors; // background, palette and the like
    bool own = false;
};

// iTerm2-style: something to do when a line of output matches.
struct Trigger {
    QString kind; // highlight, highlight-line, notify, bell, mark, title, send, password, run, capture, stop
    QColor color;
    QRegularExpression pattern;
    QString text; // what to send, run, show ...
};

// iTerm2 calls it automatic profile switching: how a pane looks while a condition holds.
struct Rule {
    QString what; // folder | process | title | host
    QRegularExpression pattern;
    QVariantMap then;
};

// The file is Ghostty-style `key = value`. Every option is mirrored in `opts`
// under its camelCase name ("font-size" -> opts.fontSize), which QML binds to.
class Config : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQmlPropertyMap *opts READ opts CONSTANT)
    Q_PROPERTY(QString path READ path CONSTANT)
    Q_PROPERTY(QString name READ name CONSTANT) // of the profile; empty for the main one
    Q_PROPERTY(QStringList errors READ errors NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(bool tinted READ tinted NOTIFY changed)
    Q_PROPERTY(double fontPixels READ fontPixels NOTIFY changed)
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(bool dark READ dark NOTIFY changed)
public:
    void flush(); // writes down what was changed, and waits until it is there
    int sequencesAsOf() const { return m_sequencesAsOf; } // another number when they have changed, or belong to somebody else
    static Config *instance();
    explicit Config(const QString &path, QObject *parent = nullptr);
    // A profile: its own file on top of everything the main one says.
    Config(const QString &path, Config *base);
    Q_INVOKABLE QStringList profiles() const;
    // The main configuration for "" and for names that do not exist.
    Q_INVOKABLE Config *profile(const QString &name);
    Q_INVOKABLE QString createProfile(const QString &title);
    Q_INVOKABLE bool deleteProfile(const QString &name);
    QString name() const { return m_name; }

    QQmlPropertyMap *opts() const { return m_opts; }
    QString path() const { return m_path; }
    QStringList errors() const { return m_unsaved.isEmpty() ? m_errors : QStringList(m_unsaved) + m_errors; }
    const Theme &theme() const { return m_theme; }
    bool tinted() const { return m_tint.on; }
    const Tint &tint() const { return m_tint; }
    // Colors chosen by hand, which a look leaves alone. 0 to 255 are the palette.
    enum { Background = -1, Foreground = -2, Cursor = -3, None = -4 };
    bool literal(int which) const { return m_literal.contains(which); }
    QColor background() const { return m_tint.on && !literal(Background) ? m_tint.map(m_theme.background) : m_theme.background; }
    QColor foreground() const { return m_tint.on && !literal(Foreground) ? m_tint.map(m_theme.foreground) : m_theme.foreground; }
    double fontPixels() const;
    QColor accent() const;
    bool dark() const { return background().lightnessF() < 0.5; }
    Q_INVOKABLE QVariant value(const QString &key) const;
    QStringList list(const QString &key) const { return m_lists.value(key); }

    const QList<Trigger> &triggers() const { static const QList<Trigger> none; return value("triggers").toBool() ? m_triggers : none; }
    // One more line in the file. What was wrong with it, or nothing.
    Q_INVOKABLE QString addLine(const QString &key, const QString &value);
    // Bindings of several chords. `typed` collects them; pending: more must follow.
    QString sequenceFor(QList<QKeyCombination> &typed, const QKeyEvent *e, bool *pending) const;
    Qt::KeyboardModifiers remapped(Qt::KeyboardModifiers held) const;
    // Empty when the chord is not bound.
    QString actionFor(const QKeyEvent *e) const;

    Q_INVOKABLE void reload();
    void setListed(const QString &key, const QString &value, bool on);
    Q_INVOKABLE QColor ink(int index) const;
    // Untinted: signs that have to differ, also on a screen of one color.
    Q_INVOKABLE QColor signal(int index) const { return m_theme.palette[size_t(qBound(0, index, 255))]; }
    // Changes one line of the file and leaves every other line alone.
    Q_INVOKABLE bool set(const QString &key, const QVariant &value); // false if there is no such option
    Q_INVOKABLE void applyLook(const QString &name);
    Q_INVOKABLE void nextLook();
    Q_INVOKABLE QVariantList looks() const;
    // Back to what the look says. The line stays in the file as a comment.
    Q_INVOKABLE void unset(const QString &key);
    Q_INVOKABLE bool isSet(const QString &key) const; // "palette#3" for one of the palette
    Q_INVOKABLE QColor color(const QString &which) const; // "text", "screen" or a palette index
    Q_INVOKABLE QColor colorOption(const QString &key) const; // invalid while the option is empty
    Q_INVOKABLE QVariantList entries(const QString &key) const; // snippet and profile: name, value
    Q_INVOKABLE QVariantMap rulesFor(const QString &folder, const QString &process, const QString &title, const QString &host = {}) const;
    Q_INVOKABLE void setPalette(int index, const QColor &color);
    Q_INVOKABLE QString saveLook(const QString &title);
    Q_INVOKABLE bool hasLook(const QString &title) const; // one of your own, by exactly this name
    Q_INVOKABLE void deleteLook(const QString &name);
    // Accepts a look file or a profile exported from cool-retro-term.
    Q_INVOKABLE QString importLook(const QUrl &file);
    // Copies the settings of an installed cool-retro-term. Says what happened.
    Q_INVOKABLE QString importCrt(bool *ok = nullptr);
    Q_INVOKABLE QStringList themes() const;
    Q_INVOKABLE QStringList monospaceFonts() const;
    Q_INVOKABLE QString shortcutFor(const QString &action) const;
    Q_INVOKABLE QString menuKey(const QString &action) const;
    // The shortcut editor. An action it changes has that one shortcut; key 0 is none.
    Q_INVOKABLE bool setShortcut(const QString &action, int key, int modifiers);
    Q_INVOKABLE QString begins(int key, int modifiers, const QString &action) const; // a longer shortcut, of another action
    Q_INVOKABLE void resetShortcut(const QString &action);
    Q_INVOKABLE bool shortcutChanged(const QString &action) const;
    Q_INVOKABLE QString actionForChord(int key, int modifiers) const;
    Q_INVOKABLE QVariantList themeSwatch(const QString &name) const;

signals:
    void changed();
    void profilesChanged();
    void said(const QString &text); // for the person in front

private:
    struct Sequence { QList<QKeyCombination> keys; QString action; bool operator==(const Sequence &) const = default; };
    void load();
    void readFile(const QString &path, int depth, const QHash<QString, QVariant> &kinds, QHash<QString, QVariant> &user);
    void loadLooks();
    QString looksDir() const;
    const Look *look(const QString &name) const;
    void ensureFile();
    std::optional<Theme> loadTheme(const QString &name) const;
    void buildColors();
    void setThemeColor(const QString &key, const QColor &color);
    static Tint makeTint(const QHash<QString, QVariant> &v);
    static bool applyThemeLine(Theme &t, const QString &key, const QString &value);
    void bind(const QString &spec);
    struct Keys { QList<QPair<QKeyCombination, QString>> one; QList<Sequence> several; };
    static QString bindIn(Keys &keys, const QString &spec);
    static QString sequenceName(const Sequence &s); // as the file has it
    static void keysOf(const QString &path, const QStringList &lines, Keys &keys, int depth);
    bool replaceBindings(const QString &action, const QString &chord, bool reset);

    void init();
    static QString profileFile(const QString &name);
    QString m_path, m_name;
    Config *m_base = nullptr;
    QHash<QString, Config *> m_profiles;
    QQmlPropertyMap *m_opts;
    QHash<QString, QVariant> m_values, m_user;
    QList<Look> m_looks;
    QHash<QString, QStringList> m_lists;
    QStringList m_errors;
    QString m_unsaved;             // why the file could not be written; what was changed is still in m_pending or m_left
    using Change = std::function<void(QStringList &lines)>; // of the file. Its result must be the same whenever it is made
    void save();                   // the same as flush(), in the background
    bool write(const QList<Change> &changes);
    bool change(const Change &c);
    static QByteArray rewritten(const QByteArray &all, const QList<Change> &changes);
    static void setLine(const QString &path, QStringList &lines, const QString &key, const QString &text);
    static bool readText(const QString &path, QByteArray *all); // as it is, or will be in a moment
    static bool setsLater(const QString &file, const QString &key, int index, int depth = 0);
    void tellIncluded(const QStringList &keys, int index = -1);
    using ColorLines = QList<QPair<QString, QString>>;
    struct Painted { Theme theme; Tint tint; QSet<int> literal; QStringList wrong; bool found = true; };
    Painted paint(const QHash<QString, QVariant> &values, const QList<ColorLines> &lines) const;
    Theme m_theme;
    Tint m_tint;
    QList<QPair<QString, QString>> m_themeLines, m_lookLines, m_inherited;
    QHash<QString, QVariant> effective() const { return m_user; } // what was asked for, without defaults and looks
    QSet<int> m_literal;
    QList<QPair<QKeyCombination, QString>> m_bindings;
    QList<Sequence> m_sequences;
    int m_sequencesAsOf = 0;
    QList<Trigger> m_triggers;
    QList<Rule> m_rules;
    QFileSystemWatcher m_watcher;
    QSet<QString> m_watched;       // all that the settings come from
    QStringList m_wanted;          // of these the files, also those that are not there
    QByteArray m_looked;
    QByteArray lookOfFiles() const;
    void watch(const QString &file);
    void followFiles();
    static QString themeNow(const QString &name);
    static QString themeFile(const QString &name);
    QString addLook(const QString &title, const QString &base, const QHash<QString, QVariant> &v, const QList<QPair<QString, QString>> &colors = {});
    QTimer m_reloadTimer, m_flushTimer;
    QList<QPair<QString, QString>> m_pending; // options to be saved
    QList<QPair<int, Change>> m_sent;         // on the way to the disk, and with which write
    QList<Change> m_left;                     // could not be saved so far
    int m_lastSent = 0;
};
