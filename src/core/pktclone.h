#pragma once

#include "core/ptxml.h"

#include <QRandomGenerator>
#include <QSet>
#include <QString>
#include <functional>

namespace sim {

// The one source of the random values a new device in a Packet Tracer document needs (design §3).
// Seeded, so a fixed seed gives the same values; every value it hands out is new: neither handed out
// before nor in a document given to reserve().
class PtIds {
public:
    explicit PtIds(quint64 seed);
    static quint64 randomSeed(); // QRandomGenerator::system()

    // Remembers every save reference, memory address, MAC, serial number, uuid, DUID and IAID in the
    // document, so none is handed out again.
    void reserve(const ptxml::Element &root);

    QString saveRefId();     // "save-ref-id:" + random u64, decimal
    QString memoryAddress(); // decimal, multiple of 8, in [30000000000, 34000000000)
    QString uuid();          // "{8-4-4-4-12}", lower-case hex
    // "00D0.58EC.D1A7": a vendor prefix seen in Packet Tracer files (research §2), the rest random.
    // Its first five bytes are new too, so no block holds it.
    QString mac();
    QString macBlock();      // "00D0.58EC.D1": 5 bytes; callers append "01", "02", …
    // Same 3-letter prefix, 4 digits, 4 of [0-9A-Z], trailing "-" if the template has one; "" stays "".
    QString serial(const QString &templateSerial);
    QString hexGroups(int bytes, QChar separator, bool trailing); // PARTIAL_DUID "77-11-22-38-" shape
    QString iaid(); // a DHCPv6 IAID: decimal, below 2^31 like every one seen

    static QString linkLocal(const QString &mac);  // "FE80::" + EUI-64, upper case, no leading zeros
    // EUI-64 of the MAC's first 5 bytes + 00, no U/L flip: "0x00:E0:A3:FF:FE:37:EB:00"
    static QString ptpClockId(const QString &mac);

private:
    QString fresh(const std::function<QString()> &make); // `make` until the value is new; remembered
    QString freshMacPrefix(); // a new "XXXX.XXXX.XX": a vendor prefix and two random bytes; remembered

    QRandomGenerator m_random;
    QSet<QString> m_used;        // every value but MACs
    QSet<QString> m_macPrefixes; // the first five bytes of every MAC, "00D0.58EC.D1"
};

// Gives a cloned DEVICE and its NODE new values for every field of design §3's table except
// placement and name: SAVE_REF_ID, DEV_ADDR, MEM_ADDR, port MACs/BIA/link-locals, BUILD_IN_ADDR,
// Bluetooth MACs, BEACON_UUID, PTP_CLOCK_ID, PARTIAL_DUID, IAID, SERIALNUMBER with its license udi
// line, NODE UUID_STR and ORIGINAL_DEVICE_UUID. Every value is new in `ids`.
void ptRegenerateDevice(ptxml::Element &device, ptxml::Element &node, PtIds &ids);

class PtTemplateLibrary;

// Adds devices to a Packet Tracer document as copies of the library's templates (design §3), placed
// physically the way Packet Tracer places them (design §4).
class PtTemplateCloner {
public:
    PtTemplateCloner(PtTemplateLibrary &library, PtIds &ids);
    // Clones the library's template for (ptType, model) into the document under `root`: the DEVICE is
    // appended to NETWORK/DEVICES, its NODE placed as design §4 says, ids regenerated, and ENGINE/NAME
    // and the NODE name set to `name`. Returns the new DEVICE; null (document unchanged) without a template,
    // or for a rack device when the document has no rack, or a full one and the library no second rack.
    // The first add into a document reserves its values in `ids` (PtIds::reserve); later adds into the
    // same document rely on that, so values written into it meanwhile must come from `ids` too.
    ptxml::Element *addDevice(ptxml::Element &root, const QString &ptType, const QString &model, const QString &name);

private:
    PtTemplateLibrary &m_library;
    PtIds &m_ids;
    const ptxml::Element *m_reserved = nullptr; // the document whose values m_ids holds
};

// Changes a module in a Packet Tracer document as Packet Tracer does (design §6): the old card goes
// with its configuration and cables, the library's copy of the new one comes in as a freshly fitted card.
// Host settings naming an old port (DHCP, DHCPv6, DHCP server, NDv6) name the new card's port in its
// place, or go with the old port when the new card has none there.
class PtModuleSwapper {
public:
    // `library` may be null: emptying a slot (moduleId "") needs no template and never loads the library (§8a).
    PtModuleSwapper(PtTemplateLibrary *library, PtIds &ids);
    // Puts moduleId ("" = empty) into removable slot slotIndex (ptFittedModules order) of `device` in the
    // document under `root`, as design §6 says. False, with nothing changed, when the library (or a copy) is missing.
    bool swap(ptxml::Element &root, ptxml::Element &device, int slotIndex, const QString &moduleId);

private:
    PtTemplateLibrary *m_library;
    PtIds &m_ids;
    const ptxml::Element *m_reserved = nullptr; // the document whose values m_ids holds
};

} // namespace sim
