#pragma once

#include "core/device.h"

#include <QObject>
#include <QVariantList>

class TerminalObject;
class TopologyController;

// QML-facing view of one device: properties to display, setters that return an error
// string ("" on success) for inline validation, and the device's terminal.
class DeviceObject : public QObject {
    Q_OBJECT
    Q_PROPERTY(int deviceId READ deviceId CONSTANT)
    Q_PROPERTY(QString kind READ kind CONSTANT)
    Q_PROPERTY(QString hostname READ hostname NOTIFY changed)
    Q_PROPERTY(qreal x READ x NOTIFY positionChanged)
    Q_PROPERTY(qreal y READ y NOTIFY positionChanged)
    Q_PROPERTY(QVariantList interfaces READ interfaces NOTIFY changed)
    Q_PROPERTY(QString gateway READ gateway NOTIFY changed)
    Q_PROPERTY(QVariantList routes READ routes NOTIFY changed)
    Q_PROPERTY(QVariantList arpTable READ arpTable NOTIFY tablesChanged)
    Q_PROPERTY(QVariantList macTable READ macTable NOTIFY tablesChanged)
    Q_PROPERTY(QObject *terminal READ terminal CONSTANT)

public:
    DeviceObject(sim::Device *device, TopologyController *controller);
    ~DeviceObject() override;

    int deviceId() const { return m_id; }
    QString kind() const;
    QString hostname() const;
    qreal x() const;
    qreal y() const;
    QVariantList interfaces() const;
    QString gateway() const;
    QVariantList routes() const;
    QVariantList arpTable() const;
    QVariantList macTable() const;
    QObject *terminal() const;

    Q_INVOKABLE void setPosition(qreal x, qreal y);
    Q_INVOKABLE QString setHostname(const QString &name);
    // Empty `ip` clears the address. `mask` accepts "/24", "24" or "255.255.255.0".
    Q_INVOKABLE QString setAddress(const QString &interfaceName, const QString &ip, const QString &mask);
    Q_INVOKABLE void setAdminUp(const QString &interfaceName, bool up);
    Q_INVOKABLE QString setGateway(const QString &text);
    Q_INVOKABLE QString addRoute(const QString &network, const QString &mask, const QString &nextHop);
    Q_INVOKABLE void removeRoute(int index);
    Q_INVOKABLE void refreshTables() { emit tablesChanged(); }

    // Called by the controller just before the core device is destroyed.
    void detach();
    void notifyChanged() { emit changed(); }

signals:
    void changed();
    void positionChanged();
    void tablesChanged();

private:
    sim::Device *m_device; // null after detach()
    TopologyController *m_controller;
    int m_id;
    QString m_kind;
    TerminalObject *m_terminal = nullptr;
};
