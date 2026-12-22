// itCRT - windows, shortcuts, remote control. GPL-3.0-or-later.
#pragma once
#include <QLocalServer>
#include <QObject>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>

class App : public QObject {
    Q_OBJECT
public:
    App(QQmlEngine *engine, class Config *config);
    static QString socketName();
    void listen();
    void restoreOrOpen(const QString &dir, const QString &command);
    bool eventFilter(QObject *o, QEvent *e) override;

    Q_INVOKABLE void newWindow(const QString &dir = {}, const QString &command = {}, const QVariant &state = {});
    Q_INVOKABLE void windowClosed(QQuickWindow *w);
    Q_INVOKABLE void quitAll();
    Q_INVOKABLE void openConfig();
    Q_INVOKABLE void notify(const QString &title, const QString &body);
    Q_INVOKABLE void screenshot(QQuickWindow *w, const QString &path);

signals:
    void action(QQuickWindow *window, const QString &spec);

private:
    void saveSession();
    void remote(const QString &line);
    QQuickWindow *front() const;
    static QString sessionFile();
    QQmlComponent m_component;
    QList<QPointer<QQuickWindow>> m_windows;
    QLocalServer m_server;
    bool m_saved = false;
};
