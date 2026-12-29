// axeTerm - the menus at the top of a Mac's screen. GPL-3.0-or-later.
#pragma once
#include <QObject>
#include <QVariantList>

class QQmlEngine;

// Real menus of the system, with what MacMenu.qml says is in them. Made by the system's own means and not by Qt's: only so
// they keep their order, have entries for the Option key, and get what macOS adds by itself.
class MacMenu : public QObject {
public:
    MacMenu(QQmlEngine *engine, QObject *parent);
    ~MacMenu() override;
    void update(int menu = -1);          // one of them is about to be seen, or all
    void run(const QString &action);     // somebody chose this
    void reopen();                       // or clicked on the icon in the Dock
    QString selected();                  // for the services of other programs
    void insert(const QString &text);    // what one of them made of it
    static bool isDefaultTerminal();
    static bool makeDefaultTerminal(bool ours); // or that of Apple again

private:
    QVariantList tree(int menu);
    void secure();                       // no other program hears what is typed, while we are in front
    QObject *m_menus = nullptr;
    void *m_target = nullptr;
    bool m_secure = false;
};
