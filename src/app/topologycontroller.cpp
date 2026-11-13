#include "app/topologycontroller.h"

#include "app/deviceobject.h"
#include "core/serializer.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSet>

using namespace sim;

TopologyController::TopologyController(QObject *parent) : QObject(parent)
{
    m_topology.onChanged = [this] { refresh(); };
}

TopologyController::~TopologyController()
{
    m_topology.onChanged = nullptr;
    // Terminal sessions reference core devices: tear them down while the devices exist.
    for (DeviceObject *object : std::as_const(m_objects))
        object->detach();
}

void TopologyController::markDirty()
{
    if (m_loading || m_dirty)
        return;
    m_dirty = true;
    emit fileChanged();
}

void TopologyController::setFile(const QString &name, bool dirty)
{
    m_fileName = name;
    m_dirty = dirty;
    emit fileChanged();
}

// Device ids restart after a reset, so stale wrappers must not survive into the new topology.
void TopologyController::dropAllObjects()
{
    for (DeviceObject *object : std::as_const(m_objects)) {
        object->detach();
        object->deleteLater();
    }
    m_objects.clear();
    m_deviceList.clear();
    emit devicesChanged();
}

// Brings the QML-facing objects in line with the core topology.
void TopologyController::refresh()
{
    if (m_loading)
        return;
    QSet<int> present;
    bool listChanged = false;
    for (const auto &dev : m_topology.devices()) {
        present.insert(dev->id());
        if (!m_objects.contains(dev->id())) {
            m_objects.insert(dev->id(), new DeviceObject(dev.get(), this));
            listChanged = true;
        }
    }
    for (auto it = m_objects.begin(); it != m_objects.end();) {
        if (!present.contains(it.key())) {
            it.value()->deleteLater();
            it = m_objects.erase(it);
            listChanged = true;
        } else {
            ++it;
        }
    }
    if (listChanged) {
        m_deviceList.clear();
        for (const auto &dev : m_topology.devices())
            m_deviceList << m_objects.value(dev->id());
        emit devicesChanged();
    }
    for (DeviceObject *object : std::as_const(m_objects))
        object->notifyChanged();
    emit changed();
    markDirty();
}

QVariantList TopologyController::links() const
{
    QVariantList list;
    for (const auto &l : m_topology.links()) {
        const auto label = [](const Interface *iface) {
            return iface->hasAddress ? QString("%1/%2").arg(iface->address.toString()).arg(iface->prefix)
                                     : QString();
        };
        QVariantMap m;
        m["linkId"] = l->id;
        m["a"] = l->a->device->id();
        m["b"] = l->b->device->id();
        m["aIf"] = l->a->shortName();
        m["bIf"] = l->b->shortName();
        m["aName"] = l->a->name;
        m["bName"] = l->b->name;
        m["aUp"] = l->a->isUp();
        m["bUp"] = l->b->isUp();
        m["cable"] = cableTypeName(l->type);
        m["cableName"] = cableTypeDisplayName(l->type);
        m["cableOk"] = l->compatible();
        const auto needed = autoCable(*l->a, *l->b);
        m["cableNeeded"] = needed ? cableTypeDisplayName(*needed) : QString();
        m["aLabel"] = label(l->a);
        m["bLabel"] = label(l->b);
        list << m;
    }
    return list;
}

QVariantList TopologyController::diagnostics() const
{
    QVariantList list;
    for (const Diagnostic &d : m_topology.diagnostics()) {
        const Device *dev = m_topology.device(d.deviceId);
        QVariantMap m;
        m["deviceId"] = d.deviceId;
        m["device"] = dev ? dev->hostname : QString();
        m["message"] = d.message;
        list << m;
    }
    return list;
}

QVariantList TopologyController::catalog() const
{
    const auto family = [](const QString &name, const QStringList &ids) {
        QVariantList models;
        for (const QString &id : ids) {
            const DeviceModel *m = findModel(id);
            models << QVariantMap{{"id", m->id}, {"name", m->displayName}, {"description", m->description}, {"icon", m->icon}};
        }
        return QVariantMap{{"family", name}, {"models", models}};
    };
    return {family("End devices", {"PC-PT", "Laptop-PT", "Server-PT"}),
            family("Switches", {"2960-24TT", "2950-24", "Switch-PT", "3560-24PS", "Hub-PT"}),
            family("Routers", {"2911", "1941", "2811", "ISR4331", "Router-Generic"})};
}

QVariantList TopologyController::cableTypes() const
{
    QVariantList list{QVariantMap{{"id", "auto"}, {"name", "Automatic"}}};
    for (CableType type : {CableType::CopperStraight, CableType::CopperCross, CableType::Fiber, CableType::Serial})
        list << QVariantMap{{"id", cableTypeName(type)}, {"name", "Copper " + cableTypeDisplayName(type)}};
    list[3] = QVariantMap{{"id", "fiber"}, {"name", "Fibre"}};
    list[4] = QVariantMap{{"id", "serial"}, {"name", "Serial"}};
    return list;
}

