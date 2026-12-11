#pragma once

#include "core/pktdocument.h"
#include "core/pktlibrary.h"
#include "core/topology.h"

#include <QHash>
#include <memory>
#include <QObject>
#include <QUrl>
#include <QVariantList>

class AnnotationObject;
class DeviceObject;
class QThread;

// Owns the simulated network and exposes its structure to QML.
class TopologyController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QList<QObject *> devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList links READ links NOTIFY changed)
    Q_PROPERTY(QVariantList diagnostics READ diagnostics NOTIFY changed)
    // Device palette: [{family, models: [{id, name, description, icon}]}]
    Q_PROPERTY(QVariantList catalog READ catalog CONSTANT)
    // Sidebar groups: [{id, label, models: [{id, name, description, icon}]}] in display order.
    Q_PROPERTY(QVariantList categories READ categories CONSTANT)
    // Cable choices: [{id, name}] with "auto" first.
    Q_PROPERTY(QVariantList cableTypes READ cableTypes CONSTANT)
    // Boxes and text notes, in drawing order (first = furthest back).
    Q_PROPERTY(QList<QObject *> annotations READ annotations NOTIFY annotationsChanged)
    Q_PROPERTY(QString fileName READ fileName NOTIFY fileChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY fileChanged)
    // Set by load(): what the opened Packet Tracer file contained that we cannot represent.
    Q_PROPERTY(QStringList importWarnings READ importWarnings NOTIFY fileChanged)
    // True when the open network came from a Packet Tracer file and has not been saved since.
    Q_PROPERTY(bool imported READ imported NOTIFY fileChanged)
    // True after opening a file from an older Packet Tracer version (design §9.3) or an activity
    // (.pka) until it is saved: Save asks for a new name, so the original is kept.
    Q_PROPERTY(bool needsNewName READ needsNewName NOTIFY fileChanged)
    // Set by load() when Save will write a new file instead of the opened one (an older Packet
    // Tracer version or an activity): information for the user, not a loss like importWarnings.
    Q_PROPERTY(QString importNotice READ importNotice NOTIFY fileChanged)
    // What the last save could not keep or write, shown like importWarnings.
    Q_PROPERTY(QStringList saveWarnings READ saveWarnings NOTIFY fileChanged)

public:
    explicit TopologyController(QObject *parent = nullptr);
    ~TopologyController() override;

    sim::Topology &topology() { return m_topology; }
    // Packet Tracer templates for new devices and modules, loaded on first use and kept for the session.
    const sim::PtTemplateLibrary &library() const { return *m_library; }

    QList<QObject *> devices() const { return m_deviceList; }
    QVariantList links() const;
    QVariantList diagnostics() const;
    QVariantList catalog() const;
    QVariantList cableTypes() const;
    QVariantList categories() const;
    QList<QObject *> annotations() const { return m_annotations; }
    QString fileName() const { return m_fileName; }
    bool dirty() const { return m_dirty; }
    QStringList importWarnings() const { return m_importWarnings; }
    bool imported() const { return m_imported; }
    bool needsNewName() const { return m_needsNewName; }
    QString importNotice() const { return m_importNotice; }
    QStringList saveWarnings() const { return m_saveWarnings; }

    // `model` is a catalog id ("2911", "Laptop-PT", ...); "pc", "switch" and "router"
    // pick the usual model of that family. Returns the new device id, or -1.
    Q_INVOKABLE int addDevice(const QString &model, qreal x, qreal y);
    // For a cable dragged from `fromDeviceId` onto empty canvas: {problem, models: [{id, ok, reason}]}
    // for every catalog model. `problem` is "" or why nothing at all can be connected.
    Q_INVOKABLE QVariantMap quickAddOptions(int fromDeviceId, const QString &cable) const;
    // Places `model` at (x, y) and cables it to `fromDeviceId`: {id, error}. On failure the new
    // device is removed again and id is -1.
    Q_INVOKABLE QVariantMap quickAdd(int fromDeviceId, const QString &model, qreal x, qreal y, const QString &cable);
    Q_INVOKABLE void removeDevice(int id);
    Q_INVOKABLE QObject *device(int id) const;
    // Cables the first suitable free ports of two devices. `cable` is "auto" (choose the
    // right cable), "straight", "cross", "fiber" or "serial". Returns "" or an error.
    Q_INVOKABLE QString connectDevices(int a, int b, const QString &cable = QStringLiteral("auto"));
    Q_INVOKABLE QString setLinkCable(int linkId, const QString &cable);
    // Moves one end of a cable to another port of the same device.
    Q_INVOKABLE QString setLinkPort(int linkId, int deviceId, const QString &interfaceName);
    Q_INVOKABLE void removeLink(int id);
    // Unconnected ports of a device NetSim simulates, for the port picker.
    Q_INVOKABLE QStringList freePorts(int deviceId) const;

    // kind: "box" | "text". Returns the new annotation's id, or -1.
    Q_INVOKABLE int addAnnotation(const QString &kind, qreal x, qreal y, qreal width, qreal height,
                                  const QString &color);
    Q_INVOKABLE void removeAnnotation(int id);
    Q_INVOKABLE QObject *annotation(int id) const;

    Q_INVOKABLE void newFile();
    // Writes a Packet Tracer file (.pkt only): the opened document with NetSim's edits, or a new one
    // built from the blank base document for a network without one. Returns "" or an error.
    Q_INVOKABLE QString save(const QUrl &url);
    // Opens a Packet Tracer file (.pkt / .pka); anything else leaves the open network unchanged.
    Q_INVOKABLE QString load(const QUrl &url);

    void markDirty();

signals:
    void devicesChanged();
    void annotationsChanged();
    void changed();     // any structural or configuration change
    void fileChanged();
    void aboutToReset(); // the whole topology is being replaced

private:
    void refresh(bool edited = true);
    void dropAllObjects();
    void clearAnnotations();
    AnnotationObject *createAnnotation(const QString &kind);
    void setFile(const QString &name, bool dirty);

    sim::Topology m_topology;
    QHash<int, DeviceObject *> m_objects;
    QList<QObject *> m_deviceList;
    QList<QObject *> m_annotations;
    int m_lastAnnotationId = 0;
    QString m_fileName;
    bool m_dirty = false;
    bool m_imported = false;
    bool m_needsNewName = false;
    QString m_importNotice;
    QStringList m_importWarnings;
    QStringList m_saveWarnings;
    std::unique_ptr<sim::PktDocument> m_source; // the Packet Tracer file being edited
    std::unique_ptr<sim::PtTemplateLibrary> m_library;
    QThread *m_preload = nullptr; // loads m_library in the background; joined on destruction
    bool m_loading = false;
};
