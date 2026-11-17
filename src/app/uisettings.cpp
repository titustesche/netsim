#include "app/uisettings.h"

#include <QKeySequence>

#include "core/catalog.h"

namespace {
QVariantMap defaultShortcuts()
{
    return {{"1", "PC-PT"}, {"2", "2960-24TT"}, {"3", "2911"}, {"4", "3560-24PS"},
            {"5", "Server-PT"}, {"6", "Laptop-PT"}, {"7", "AccessPoint-PT"}, {"8", "Hub-PT"}};
}

// Single key with optional Shift in portable text; "" when empty or a multi-chord.
QString normalise(const QString &key)
{
    const QKeySequence seq(key.trimmed(), QKeySequence::PortableText);
    if (seq.count() != 1)
        return {};
    return seq.toString(QKeySequence::PortableText);
}

bool hasForbiddenModifier(const QString &portable)
{
    const QStringList parts = portable.split('+', Qt::SkipEmptyParts);
    for (int i = 0; i + 1 < parts.size(); ++i)
        if (parts[i] == "Ctrl" || parts[i] == "Meta" || parts[i] == "Alt")
            return true;
    return false;
}

// Storage keys may not contain '/', so the settings are model id -> key.
const QString kGroup = "shortcuts";
const QString kCustom = "shortcutsCustomised";
} // namespace

UiSettings::UiSettings(QSettings *storage, QObject *parent)
    : QObject(parent)
{
    if (!storage) {
        m_owned = std::make_unique<QSettings>();
        storage = m_owned.get();
    }
    m_s = storage;
}

UiSettings::~UiSettings() = default;

QVariantMap UiSettings::load() const
{
    if (!m_s->value(kCustom, false).toBool())
        return defaultShortcuts();
    QVariantMap out;
    m_s->beginGroup(kGroup);
    const QStringList models = m_s->childKeys();
    QVariantMap stored;
    for (const QString &model : models)
        stored.insert(model, m_s->value(model).toString());
    m_s->endGroup();
    // A hand-edited or outdated file must not kill a tool key or hold a key for a removed model.
    for (const QString &model : models) {
        const QString key = normalise(stored.value(model).toString());
        if (key.isEmpty() || isReservedKey(key) || out.contains(key) || !sim::findModel(model))
            continue;
        out.insert(key, model);
    }
    return out;
}

void UiSettings::save(const QVariantMap &map)
{
    m_s->remove(kGroup);
    m_s->beginGroup(kGroup);
    for (auto it = map.begin(); it != map.end(); ++it)
        m_s->setValue(it.value().toString(), it.key());
    m_s->endGroup();
    m_s->setValue(kCustom, true);
    m_s->sync();
    emit shortcutsChanged();
}

QVariantMap UiSettings::shortcuts() const { return load(); }

QString UiSettings::shortcutFor(const QString &model) const
{
    const QVariantMap map = load();
    for (auto it = map.begin(); it != map.end(); ++it)
        if (it.value().toString() == model)
            return it.key();
    return {};
}

bool UiSettings::isReservedKey(const QString &key)
{
    const QString k = normalise(key);
    if (k.isEmpty())
        return false;
    if (hasForbiddenModifier(k))
        return true;
    static const QStringList reserved{"V", "H", "C", "B", "T", "N", "O", "S", "Esc", "Del", "Delete", "Backspace"};
    return reserved.contains(k);
}

QString UiSettings::assignShortcut(const QString &key, const QString &model)
{
    const QString k = normalise(key);
    if (k.isEmpty())
        return tr("Not a single key: \"%1\"").arg(key);
    if (isReservedKey(k))
        return tr("%1 is reserved for the editor").arg(k);
    QVariantMap map = load();
    const QString holder = map.value(k).toString();
    if (!holder.isEmpty() && holder != model)
        return tr("%1 is already assigned to %2").arg(k, holder);
    for (auto it = map.begin(); it != map.end();) {
        if (it.value().toString() == model)
            it = map.erase(it);
        else
            ++it;
    }
    map.insert(k, model);
    save(map);
    return {};
}

void UiSettings::clearShortcut(const QString &model)
{
    QVariantMap map = load();
    bool changed = false;
    for (auto it = map.begin(); it != map.end();) {
        if (it.value().toString() == model) {
            it = map.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed)
        save(map);
}

void UiSettings::restoreDefaultShortcuts()
{
    m_s->remove(kGroup);
    m_s->remove(kCustom);
    m_s->sync();
    emit shortcutsChanged();
}

QString UiSettings::configTab(const QString &kind) const
{
    return m_s->value("configTab/" + kind).toString();
}

void UiSettings::setConfigTab(const QString &kind, const QString &tab)
{
    m_s->setValue("configTab/" + kind, tab);
    m_s->sync();
    emit configStateChanged();
}

bool UiSettings::cardCollapsed(const QString &kind, const QString &card) const
{
    return m_s->value("collapsed/" + kind).toStringList().contains(card);
}

void UiSettings::setCardCollapsed(const QString &kind, const QString &card, bool collapsed)
{
    QStringList list = m_s->value("collapsed/" + kind).toStringList();
    if (collapsed == list.contains(card))
        return;
    if (collapsed)
        list.append(card);
    else
        list.removeAll(card);
    m_s->setValue("collapsed/" + kind, list);
    m_s->sync();
    emit configStateChanged();
}
