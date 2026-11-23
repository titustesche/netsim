#pragma once

#include "core/pktdocument.h"
#include "core/result.h"
#include "core/runningconfig.h"

#include <QByteArray>
#include <QStringList>
#include <memory>

namespace sim {

class Topology;

struct PktExport {
    Result result;
    QByteArray xml;     // the updated document, written as Packet Tracer writes it
    QStringList warnings;
    std::unique_ptr<PktDocument> document; // the updated copy; its snapshot is what was written (null when refused)
};

class PtIds;
class PtTemplateLibrary;

// Writes NetSim's edits into a copy of the document a Packet Tracer file was imported from
// (design §9.1). Each value NetSim owns is recomputed and written only where it differs from the
// snapshot taken at import (or at the previous save); everything else stays as it was. Cables are
// added, removed or retyped, deleted devices go with every element that names them. Devices added
// in NetSim are cloned from `library`'s templates (null: none available), with values from `ids`
// (null: a randomly seeded one); what cannot be created (placeholders, models without a template)
// is left out with its cables and a warning. Changed modules are swapped as Packet Tracer does
// (design §6): a new card is the library's copy, and one without a copy is left out with its cables
// and a warning (its slot is empty in the file). Fails for a result that breaks the document's
// consistency in a way the source did not.
// `annotationCount` (NetSim's boxes and text notes) only adds a warning: Packet Tracer files do
// not get them. The library is loaded only when a device is added or a module fitted.
PktExport exportPacketTracer(const Topology &topology, const PktDocument &source, int annotationCount = 0,
                             PtTemplateLibrary *library = nullptr, PtIds *ids = nullptr);
// A network without a source document: exported into library->baseDocument(); every device is new.
// Fails when there is no base document.
PktExport exportPacketTracerFromScratch(const Topology &topology, int annotationCount, PtTemplateLibrary *library,
                                        PtIds *ids = nullptr);

// A configuration line as compared with the file's: trimmed, whitespace collapsed, lower case
// (so "dot1Q" and "dot1q" are the same), VLAN lists and single-address exclusions in one spelling.
QString configKey(const QString &line);
// Patches a RUNNINGCONFIG element: owned lines in `before` but not in `after` are removed, new
// ones are written where the old ones were or next to related lines; lines NetSim does not own
// stay where they are. Lines of `before` the file does not have (spelled in a way configKey
// does not recognise) are added to `unmatched` ("interface X: line", or the line for globals).
void mergeRunningConfig(ptxml::Element &runningConfig, const std::vector<ConfigBlock> &before,
                        const std::vector<ConfigBlock> &after, QStringList *unmatched = nullptr);
// Inserts interface blocks the file does not have where Packet Tracer puts them; portOrder = every
// physical port of the device in layout (document) order.
void insertInterfaceBlocks(ptxml::Element &runningConfig, const std::vector<ConfigBlock> &blocks, const QStringList &portOrder);
// Removes `interface P` and `interface P.<n>` blocks (with their "!") for each port P.
void removeInterfaceBlocks(ptxml::Element &runningConfig, const QStringList &ports);

} // namespace sim
