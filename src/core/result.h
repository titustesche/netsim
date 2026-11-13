#pragma once

#include <QString>
#include <QtGlobal>

namespace sim {

// Virtual simulation time in microseconds. Never derived from the wall clock.
using Time = qint64;
constexpr Time kMs = 1000;
constexpr Time kSec = 1000000;

struct Result {
    bool ok = true;
    QString error;

    static Result success() { return {}; }
    static Result fail(const QString &message) { return {false, message}; }
    explicit operator bool() const { return ok; }
};

} // namespace sim
