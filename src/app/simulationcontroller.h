#pragma once

#include "core/simulator.h"

#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QTimer>
#include <QVariantMap>
#include <deque>

class TopologyController;

// The trace log as a list model for the simulation dock.
class EventListModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Roles { TraceIdRole = Qt::UserRole + 1, TimeRole, DeviceRole, DeviceIdRole, ActionRole, KindRole, SummaryRole, ReasonRole };
    static constexpr int kMaxRows = 5000;

    struct Row {
        sim::TraceEntry entry;
        QString device;
    };

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void append(const std::vector<Row> &rows);
    void clear();
    const Row *find(int traceId) const;

private:
    std::deque<Row> m_rows;
};

// Drives the virtual clock. Realtime mode follows the wall clock; simulation mode
// advances only when stepped, one visible packet event at a time.
class SimulationController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(qreal speed READ speed WRITE setSpeed NOTIFY speedChanged)
    Q_PROPERTY(QString timeText READ timeText NOTIFY timeChanged)
    Q_PROPERTY(bool hasPending READ hasPending NOTIFY timeChanged)
    Q_PROPERTY(QAbstractItemModel *events READ events CONSTANT)
    Q_PROPERTY(int eventCount READ eventCount NOTIFY eventCountChanged)
    Q_PROPERTY(QVariantMap selectedEvent READ selectedEvent NOTIFY selectedEventChanged)

public:
    static constexpr int kEventsPerTick = 2000; // keeps the UI responsive in a broadcast storm

    explicit SimulationController(TopologyController *topology, QObject *parent = nullptr);
    ~SimulationController() override;

    QString mode() const { return m_simulationMode ? "simulation" : "realtime"; }
    void setMode(const QString &mode);
    bool playing() const { return m_playing; }
    qreal speed() const { return m_speed; }
    void setSpeed(qreal speed);
    QString timeText() const;
    bool hasPending() const;
    QAbstractItemModel *events() { return &m_events; }
    int eventCount() const { return m_events.rowCount(); }
    QVariantMap selectedEvent() const { return m_selected; }

    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    // Simulation mode: advance to the next visible packet event.
    Q_INVOKABLE void step();
    // Clears the event list (pending traffic keeps going).
    Q_INVOKABLE void reset();
    Q_INVOKABLE void select(int traceId);

    // Advances realtime mode by `elapsedMs` of wall time. Called by the timer; public for tests.
    void tick(qint64 elapsedMs);

signals:
    void modeChanged();
    void playingChanged();
    void speedChanged();
    void timeChanged();
    void eventCountChanged();
    void selectedEventChanged();
    // A frame left `fromDeviceId` on cable `linkId`. kind: "arp" | "icmp" | "error".
    void packetMoved(int linkId, int fromDeviceId, const QString &kind, int traceId);
    void packetDropped(int deviceId, const QString &reason);

private:
    void flush();
    void updateTimers();
    QVariantMap describe(const EventListModel::Row &row) const;

    TopologyController *m_topology;
    EventListModel m_events;
    std::vector<sim::TraceEntry> m_pending;
    QVariantMap m_selected;
    QTimer m_timer;
    QElapsedTimer m_clock;
    bool m_simulationMode = false;
    bool m_playing = true;
    qreal m_speed = 1.0;
};
