#pragma once

#include "core/result.h"

#include <QByteArray>

namespace sim {

// Container format of Cisco Packet Tracer files (.pkt / .pka). The content is XML,
// zlib-compressed, lightly obfuscated and — since Packet Tracer 7 — encrypted with
// Twofish in EAX mode using a fixed key. Older versions only obfuscate and compress.

// Unwraps a file to its XML. Fails with a message if it is neither format.
Result decodePktFile(const QByteArray &file, QByteArray *xml);
// Wraps XML in the modern (encrypted) container.
QByteArray encodePktFile(const QByteArray &xml);

} // namespace sim
