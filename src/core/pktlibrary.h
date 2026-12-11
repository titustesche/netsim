#pragma once

#include "core/ptxml.h"
#include "core/result.h"

#include <QStringList>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>

namespace sim {

class PktDocument;

// The blank base document new networks are exported from (design §5), made from a Packet Tracer 9
// document whose personal data is already stripped: everything but the location tree, the home
// rack with its Power Distribution Device and the document-wide settings is removed. Null when the
// document has no home rack holding a Power Distribution Device.
std::unique_ptr<ptxml::Element> ptMakeBaseDocument(const ptxml::Element &stripped);

// Builds NetSim's template library (design §1.3): strips every *.pkt directly in `sourceDir` into
// `outDir` under the same name and writes outDir/base.pkt from sourceDir/baseSource. Fails (writing
// nothing) if a file cannot be read, any result fails the privacy gate (with ptPrivateStrings()) or
// base.pkt fails the consistency check. `log` gets one line per file written.
Result ptBuildLibrary(const QString &sourceDir, const QString &outDir, const QString &baseSource, QStringList *log);

// Where Packet Tracer put a library device: in a rack, on the office floor, or in a container of its
// own outside the location tree (an industrial control panel's cabinet, for example).
enum class PtContainerKind { Rack, Office, Own };

// The kind of container a device NODE sits in: a rack (NODE TYPE 4); its own when the container is
// no place (TYPE 0 to 3) and holds that NODE only; the office otherwise, and when there is none.
PtContainerKind ptContainerKind(const ptxml::Element *container);

// The rack HOMERACK names in this PHYSICALWORKSPACE: the first rack of the NODE it names (the main
// wiring closet), or that NODE if it is a rack itself; null if there is none.
ptxml::Element *ptHomeRack(ptxml::Element &workspace);

struct PtDeviceTemplate {
    const ptxml::Element *device = nullptr;    // its DEVICE
    const ptxml::Element *node = nullptr;      // its physical NODE (last uuid of WORKSPACE/PHYSICAL)
    const ptxml::Element *container = nullptr; // the NODE holding it
    PtContainerKind containerKind = PtContainerKind::Rack;
    QString file;                              // "Network Devices.pkt"
};

// A rack after the first one, with its Power Distribution Device (design §4).
struct PtRackTemplate {
    const ptxml::Element *rack = nullptr, *pddDevice = nullptr, *pddNode = nullptr;
};

// NetSim's template library at run time (design §1.2, §2, §4, §5): every *.pkt directly in the
// given folders (earlier folders win per model), loaded once on first use and kept for the session.
// The elements handed out belong to the library and stay valid as long as it lives.
class PtTemplateLibrary {
public:
    explicit PtTemplateLibrary(QStringList folders); // reads nothing yet
    ~PtTemplateLibrary();
    PtTemplateLibrary(const PtTemplateLibrary &) = delete;
    PtTemplateLibrary &operator=(const PtTemplateLibrary &) = delete;

    // NETSIM_PT_LIBRARY (split on QDir::listSeparator()), else the platform location.
    static QStringList defaultFolders();
    const QStringList &folders() const;
    bool loaded() const; // whether ensureLoaded() has run
    // Loads the template files once (thread-safe); true if at least one is usable.
    bool ensureLoaded();
    // "Template file <name> could not be read and was skipped." per skipped file, each returned once.
    QStringList takeProblems();

    // The device Packet Tracer's palette would create for this ENGINE/TYPE and model (§2); loads.
    std::optional<PtDeviceTemplate> deviceTemplate(const QString &ptType, const QString &model);
    // A MODULE element whose MODEL is `moduleId`, from any library device; null if none; loads.
    const ptxml::Element *moduleTemplate(const QString &moduleId);
    // A second rack with its Power Distribution Device (§4); loads.
    std::optional<PtRackTemplate> rackTemplate();
    // The X step Packet Tracer left after this model in a rack; the most common step if never seen.
    int rackHeight(const QString &model);
    // The highest rack top seen in the library (X + height).
    int rackCapacity();
    // base.pkt from the first folder holding one (deviceRef empty); null if missing or failing a gate.
    std::unique_ptr<PktDocument> baseDocument();

private:
    struct Index;
    QStringList m_folders;
    std::once_flag m_once;
    std::atomic<bool> m_loaded{false};
    std::unique_ptr<Index> m_index;
    std::mutex m_problemsMutex;
    QStringList m_problems;
};

} // namespace sim
