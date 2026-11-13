#pragma once

#include <QByteArray>
#include <array>
#include <cstdint>

namespace sim {

// Twofish block cipher with a 128-bit key (encryption direction only, which is all
// that EAX mode needs).
class Twofish {
public:
    explicit Twofish(const std::array<quint8, 16> &key);
    void encryptBlock(const quint8 in[16], quint8 out[16]) const;

private:
    quint32 g(quint32 x) const;
    std::array<quint32, 40> m_subkeys{};
    std::array<quint32, 2> m_s{};
};

// EAX authenticated encryption (OMAC + CTR) over Twofish, with an empty header and a
// 16-byte tag appended to the ciphertext.
QByteArray eaxEncrypt(const Twofish &cipher, const QByteArray &nonce, const QByteArray &plaintext);
// Returns false (leaving `plaintext` untouched) if the tag does not verify.
bool eaxDecrypt(const Twofish &cipher, const QByteArray &nonce, const QByteArray &data, QByteArray *plaintext);

} // namespace sim
