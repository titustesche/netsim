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
    enum class Mode { UserExec, PrivExec, Config, ConfigIf, ConfigVlan, ConfigDhcp };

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
    void showVlanBrief();
    void showInterfacesTrunk();
    void showDhcpBinding();
    void showDhcpPool();
    void dhcpExcluded(const QString &low, const QString &high, bool remove);
    // Reports a failed configuration change the way IOS does.
    void report(const Result &result);
    void removeInterfaceCommand(const QString &name);
    void enterVlan(const QString &id);
    // Parses a VLAN number, printing the IOS error if it is not one.
    std::optional<int> vlanNumber(const QString &text);
    // The interface being configured is a switchport (else prints why the command does not apply).
    bool requireSwitchport();
    void enterInterface(const QString &name);
    void setShutdown(bool shutdown);
    void ipAddress(const QString &address, const QString &mask);
    void ipRoute(const QStringList &args, bool remove);

    Device &m_device;
    Router *m_router = nullptr;           // every IOS device has an IP stack
    MultilayerSwitch *m_sw = nullptr;     // set for layer 2 and layer 3 switches
    bool m_isRouter = false;              // a router proper (not a switch)
    bool m_layer3 = false;                // can route: routers and layer 3 switches
    bool hasMacTable() const { return m_sw != nullptr; }
    std::vector<Bridge::Entry> macEntries() const;
    int m_vlanId = 0;                     // VLAN being configured in config-vlan mode
    QString m_poolName;                   // DHCP pool being configured in dhcp-config mode
    Mode m_mode = Mode::UserExec;
    Interface *m_interface = nullptr;
    std::vector<CommandSpec> m_user, m_priv, m_config, m_configIf, m_configVlan, m_configDhcp;
    std::unique_ptr<PingProcess> m_ping;
    std::unique_ptr<TracerouteProcess> m_trace;
    bool m_busy = false;
};

} // namespace sim
