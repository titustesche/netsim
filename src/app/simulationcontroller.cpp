#include "app/simulationcontroller.h"

#include "app/topologycontroller.h"

using namespace sim;

// ---- EventListModel ----

int EventListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

static QString kindName(const EthernetFrame &frame)
{
    switch (kindOf(frame)) {
    case PacketKind::Arp: return "arp";
    case PacketKind::IcmpEcho: return "icmp";
    case PacketKind::IcmpError: return "error";
    case PacketKind::Dhcp: return "dhcp";
    }
    return {};
}

static QString formatTime(Time t)
{
    return QString("%1 s").arg(double(t) / kSec, 0, 'f', 3);
}

QVariant EventListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= int(m_rows.size()))
        return {};
    const Row &row = m_rows[size_t(index.row())];
    switch (role) {
    case TraceIdRole: return row.entry.id;
    case TimeRole: return formatTime(row.entry.time);
    case DeviceRole: return row.device;
    case DeviceIdRole: return row.entry.deviceId;
    case ActionRole: return traceActionName(row.entry.action);
    case KindRole: return kindName(row.entry.frame);
    case SummaryRole: return summary(row.entry.frame);
    case ReasonRole: return row.entry.reason;
    }
    return {};
}

QHash<int, QByteArray> EventListModel::roleNames() const
{
    return {{TraceIdRole, "traceId"}, {TimeRole, "time"}, {DeviceRole, "device"}, {DeviceIdRole, "deviceId"},
            {ActionRole, "action"}, {KindRole, "kind"}, {SummaryRole, "summary"}, {ReasonRole, "reason"}};
}

void EventListModel::append(const std::vector<Row> &rows)
{
    if (rows.empty())
        return;
    // A batch larger than the cap only keeps its tail.
    const size_t skip = rows.size() > size_t(kMaxRows) ? rows.size() - size_t(kMaxRows) : 0;
    const int incoming = int(rows.size() - skip);
    const int overflow = int(m_rows.size()) + incoming - kMaxRows;
    if (overflow > 0) {
        beginRemoveRows({}, 0, overflow - 1);
        m_rows.erase(m_rows.begin(), m_rows.begin() + overflow);
        endRemoveRows();
    }
    beginInsertRows({}, int(m_rows.size()), int(m_rows.size()) + incoming - 1);
    m_rows.insert(m_rows.end(), rows.begin() + long(skip), rows.end());
    endInsertRows();
}

void EventListModel::clear()
{
    beginResetModel();
    m_rows.clear();
    endResetModel();
}

const EventListModel::Row *EventListModel::find(int traceId) const
{
    for (const Row &row : m_rows) {
        if (row.entry.id == traceId)
            return &row;
    }
    return nullptr;
}

// ---- SimulationController ----

SimulationController::SimulationController(TopologyController *topology, QObject *parent)
    : QObject(parent), m_topology(topology)
{
    m_topology->topology().sim().onTrace = [this](const TraceEntry &entry) { m_pending.push_back(entry); };
    connect(m_topology, &TopologyController::aboutToReset, this, [this] {
        m_pending.clear();
        reset();
    });
    connect(&m_timer, &QTimer::timeout, this, [this] {
        if (m_simulationMode) {
            step();
        } else {
            const qint64 elapsed = m_clock.restart();
            tick(qMin<qint64>(elapsed, 250)); // a stalled UI must not cause a time jump
        }
    });
    updateTimers();
}

SimulationController::~SimulationController()
{
    m_topology->topology().sim().onTrace = nullptr;
}

void SimulationController::updateTimers()
{
    if (!m_playing) {
        m_timer.stop();
        return;
    }
    m_clock.restart();
    m_timer.start(m_simulationMode ? qMax(30, int(400 / m_speed)) : 16);
}

