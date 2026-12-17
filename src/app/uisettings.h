#pragma once

#include <QObject>
#include <QSettings>
#include <QVariantMap>
#include <memory>

// Per-user interface settings: device keyboard shortcuts and remembered
// configuration-panel state. Persisted through QSettings.
class UiSettings : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap shortcuts READ shortcuts NOTIFY shortcutsChanged) // key -> model id
    // Alignment snapping while dragging (toolbar "Snap"); on by default.
    Q_PROPERTY(bool snapEnabled READ snapEnabled WRITE setSnapEnabled NOTIFY snapEnabledChanged)
public:
    // nullptr uses QSettings() (organisation/application names).
    explicit UiSettings(QSettings *storage = nullptr, QObject *parent = nullptr);
    ~UiSettings() override;

    QVariantMap shortcuts() const;
    Q_INVOKABLE QString shortcutFor(const QString &model) const;
    // Returns "" on success, otherwise a message saying why the key was refused.
    Q_INVOKABLE QString assignShortcut(const QString &key, const QString &model);
    Q_INVOKABLE void clearShortcut(const QString &model);
    Q_INVOKABLE void restoreDefaultShortcuts();
    Q_INVOKABLE static bool isReservedKey(const QString &key);

    Q_INVOKABLE QString configTab(const QString &kind) const;
    Q_INVOKABLE void setConfigTab(const QString &kind, const QString &tab);
    Q_INVOKABLE bool cardCollapsed(const QString &kind, const QString &card) const;
    Q_INVOKABLE void setCardCollapsed(const QString &kind, const QString &card, bool collapsed);

    bool snapEnabled() const;
    void setSnapEnabled(bool on);

signals:
    void shortcutsChanged();
    void configStateChanged();
    void snapEnabledChanged();

private:
    QVariantMap load() const;
    void save(const QVariantMap &map);

    std::unique_ptr<QSettings> m_owned;
    QSettings *m_s;
};
