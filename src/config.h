// itCRT - configuration file, themes and key bindings. GPL-3.0-or-later.
#pragma once
#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QKeyCombination>
#include <QKeyEvent>
#include <QQmlPropertyMap>
#include <QTimer>
#include <QUrl>
#include <array>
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
    bool own = false;
};

// The file is Ghostty-style `key = value`. Every option is mirrored in `opts`
// under its camelCase name ("font-size" -> opts.fontSize), which QML binds to.
class Config : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQmlPropertyMap *opts READ opts CONSTANT)
    Q_PROPERTY(QString path READ path CONSTANT)
    Q_PROPERTY(QStringList errors READ errors NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(bool tinted READ tinted NOTIFY changed)
    Q_PROPERTY(double fontPixels READ fontPixels NOTIFY changed)
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(bool dark READ dark NOTIFY changed)
public:
    static Config *instance();
    explicit Config(const QString &path, QObject *parent = nullptr);

    QQmlPropertyMap *opts() const { return m_opts; }
    QString path() const { return m_path; }
    QStringList errors() const { return m_errors; }
    const Theme &theme() const { return m_theme; }
    bool tinted() const { return m_tint.on; }
    const Tint &tint() const { return m_tint; }
    QColor background() const { return m_tint.on ? m_tint.map(m_theme.background) : m_theme.background; }
    QColor foreground() const { return m_tint.on ? m_tint.map(m_theme.foreground) : m_theme.foreground; }
    double fontPixels() const;
    QColor accent() const;
    bool dark() const { return background().lightnessF() < 0.5; }
    QVariant value(const QString &key) const;
    QStringList list(const QString &key) const { return m_lists.value(key); }

    // Empty when the chord is not bound.
    QString actionFor(const QKeyEvent *e) const;

    Q_INVOKABLE void reload();
    // Changes one line of the file and leaves every other line alone.
    Q_INVOKABLE void set(const QString &key, const QVariant &value);
    Q_INVOKABLE void applyLook(const QString &name);
    Q_INVOKABLE void nextLook();
    Q_INVOKABLE QVariantList looks() const;
    // Back to what the look says. The line stays in the file as a comment.
    Q_INVOKABLE void unset(const QString &key);
    Q_INVOKABLE bool isSet(const QString &key) const { return m_user.contains(key); }
    Q_INVOKABLE QColor color(const QString &which) const; // "text", "screen" or a palette index
    Q_INVOKABLE void setPalette(int index, const QColor &color);
    Q_INVOKABLE QString saveLook(const QString &title);
    Q_INVOKABLE void deleteLook(const QString &name);
    // Accepts a look file or a profile exported from cool-retro-term.
    Q_INVOKABLE QString importLook(const QUrl &file);
    // Copies the settings of an installed cool-retro-term. Says what happened.
    Q_INVOKABLE QString importCrt(bool *ok = nullptr);
    Q_INVOKABLE QStringList themes() const;
    Q_INVOKABLE QStringList monospaceFonts() const;
    Q_INVOKABLE QString shortcutFor(const QString &action) const;
    Q_INVOKABLE QVariantList themeSwatch(const QString &name) const;

signals:
    void changed();

private:
    void load();
    void flush();
    void loadLooks();
    QString looksDir() const;
    const Look *look(const QString &name) const;
    void ensureFile();
    std::optional<Theme> loadTheme(const QString &name) const;
    void buildColors();
    static Tint makeTint(const QHash<QString, QVariant> &v);
    static bool applyThemeLine(Theme &t, const QString &key, const QString &value);
    void bind(const QString &spec);

    QString m_path;
    QQmlPropertyMap *m_opts;
    QHash<QString, QVariant> m_values, m_user;
    QList<Look> m_looks;
    QHash<QString, QStringList> m_lists;
    QStringList m_errors;
    Theme m_theme;
    Tint m_tint;
    QList<QPair<QString, QString>> m_themeLines;
    QList<QPair<QKeyCombination, QString>> m_bindings;
    QFileSystemWatcher m_watcher;
    QTimer m_reloadTimer, m_flushTimer;
    QList<QPair<QString, QString>> m_pending;
};
