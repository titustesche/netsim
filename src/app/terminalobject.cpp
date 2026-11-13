#include "app/terminalobject.h"

static constexpr int kMaxScrollback = 60000; // characters

TerminalObject::TerminalObject(std::unique_ptr<sim::TerminalSession> session, bool ios, QObject *parent)
    : QObject(parent), m_session(std::move(session)), m_ios(ios)
{
    m_session->onOutput = [this](const QString &text) { append(text); };
    m_session->onStateChanged = [this] { emit stateChanged(); };
    m_session->onClear = [this] {
        m_text.clear();
        emit textChanged();
    };
}

TerminalObject::~TerminalObject() = default;

void TerminalObject::shutdown()
{
    m_session.reset();
}

QString TerminalObject::prompt() const
{
    return m_session ? m_session->prompt() : QString();
}

bool TerminalObject::busy() const
{
    return m_session && m_session->busy();
}

void TerminalObject::append(const QString &text)
{
    m_text += text;
    if (m_text.size() > kMaxScrollback) {
        const int cut = m_text.indexOf('\n', m_text.size() - kMaxScrollback);
        m_text.remove(0, cut < 0 ? m_text.size() - kMaxScrollback : cut + 1);
    }
    emit textChanged();
}

void TerminalObject::submit(const QString &line)
{
    if (!m_session || m_session->busy())
        return;
    append(m_session->prompt() + line + "\n");
    if (!line.trimmed().isEmpty() && (m_history.isEmpty() || m_history.last() != line))
        m_history << line;
    m_historyIndex = m_history.size();
    m_session->execute(line);
}

void TerminalObject::help(const QString &line)
{
    if (!m_session || m_session->busy())
        return;
    append(m_session->prompt() + line + "?\n");
    m_session->execute(line + "?");
}

QString TerminalObject::complete(const QString &line)
{
    return m_session ? m_session->complete(line) : line;
}

void TerminalObject::interrupt()
{
    if (m_session)
        m_session->interrupt();
}

QString TerminalObject::historyPrev()
{
    if (m_history.isEmpty())
        return {};
    m_historyIndex = qMax(0, m_historyIndex - 1);
    return m_history[m_historyIndex];
}

QString TerminalObject::historyNext()
{
    m_historyIndex = qMin(m_history.size(), m_historyIndex + 1);
    return m_historyIndex < m_history.size() ? m_history[m_historyIndex] : QString();
}
