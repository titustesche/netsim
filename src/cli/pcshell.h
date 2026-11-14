#pragma once

#include "cli/terminalsession.h"
#include "core/pc.h"
#include "core/processes.h"

#include <memory>

namespace sim {

// Windows-style command prompt of a PC: ping, tracert, ipconfig (/all, /release, /renew), arp -a.
class PcShell : public TerminalSession {
public:
    explicit PcShell(Pc &pc);
    ~PcShell() override;

    QString prompt() const override { return "C:\\>"; }
    void execute(const QString &line) override;
    void interrupt() override;
    bool busy() const override { return m_busy; }

private:
    void ping(const QString &target);
    void tracert(const QString &target);
    void ipconfig(bool all = false);
    void renew();
    void waitForDhcp();
    void arp();
    QString sendFailureReason(Ipv4Address target) const;
    void setBusy(bool busy);

    Pc &m_pc;
    std::unique_ptr<PingProcess> m_ping;
    std::unique_ptr<TracerouteProcess> m_trace;
    bool m_busy = false;
    Simulator::OwnerId m_owner; // the wait for a DHCP answer
};

} // namespace sim