void SimulationController::setMode(const QString &mode)
{
    const bool simulation = mode == "simulation";
    if (simulation == m_simulationMode)
        return;
    m_simulationMode = simulation;
    // Entering simulation mode pauses so the user steps deliberately; realtime always runs.
    m_playing = !simulation;
    updateTimers();
    emit modeChanged();
    emit playingChanged();
}

void SimulationController::setSpeed(qreal speed)
{
    speed = qBound(0.25, speed, 4.0);
    if (qFuzzyCompare(speed, m_speed))
        return;
    m_speed = speed;
    updateTimers();
    emit speedChanged();
}

void SimulationController::play()
{
    if (m_playing)
        return;
    m_playing = true;
    updateTimers();
    emit playingChanged();
}

void SimulationController::pause()
{
    if (!m_playing)
        return;
    m_playing = false;
    updateTimers();
    emit playingChanged();
}

QString SimulationController::timeText() const
{
    return formatTime(m_topology->topology().sim().now());
}

bool SimulationController::hasPending() const
{
    return m_topology->topology().sim().hasPending();
}

void SimulationController::tick(qint64 elapsedMs)
{
    Simulator &sim = m_topology->topology().sim();
    const bool wasPending = sim.hasPending();
    sim.runUntil(sim.now() + Time(double(elapsedMs) * kMs * m_speed), kEventsPerTick);
    flush();
    if (wasPending)
        emit timeChanged();
}

void SimulationController::step()
{
    Simulator &sim = m_topology->topology().sim();
    int budget = kEventsPerTick;
    while (m_pending.empty() && budget-- > 0 && sim.step()) {
    }
    flush();
    emit timeChanged();
}

void SimulationController::flush()
{
    if (m_pending.empty())
        return;
    std::vector<EventListModel::Row> rows;
    rows.reserve(m_pending.size());
    for (const TraceEntry &entry : m_pending) {
        const Device *dev = m_topology->topology().device(entry.deviceId);
        rows.push_back({entry, dev ? dev->hostname : QString()});
    }
    m_pending.clear();
    m_events.append(rows);
    emit eventCountChanged();
    for (const EventListModel::Row &row : rows) {
        const TraceEntry &e = row.entry;
        if (e.action == TraceAction::Dropped)
            emit packetDropped(e.deviceId, e.reason);
        else if (e.linkId >= 0)
            emit packetMoved(e.linkId, e.deviceId, kindName(e.frame), e.id);
    }
}

void SimulationController::reset()
{
    m_topology->topology().sim().clearTrace();
    m_events.clear();
    m_selected.clear();
    emit eventCountChanged();
    emit selectedEventChanged();
}

void SimulationController::select(int traceId)
{
    const EventListModel::Row *row = m_events.find(traceId);
    m_selected = row ? describe(*row) : QVariantMap();
    emit selectedEventChanged();
}

static QVariantMap field(const QString &name, const QString &value)
{
    return {{"name", name}, {"value", value}};
}

static QVariantMap layer(const QString &title, const QVariantList &fields)
{
    return {{"title", title}, {"fields", fields}};
}

