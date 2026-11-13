#pragma once

#include "core/packets.h"

#include <climits>
#include <deque>
#include <functional>
#include <queue>
#include <unordered_set>
#include <vector>

namespace sim {

enum class TraceAction { Sent, Received, Forwarded, Flooded, Dropped };
QString traceActionName(TraceAction action);

// One observable packet action. The list of these is what simulation mode steps through.
struct TraceEntry {
    int id = 0;
    Time time = 0;
    int deviceId = -1;
    QString interfaceName;
    TraceAction action = TraceAction::Sent;
    EthernetFrame frame;
    QString reason;  // set for drops
    int linkId = -1; // set when the frame leaves on a cable
};

// Deterministic discrete-event scheduler with a virtual clock.
// Events at the same time run in the order they were scheduled.
class Simulator {
public:
    using OwnerId = int;
    static constexpr int kMaxTraceEntries = 20000;

    Time now() const { return m_now; }

    // Owners group events so they can be cancelled together (a device, a cable, a process).
    OwnerId newOwner() { return ++m_lastOwner; }
    void schedule(Time delay, OwnerId owner, std::function<void()> fn);
    void cancelOwner(OwnerId owner);

    bool hasPending() const;
    Time nextEventTime() const; // -1 when nothing is pending

    bool step(); // run one event; false if none
    // Runs events with time <= until. If the event budget is exhausted first the clock
    // stays at the last event; otherwise it is advanced to `until`. Returns events run.
    int runUntil(Time until, int maxEvents = INT_MAX);
    // Runs until no events remain; false if `maxDuration` of virtual time elapsed first.
    bool runUntilIdle(Time maxDuration = 60 * kSec);

    void trace(TraceEntry entry); // assigns id and time
    const std::deque<TraceEntry> &traceLog() const { return m_trace; }
    void clearTrace() { m_trace.clear(); }
    std::function<void(const TraceEntry &)> onTrace;

private:
    struct Event {
        Time time;
        quint64 sequence;
        OwnerId owner;
        std::function<void()> fn;
    };
    struct Later {
        bool operator()(const Event &a, const Event &b) const
        {
            return a.time != b.time ? a.time > b.time : a.sequence > b.sequence;
        }
    };
    void discardCancelled() const;

    Time m_now = 0;
    quint64 m_sequence = 0;
    OwnerId m_lastOwner = 0;
    int m_lastTraceId = 0;
    mutable std::priority_queue<Event, std::vector<Event>, Later> m_queue;
    mutable std::unordered_set<OwnerId> m_cancelled;
    std::deque<TraceEntry> m_trace;
};

} // namespace sim
