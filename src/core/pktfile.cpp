#include "core/pktfile.h"

#include "core/twofish.h"

namespace sim {

namespace {

const std::array<quint8, 16> kKey = {137, 137, 137, 137, 137, 137, 137, 137, 137, 137, 137, 137, 137, 137, 137, 137};
const QByteArray kNonce(16, char(16));

// XML documents decompress to something that starts with a tag.
bool looksLikeXml(const QByteArray &data)
{
    return data.trimmed().startsWith('<');
}

// Each byte is XORed with (length - index); the result is qCompress data
// (4-byte big-endian size, then a zlib stream).
QByteArray unmaskAndInflate(const QByteArray &masked)
{
    QByteArray data(masked.size(), '\0');
    const qsizetype length = masked.size();
    for (qsizetype i = 0; i < length; ++i)
        data[i] = char(quint8(masked[i]) ^ quint8(length - i));
    // qUncompress logs a warning on corrupt input; an empty result is our signal.
    return qUncompress(data);
}

} // namespace

Result decodePktFile(const QByteArray &file, QByteArray *xml)
{
    if (file.size() < 20)
        return Result::fail("Not a Packet Tracer file");

    // Modern format: the file is reversed and XORed with (length - index * length),
    // which undoes to the EAX ciphertext.
    const qsizetype length = file.size();
    QByteArray ciphertext(length, '\0');
    for (qsizetype i = 0; i < length; ++i)
        ciphertext[i] = char(quint8(file[length - 1 - i]) ^ quint8(length - i * length));

    QByteArray masked;
    if (eaxDecrypt(Twofish(kKey), kNonce, ciphertext, &masked)) {
        const QByteArray inflated = unmaskAndInflate(masked);
        if (looksLikeXml(inflated)) {
            *xml = inflated;
            return Result::success();
        }
        return Result::fail("The Packet Tracer file is damaged");
    }

    // Packet Tracer 5/6: no encryption.
    const QByteArray inflated = unmaskAndInflate(file);
    if (looksLikeXml(inflated)) {
        *xml = inflated;
        return Result::success();
    }
    return Result::fail("Not a Packet Tracer file, or a version that is not supported");
}

QByteArray encodePktFile(const QByteArray &xml)
{
    QByteArray masked = qCompress(xml);
    const qsizetype maskedLength = masked.size();
    for (qsizetype i = 0; i < maskedLength; ++i)
        masked[i] = char(quint8(masked[i]) ^ quint8(maskedLength - i));

    const QByteArray ciphertext = eaxEncrypt(Twofish(kKey), kNonce, masked);
    const qsizetype length = ciphertext.size();
    QByteArray file(length, '\0');
    for (qsizetype i = 0; i < length; ++i)
        file[length - 1 - i] = char(quint8(ciphertext[i]) ^ quint8(length - i * length));
    return file;
}

} // namespace sim
