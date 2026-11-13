#pragma once

#include <QString>
#include <functional>

namespace sim {

// A command line attached to one device. Output arrives through callbacks, possibly
// later than execute() returns: ping and traceroute print as the simulation advances.
class TerminalSession {
public:
    virtual ~TerminalSession() = default;

    virtual QString prompt() const = 0;
    virtual void execute(const QString &line) = 0;
    // Tab completion: returns the line to replace the input with.
    virtual QString complete(const QString &line) { return line; }
    // Ctrl+C
    virtual void interrupt() {}
    // True while a command is still producing output.
    virtual bool busy() const { return false; }

    std::function<void(const QString &)> onOutput; // raw text, may contain newlines
    std::function<void()> onStateChanged;          // prompt or busy changed
    std::function<void()> onClear;

protected:
    void out(const QString &text)
    {
        if (onOutput)
            onOutput(text);
    }
    void stateChanged()
    {
        if (onStateChanged)
            onStateChanged();
    }
};

} // namespace sim
