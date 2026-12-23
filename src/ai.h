// axeTerm - asks the AI program the user has chosen. GPL-3.0-or-later.
#pragma once
#include <QStringDecoder>
#include <QObject>
#include <QProcess>
#include <QStringList>

class Ai : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
public:
    using QObject::QObject;
    ~Ai() override;
    bool busy() const { return m_process != nullptr; }
    // The question goes to the standard input of "ai-command", its output is the answer.
    Q_INVOKABLE void ask(const QString &prompt);
    Q_INVOKABLE void stop();
    Q_INVOKABLE QStringList installed() const; // those we know how to call
    Q_INVOKABLE QString name() const;          // of the chosen one; empty if there is none
    // What leaves the terminal: not too long, and without what looks like a secret.
    Q_INVOKABLE QString clean(const QString &text) const;
    static QString redact(QString text);
    static QStringList commandFor(const QString &setting);

signals:
    void busyChanged();
    void text(const QString &more);
    void finished(const QString &error);

private:
    void read(bool last);
    void end(const QString &error);
    QProcess *m_process = nullptr;
    QByteArray m_rest;
    QString m_error;
    QStringDecoder m_decode{QStringDecoder::Utf8};
    QString m_held; // text that is not complete yet
    bool m_any = false, m_json = false;
};
