#pragma once

#include "cli/commandtree.h"
#include "cli/terminalsession.h"
#include "core/processes.h"
#include "core/multilayerswitch.h"
#include "core/router.h"
#include "core/switch.h"

#include <memory>

namespace sim {

// Cisco IOS style console for a router or a switch: EXEC and configuration modes,
// abbreviated commands, "?" help and the core show/config command set.
class IosSession : public TerminalSession {
public:
    explicit IosSession(Device &device);
    ~IosSession() override;

    QString prompt() const override;
    void execute(const QString &line) override;
    QString complete(const QString &line) override;
    void interrupt() override;
    bool busy() const override { return m_busy; }

private:
    enum class Mode { UserExec, PrivExec, Config, ConfigIf };

    const std::vector<CommandSpec> &tree(Mode mode) const;
    void buildTrees();
    void addExecCommands(std::vector<CommandSpec> &specs, bool privileged);
    // Returns false if the line did not match and `quiet` suppressed the error.
    bool run(Mode mode, const QString &line, int promptOffset, bool quiet = false);
    void setMode(Mode mode);
    void setBusy(bool busy);

    void ping(const QString &target);
    void traceroute(const QString &target);
    void showIpInterfaceBrief();
    void showIpRoute();
    void showRunningConfig();
    void showArp();
    void showMacTable();
    void showInterfaces();
    void enterInterface(const QString &name);
    void setShutdown(bool shutdown);
    void ipAddress(const QString &address, const QString &mask);
    void ipRoute(const QStringList &args, bool remove);

    Device &m_device;
    Router *m_router = nullptr;           // routers and multilayer switches
    Switch *m_switch = nullptr;           // layer 2 switches
    MultilayerSwitch *m_mls = nullptr;
    bool hasMacTable() const { return m_switch || m_mls; }
    std::vector<Bridge::Entry> macEntries() const;
    Mode m_mode = Mode::UserExec;
    Interface *m_interface = nullptr;
    std::vector<CommandSpec> m_user, m_priv, m_config, m_configIf;
    std::unique_ptr<PingProcess> m_ping;
    std::unique_ptr<TracerouteProcess> m_trace;
    bool m_busy = false;
};

} // namespace sim
