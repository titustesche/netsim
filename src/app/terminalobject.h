#pragma once

#include "cli/terminalsession.h"

#include <QObject>
#include <QStringList>
#include <memory>

// QML-facing wrapper around a device's command line, including its scrollback so the
// text survives the inspector being closed and reopened.
class TerminalObject : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString prompt READ prompt NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool ios READ ios CONSTANT)
    Q_PROPERTY(QString text READ text NOTIFY textChanged)

public:
    TerminalObject(std::unique_ptr<sim::TerminalSession> session, bool ios, QObject *parent = nullptr);
    ~TerminalObject() override;

    QString prompt() const;
    bool busy() const;
    bool ios() const { return m_ios; }
    QString text() const { return m_text; }

    Q_INVOKABLE void submit(const QString &line);
    // IOS "?" help: prints help for the line typed so far without consuming it.
    Q_INVOKABLE void help(const QString &line);
    Q_INVOKABLE QString complete(const QString &line);
    Q_INVOKABLE void interrupt();
    Q_INVOKABLE QString historyPrev();
    Q_INVOKABLE QString historyNext();

    // Destroys the session (and any running ping) ahead of the device being removed.
    void shutdown();

signals:
    void stateChanged();
    void textChanged();

private:
    void append(const QString &text);

    std::unique_ptr<sim::TerminalSession> m_session;
    bool m_ios;
    QString m_text;
    QStringList m_history;
    int m_historyIndex = 0;
};
