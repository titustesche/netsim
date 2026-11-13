#include "core/simulator.h"

namespace sim {

QString traceActionName(TraceAction action)
{
    switch (action) {
    case TraceAction::Sent: return "Sent";
    case TraceAction::Received: return "Received";
    case TraceAction::Forwarded: return "Forwarded";
    case TraceAction::Flooded: return "Flooded";
    case TraceAction::Dropped: return "Dropped";
    }
    return {};
}

void Simulator::schedule(Time delay, OwnerId owner, std::function<void()> fn)
{
    // An owner that was cancelled may be scheduling again (e.g. a restarted process),
    // so cancellation must not outlive the events it was meant to remove.
    if (m_cancelled.count(owner)) {
        std::vector<Event> kept;
        while (!m_queue.empty()) {
            if (m_queue.top().owner != owner)
                kept.push_back(m_queue.top());
            m_queue.pop();
        }
        for (Event &e : kept)
            m_queue.push(std::move(e));
        m_cancelled.erase(owner);
    }
    m_queue.push({m_now + qMax<Time>(0, delay), ++m_sequence, owner, std::move(fn)});
}

void Simulator::cancelOwner(OwnerId owner)
{
    m_cancelled.insert(owner);
    discardCancelled();
}

void Simulator::discardCancelled() const
{
    while (!m_queue.empty() && m_cancelled.count(m_queue.top().owner))
        m_queue.pop();
    if (m_queue.empty())
        m_cancelled.clear();
}

bool Simulator::hasPending() const
{
    discardCancelled();
    return !m_queue.empty();
}

Time Simulator::nextEventTime() const
{
    return hasPending() ? m_queue.top().time : -1;
}

bool Simulator::step()
{
    if (!hasPending())
        return false;
    Event event = m_queue.top();
    m_queue.pop();
    m_now = event.time;
    event.fn();
    return true;
}

int Simulator::runUntil(Time until, int maxEvents)
{
    int count = 0;
    while (hasPending() && m_queue.top().time <= until) {
        if (count >= maxEvents)
            return count;
        step();
        ++count;
    }
    if (until > m_now)
        m_now = until;
    return count;
}

bool Simulator::runUntilIdle(Time maxDuration)
{
    const Time limit = m_now + maxDuration;
    while (hasPending()) {
        if (m_queue.top().time > limit) {
            m_now = limit;
            return false;
        }
        step();
    }
    return true;
}

void Simulator::trace(TraceEntry entry)
{
    entry.id = ++m_lastTraceId;
    entry.time = m_now;
    m_trace.push_back(std::move(entry));
    if (int(m_trace.size()) > kMaxTraceEntries)
        m_trace.pop_front();
    if (onTrace)
        onTrace(m_trace.back());
}

} // namespace sim
