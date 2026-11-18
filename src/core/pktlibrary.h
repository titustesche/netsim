#pragma once

#include "core/ptxml.h"
#include "core/result.h"

#include <QStringList>
#include <memory>

namespace sim {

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

} // namespace sim