QVariantMap SimulationController::describe(const EventListModel::Row &row) const
{
    const TraceEntry &e = row.entry;
    QVariantList layers;
    layers << layer("Ethernet II",
                    {field("Source MAC", e.frame.src.toString()),
                     field("Destination MAC", e.frame.dst.isBroadcast() ? QString("FF:FF:FF:FF:FF:FF (broadcast)")
                                                                         : e.frame.dst.toString()),
                     field("EtherType", e.frame.isArp() ? "0x0806 (ARP)" : "0x0800 (IPv4)")});
    if (e.frame.vlan) {
        layers << layer("802.1Q VLAN tag",
                        {field("VLAN ID", QString::number(*e.frame.vlan)), field("TPID", "0x8100")});
    }
    if (const ArpPacket *arp = e.frame.arp()) {
        layers << layer("ARP",
                        {field("Operation", arp->op == ArpPacket::Request ? "Request (1)" : "Reply (2)"),
                         field("Sender MAC", arp->senderMac.toString()),
                         field("Sender IP", arp->senderIp.toString()),
                         field("Target MAC", arp->op == ArpPacket::Request ? QString("00:00:00:00:00:00 (unknown)")
                                                                             : arp->targetMac.toString()),
                         field("Target IP", arp->targetIp.toString())});
    } else if (const Ipv4Packet *ip = e.frame.ip()) {
        const bool udp = ip->protocol == Ipv4Packet::Udp;
        layers << layer("IPv4",
                        {field("Source IP", ip->src.isNull() ? QString("0.0.0.0 (no address yet)") : ip->src.toString()),
                         field("Destination IP", ip->isLimitedBroadcast() ? QString("255.255.255.255 (broadcast)") : ip->dst.toString()),
                         field("TTL", QString::number(ip->ttl)),
                         field("Identification", QString::number(ip->id)),
                         field("Protocol", udp ? "17 (UDP)" : "1 (ICMP)")});
        if (udp) {
            const auto portName = [](quint16 port) {
                return port == kDhcpServerPort ? QString("67 (DHCP server)")
                     : port == kDhcpClientPort ? QString("68 (DHCP client)") : QString::number(port);
            };
            layers << layer("UDP", {field("Source port", portName(ip->srcPort)), field("Destination port", portName(ip->dstPort))});
            if (ip->dhcp) {
                const DhcpMessage &d = *ip->dhcp;
                const auto shown = [](Ipv4Address a) { return a.isNull() ? QString("0.0.0.0") : a.toString(); };
                QVariantList dhcp{field("Message type", dhcpTypeName(d.type)),
                                  field("Transaction ID", QString("0x%1").arg(d.transactionId, 8, 16, QChar('0'))),
                                  field("Client MAC", d.clientMac.toString())};
                if (d.type == DhcpMessage::Offer || d.type == DhcpMessage::Ack) {
                    dhcp << field("Your IP address", shown(d.yourAddress))
                         << field("Subnet mask", Ipv4Network(d.yourAddress, d.prefix).mask().toString())
                         << field("Router", d.gateway.isNull() ? QString("none") : d.gateway.toString())
                         << field("DNS server", d.dnsServer.isNull() ? QString("none") : d.dnsServer.toString());
                }
                if (d.type == DhcpMessage::Request)
                    dhcp << field("Requested IP address", shown(d.requestedAddress));
                if (!d.serverAddress.isNull())
                    dhcp << field("Server identifier", d.serverAddress.toString());
                dhcp << field("Relay agent (giaddr)", d.relayAddress.isNull() ? QString("0.0.0.0 (not relayed)") : d.relayAddress.toString());
                layers << layer("DHCP", dhcp);
            }
            return {{"traceId", e.id},
                    {"time", formatTime(e.time)},
                    {"device", row.device},
                    {"deviceId", e.deviceId},
                    {"interfaceName", e.interfaceName},
                    {"action", traceActionName(e.action)},
                    {"reason", e.reason},
                    {"summary", summary(e.frame)},
                    {"layers", layers}};
        }
        QVariantList icmp{field("Type", icmpTypeName(ip->icmp.type))};
        if (ip->icmp.isError()) {
            icmp << field("Original source", ip->icmp.origSrc.toString())
                 << field("Original destination", ip->icmp.origDst.toString())
                 << field("Original sequence", QString::number(ip->icmp.origSequence));
        } else {
            icmp << field("Identifier", QString::number(ip->icmp.id))
                 << field("Sequence", QString::number(ip->icmp.sequence));
        }
        layers << layer("ICMP", icmp);
    }
    return {{"traceId", e.id},
            {"time", formatTime(e.time)},
            {"device", row.device},
            {"deviceId", e.deviceId},
            {"interfaceName", e.interfaceName},
            {"action", traceActionName(e.action)},
            {"reason", e.reason},
            {"summary", summary(e.frame)},
            {"layers", layers}};
}
