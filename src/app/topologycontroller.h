#pragma once

#include "core/topology.h"

#include <QHash>
#include <QObject>
#include <QUrl>
#include <QVariantList>

class DeviceObject;

// Owns the simulated network and exposes its structure to QML.
class TopologyController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QList<QObject *> devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList links READ links NOTIFY changed)
    Q_PROPERTY(QVariantList diagnostics READ diagnostics NOTIFY changed)
    Q_PROPERTY(QString fileName READ fileName NOTIFY fileChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY fileChanged)

public:
    explicit TopologyController(QObject *parent = nullptr);
    ~TopologyController() override;

    sim::Topology &topology() { return m_topology; }

    QList<QObject *> devices() const { return m_deviceList; }
    QVariantList links() const;
    QVariantList diagnostics() const;
    QString fileName() const { return m_fileName; }
    bool dirty() const { return m_dirty; }

    // kind: "pc" | "switch" | "router". Returns the new device id.
    Q_INVOKABLE int addDevice(const QString &kind, qreal x, qreal y);
    Q_INVOKABLE void removeDevice(int id);
    Q_INVOKABLE QObject *device(int id) const;
    // Cables the first free port of each device. Returns "" or an error message.
    Q_INVOKABLE QString connectDevices(int a, int b);
    // Moves one end of a cable to another port of the same device.
    Q_INVOKABLE QString setLinkPort(int linkId, int deviceId, const QString &interfaceName);
    Q_INVOKABLE void removeLink(int id);
    // Unconnected ports of a device, for the port picker.
    Q_INVOKABLE QStringList freePorts(int deviceId) const;

    Q_INVOKABLE void newFile();
    Q_INVOKABLE QString save(const QUrl &url);
    Q_INVOKABLE QString load(const QUrl &url);

    void markDirty();

signals:
    void devicesChanged();
    void changed();     // any structural or configuration change
    void fileChanged();
    void aboutToReset(); // the whole topology is being replaced

private:
    void refresh();
    void dropAllObjects();
    void setFile(const QString &name, bool dirty);

    sim::Topology m_topology;
    QHash<int, DeviceObject *> m_objects;
    QList<QObject *> m_deviceList;
    QString m_fileName;
    bool m_dirty = false;
    bool m_loading = false;
};