int TopologyController::addDevice(const QString &model, qreal x, qreal y)
{
    const DeviceModel *m = findModel(model);
    if (model == "pc")
        m = findModel("PC-PT");
    else if (model == "switch")
        m = findModel("2960-24TT");
    else if (model == "router")
        m = findModel("2911");
    if (!m)
        return -1;
    return m_topology.addDevice(*m, x, y)->id();
}

void TopologyController::removeDevice(int id)
{
    if (DeviceObject *object = m_objects.value(id))
        object->detach(); // ends its terminal session before the core device goes away
    m_topology.removeDevice(id);
}

QObject *TopologyController::device(int id) const
{
    return m_objects.value(id);
}

// "auto" -> nullopt; otherwise the named cable type. `ok` is false for an unknown name.
static std::optional<CableType> parseCable(const QString &cable, bool *ok)
{
    *ok = true;
    if (cable.isEmpty() || cable == "auto")
        return std::nullopt;
    const auto type = cableTypeFromName(cable);
    *ok = type.has_value();
    return type;
}

QString TopologyController::connectDevices(int a, int b, const QString &cable)
{
    Device *da = m_topology.device(a);
    Device *db = m_topology.device(b);
    if (!da || !db)
        return "Unknown device";
    if (da == db)
        return "Cannot connect a device to itself";
    bool known = false;
    const std::optional<CableType> type = parseCable(cable, &known);
    if (!known)
        return "Unknown cable type";
    QString error;
    const auto ports = m_topology.freePortPair(*da, *db, type, &error);
    if (!ports) {
        // Point at the fix when a module would provide the missing port.
        for (const Device *dev : {da, db}) {
            if (error.startsWith(dev->hostname) && dev->model().slotCount > 0)
                error += " — add a module in its Config tab";
        }
        return error;
    }
    return m_topology.connect(*ports->first, *ports->second, type).error;
}

QString TopologyController::setLinkCable(int linkId, const QString &cable)
{
    bool known = false;
    const std::optional<CableType> type = parseCable(cable, &known);
    if (!known)
        return "Unknown cable type";
    return m_topology.setLinkCable(linkId, type).error;
}

QString TopologyController::setLinkPort(int linkId, int deviceId, const QString &interfaceName)
{
    Link *link = m_topology.link(linkId);
    Device *dev = m_topology.device(deviceId);
    if (!link || !dev)
        return "Unknown cable";
    Interface *moving = link->a->device == dev ? link->a : link->b->device == dev ? link->b : nullptr;
    Interface *target = dev->interface(interfaceName);
    if (!moving || !target)
        return "Unknown interface";
    if (target == moving)
        return {};
    if (target->link)
        return QString("%1 is already connected").arg(target->name);
    Interface *other = moving == link->a ? link->b : link->a;
    if (target->media != other->media) {
        return QString("%1 is a %2 port; the other end is %3")
            .arg(target->name, portMediaName(target->media), portMediaName(other->media));
    }
    // Keep the chosen cable (even a wrong one) when it still fits the ports.
    const CableType type = link->type;
    m_topology.removeLink(linkId);
    return m_topology.connect(*target, *other, type).error;
}

void TopologyController::removeLink(int id)
{
    m_topology.removeLink(id);
}

QStringList TopologyController::freePorts(int deviceId) const
{
    QStringList ports;
    if (const Device *dev = m_topology.device(deviceId)) {
        for (const auto &iface : dev->interfaces()) {
            if (!iface->link)
                ports << iface->name;
        }
    }
    return ports;
}

void TopologyController::newFile()
{
    emit aboutToReset();
    dropAllObjects();
    m_loading = true;
    m_topology.clear();
    m_loading = false;
    refresh();
    setFile({}, false);
}

QString TopologyController::save(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return QString("Cannot write %1: %2").arg(path, file.errorString());
    const QByteArray data = QJsonDocument(toJson(m_topology)).toJson();
    if (file.write(data) != data.size())
        return QString("Cannot write %1: %2").arg(path, file.errorString());
    setFile(QFileInfo(path).fileName(), false);
    return {};
}

QString TopologyController::load(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString("Cannot open %1: %2").arg(path, file.errorString());
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (doc.isNull() || !doc.isObject())
        return "Not a network file";

    // Validate before touching anything: a failed load must leave the open network intact.
    {
        Topology scratch;
        const Result check = fromJson(doc.object(), scratch);
        if (!check)
            return check.error;
    }
    emit aboutToReset();
    dropAllObjects();
    m_loading = true;
    const Result result = fromJson(doc.object(), m_topology);
    m_loading = false;
    refresh();
    setFile(QFileInfo(path).fileName(), false);
    return result.error;
}
