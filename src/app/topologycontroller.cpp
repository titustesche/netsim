#include "app/topologycontroller.h"

#include "app/annotationobject.h"
#include "app/deviceobject.h"
#include "core/pktexport.h"
#include "core/pktfile.h"
#include "core/pktimport.h"
#include "core/serializer.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>

using namespace sim;

TopologyController::TopologyController(QObject *parent) : QObject(parent)
{
    m_topology.onChanged = [this] { refresh(); };
    // A DHCP lease arriving is shown, but does not make the file unsaved.
    m_topology.onRuntimeChanged = [this] { refresh(false); };
}

TopologyController::~TopologyController()
{
    m_topology.onChanged = nullptr;
    m_topology.onRuntimeChanged = nullptr;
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
void TopologyController::refresh(bool edited)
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
    if (edited)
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
        m["wireless"] = l->type == CableType::Wireless;
        // Kept from a Packet Tracer file but not simulated: drawn dashed grey, only removable.
        m["placeholder"] = l->type == CableType::Placeholder;
        m["ptMedium"] = l->ptMedium;
        m["cable"] = cableTypeName(l->type);
        m["cableName"] = cableTypeDisplayName(l->type);
        m["cableOk"] = l->compatible();
        const auto needed = autoCable(*l->a, *l->b);
        m["cableNeeded"] = needed ? cableTypeDisplayName(*needed) : QString();
        // Short VLAN note for the end labels: "trunk", or "VLAN 10" for a non-default access port.
        const auto vlanNote = [](const Interface *iface) {
            if (!iface->switchport)
                return QString();
            if (iface->mode == SwitchportMode::Trunk)
                return QString("trunk");
            return iface->accessVlan != 1 ? QString("VLAN %1").arg(iface->accessVlan) : QString();
        };
        m["aVlan"] = vlanNote(l->a);
        m["bVlan"] = vlanNote(l->b);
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
        m["device"] = dev ? dev->name : QString();
        m["message"] = d.message;
        list << m;
    }
    return list;
}

QVariantList TopologyController::catalog() const
{
    const auto family = [](const QString &name, DeviceKind kind) {
        QVariantList models;
        for (const DeviceModel &m : deviceModels()) {
            if (m.kind == kind)
                models << QVariantMap{{"id", m.id}, {"name", m.displayName}, {"description", m.description}, {"icon", m.icon}};
        }
        return QVariantMap{{"family", name}, {"models", models}};
    };
    return {family("End devices", DeviceKind::Pc),
            family("Hubs", DeviceKind::Hub),
            family("Switches", DeviceKind::Switch),
            family("Multilayer switches", DeviceKind::MultilayerSwitch),
            family("Access points", DeviceKind::AccessPoint),
            family("Routers", DeviceKind::Router)};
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

QVariantList TopologyController::categories() const
{
    struct Group { const char *id, *label; DeviceKind kind; };
    static const Group groups[] = {
        {"end", "End devices", DeviceKind::Pc},
        {"routers", "Routers", DeviceKind::Router},
        {"switches", "Switches", DeviceKind::Switch},
        {"l3switches", "Layer 3 switches", DeviceKind::MultilayerSwitch},
        {"hubs", "Hubs", DeviceKind::Hub},
        {"wireless", "Wireless", DeviceKind::AccessPoint},
    };
    QVariantList list;
    for (const Group &g : groups) {
        QVariantList models;
        for (const DeviceModel &m : deviceModels()) {
            if (m.kind == g.kind)
                models << QVariantMap{{"id", m.id}, {"name", m.displayName}, {"description", m.description}, {"icon", m.icon}};
        }
        list << QVariantMap{{"id", g.id}, {"label", g.label}, {"models", models}};
    }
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

static std::optional<CableType> parseCable(const QString &cable, bool *ok);

namespace {
// True when some module the model offers has a port of the cable's medium (any port for the automatic cable).
// A PC's network cards are not offered as a fix: its single port is not meant to be swapped.
bool modelOffersPortFor(const DeviceModel &model, const std::optional<CableType> &type)
{
    if (model.kind == DeviceKind::Pc)
        return false;
    for (const QString &id : model.offeredModules) {
        const ModuleSpec *spec = findModule(id);
        if (!spec)
            continue;
        for (const PortSpec &p : spec->ports)
            if (!type || p.media == cableMedia(*type))
                return true;
    }
    return false;
}
} // namespace

QVariantMap TopologyController::quickAddOptions(int fromDeviceId, const QString &cable) const
{
    QVariantList models;
    QString problem;
    const Device *from = m_topology.device(fromDeviceId);
    bool known = false;
    const std::optional<CableType> type = parseCable(cable, &known);
    if (!from)
        problem = "Unknown device";
    else if (from->kind() == DeviceKind::Placeholder)
        problem = QString("%1 is not simulated yet: it cannot be cabled in NetSim").arg(from->name);
    else if (!known)
        problem = "Unknown cable type";
    const bool usable = problem.isEmpty();

    QString fromProblem;
    bool anyOk = false;
    for (const DeviceModel &m : deviceModels()) {
        bool ok = false;
        QString reason = problem;
        if (usable) {
            // A fresh device of this model in a scratch network: the same port choice connectDevices makes.
            Topology scratch;
            Device *candidate = scratch.addDevice(m);
            candidate->name = QStringLiteral("\x01candidate");
            QString error;
            ok = m_topology.freePortPair(*from, *candidate, type, &error).has_value();
            if (!ok) {
                const QString what = type ? portMediaName(cableMedia(*type)) : QString();
                if (error.startsWith(from->name)) {
                    reason = QString("no free %1 port on %2").arg(what.isEmpty() ? QStringLiteral("matching") : what, from->name);
                    if (fromProblem.isEmpty())
                        fromProblem = reason;
                } else if (error.startsWith(candidate->name)) {
                    reason = what.isEmpty() ? QStringLiteral("no usable port") : QString("no %1 port").arg(what);
                    if (modelOffersPortFor(m, type))
                        reason += QString(" — add a %1 module after placing").arg(what.isEmpty() ? QStringLiteral("suitable") : what);
                } else {
                    reason = QString("no port of the same kind as %1").arg(from->name);
                }
            }
        }
        anyOk = anyOk || ok;
        models << QVariantMap{{"id", m.id}, {"ok", ok}, {"reason", ok ? QString() : reason}};
    }
    if (usable && !anyOk)
        problem = !fromProblem.isEmpty() ? fromProblem : QString("Nothing can be connected to %1 with this cable").arg(from->name);
    return QVariantMap{{"problem", problem}, {"models", models}};
}

QVariantMap TopologyController::quickAdd(int fromDeviceId, const QString &model, qreal x, qreal y, const QString &cable)
{
    // Validate first, so a refusal leaves the topology (and the dirty flag) untouched.
    const QString modelId = model == "pc" ? QStringLiteral("PC-PT")
        : model == "switch" ? QStringLiteral("2960-24TT")
        : model == "router" ? QStringLiteral("2911") : model;
    if (!findModel(modelId))
        return QVariantMap{{"id", -1}, {"error", QString("Unknown device model")}};
    const QVariantMap options = quickAddOptions(fromDeviceId, cable);
    if (!options["problem"].toString().isEmpty())
        return QVariantMap{{"id", -1}, {"error", options["problem"].toString()}};
    for (const QVariant &entry : options["models"].toList()) {
        const QVariantMap m = entry.toMap();
        if (m["id"].toString() == modelId && !m["ok"].toBool())
            return QVariantMap{{"id", -1}, {"error", m["reason"].toString()}};
    }
    const int id = addDevice(modelId, x, y);
    if (id < 0)
        return QVariantMap{{"id", -1}, {"error", QString("Unknown device model")}};
    const QString error = connectDevices(fromDeviceId, id, cable);
    if (!error.isEmpty()) {
        removeDevice(id);
        return QVariantMap{{"id", -1}, {"error", error}};
    }
    return QVariantMap{{"id", id}, {"error", QString()}};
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
    for (const Device *d : {da, db}) {
        if (d->kind() == DeviceKind::Placeholder)
            return QString("%1 is not simulated yet: it cannot be cabled in NetSim").arg(d->name);
    }
    bool known = false;
    const std::optional<CableType> type = parseCable(cable, &known);
    if (!known)
        return "Unknown cable type";
    QString error;
    const auto ports = m_topology.freePortPair(*da, *db, type, &error);
    if (!ports) {
        // Point at the fix when a module would provide the missing port.
        for (const Device *dev : {da, db}) {
            if (error.startsWith(dev->name) && modelOffersPortFor(dev->model(), type))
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
    if (link->type == CableType::Placeholder)
        return "This cable is not simulated yet: it can only be removed";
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
            if (!iface->link && !iface->isVirtual() && iface->media != PortMedia::Other)
                ports << iface->name;
        }
    }
    return ports;
}

AnnotationObject *TopologyController::createAnnotation(const QString &kind)
{
    auto *object = new AnnotationObject(++m_lastAnnotationId, kind, this);
    connect(object, &AnnotationObject::edited, this, &TopologyController::markDirty);
    m_annotations << object;
    return object;
}

int TopologyController::addAnnotation(const QString &kind, qreal x, qreal y, qreal width, qreal height,
                                      const QString &color)
{
    if (kind != "box" && kind != "text")
        return -1;
    AnnotationObject *object = createAnnotation(kind);
    object->setColor(color);
    object->setGeometry(x, y, width, height);
    emit annotationsChanged();
    markDirty();
    return object->annotationId();
}

void TopologyController::removeAnnotation(int id)
{
    for (int i = 0; i < m_annotations.size(); ++i) {
        auto *object = static_cast<AnnotationObject *>(m_annotations[i]);
        if (object->annotationId() != id)
            continue;
        m_annotations.removeAt(i);
        object->deleteLater();
        emit annotationsChanged();
        markDirty();
        return;
    }
}

QObject *TopologyController::annotation(int id) const
{
    for (QObject *object : m_annotations) {
        if (static_cast<AnnotationObject *>(object)->annotationId() == id)
            return object;
    }
    return nullptr;
}

void TopologyController::clearAnnotations()
{
    for (QObject *object : std::as_const(m_annotations))
        object->deleteLater();
    m_annotations.clear();
    m_lastAnnotationId = 0;
    emit annotationsChanged();
}

void TopologyController::newFile()
{
    emit aboutToReset();
    dropAllObjects();
    clearAnnotations();
    m_loading = true;
    m_topology.clear();
    m_loading = false;
    refresh();
    m_imported = false;
    m_importWarnings.clear();
    m_saveWarnings.clear();
    m_source.reset();
    setFile({}, false);
}

static QString commit(QSaveFile &file, const QByteArray &data, const QString &path)
{
    if (file.write(data) != data.size() || !file.commit())
        return QString("Cannot write %1: %2").arg(path, file.errorString());
    return {};
}

QString TopologyController::save(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    const bool pkt = QFileInfo(path).suffix().toLower() == "pkt";
    QSaveFile file(path);
    if (pkt) {
        if (!m_source)
            return "Exporting networks built in NetSim comes in a later version";
        PktExport out = exportPacketTracer(m_topology, *m_source, int(m_annotations.size()));
        if (!out.result)
            return out.result.error;
        if (!file.open(QIODevice::WriteOnly))
            return QString("Cannot write %1: %2").arg(path, file.errorString());
        const QString error = commit(file, encodePktFile(out.xml), path);
        if (!error.isEmpty())
            return error;
        m_source = std::move(out.document); // the next save compares against what is on disk
        m_saveWarnings = out.warnings;
        m_imported = false;
        m_importWarnings.clear();
        setFile(QFileInfo(path).fileName(), false);
        return {};
    }
    if (!file.open(QIODevice::WriteOnly))
        return QString("Cannot write %1: %2").arg(path, file.errorString());
    QJsonObject root = toJson(m_topology);
    QJsonArray notes;
    for (QObject *object : std::as_const(m_annotations))
        notes.append(static_cast<AnnotationObject *>(object)->toJson());
    if (!notes.isEmpty())
        root["annotations"] = notes;
    const QString error = commit(file, QJsonDocument(root).toJson(), path);
    if (!error.isEmpty())
        return error;
    m_saveWarnings.clear();
    if (m_source)
        m_saveWarnings << "Packet Tracer content not kept in .netsim.json: physical workspace, scenarios, clusters, options";
    m_source.reset();
    m_imported = false;
    m_importWarnings.clear();
    setFile(QFileInfo(path).fileName(), false);
    return {};
}

QString TopologyController::load(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString("Cannot open %1: %2").arg(path, file.errorString());
    const QByteArray data = file.readAll();
    const QString suffix = QFileInfo(path).suffix().toLower();
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    // Packet Tracer files are binary; anything that is not JSON is tried as one.
    if (suffix == "pkt" || suffix == "pka" || doc.isNull())
        return importPacketTracer(data, path);
    if (!doc.isObject())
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
    clearAnnotations();
    m_loading = true;
    QStringList migrationWarnings; // what an older file contained that no longer exists
    const Result result = fromJson(doc.object(), m_topology, &migrationWarnings);
    for (const QJsonValue &value : doc.object()["annotations"].toArray()) {
        const QJsonObject note = value.toObject();
        if (AnnotationObject::isValid(note)) // a damaged note is skipped, not fatal
            createAnnotation(note["kind"].toString())->fromJson(note);
    }
    m_loading = false;
    emit annotationsChanged();
    refresh();
    m_imported = false;
    m_source.reset();
    m_saveWarnings.clear();
    m_importWarnings = migrationWarnings;
    setFile(QFileInfo(path).fileName(), false);
    return result.error;
}

QString TopologyController::importPacketTracer(const QByteArray &data, const QString &path)
{
    // Validate first: a file we cannot read must leave the open network intact.
    {
        Topology scratch;
        const PktImport check = importPacketTracerFile(data, scratch);
        if (!check.result)
            return check.result.error;
    }
    emit aboutToReset();
    dropAllObjects();
    clearAnnotations();
    m_loading = true;
    PktImport result = importPacketTracerFile(data, m_topology);
    m_loading = false;
    refresh();
    m_imported = true;
    m_importWarnings = result.warnings;
    m_saveWarnings.clear();
    m_source.reset();
    if (result.document && result.document->majorVersion >= 9) {
        m_source = std::move(result.document);
        setFile(QFileInfo(path).fileName(), false);
    } else {
        m_importWarnings.prepend(QString("Packet Tracer %1 files can be opened but not saved back; use Save As .netsim.json")
                                     .arg(result.packetTracerVersion));
        setFile(QFileInfo(path).completeBaseName() + " (imported)", false);
    }
    return result.result.error;
}
