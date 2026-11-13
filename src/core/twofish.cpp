#include "core/twofish.h"

#include <cstring>

namespace sim {

namespace {

quint8 ror4(quint8 x, int n) { return quint8(((x >> n) | (x << (4 - n))) & 0xF); }

// The q0/q1 byte permutations, built from their 4-bit tables as in the Twofish paper.
std::array<quint8, 256> makeQ(const quint8 t[4][16])
{
    std::array<quint8, 256> q{};
    for (int x = 0; x < 256; ++x) {
        const quint8 a0 = quint8(x >> 4), b0 = quint8(x & 15);
        const quint8 a1 = a0 ^ b0, b1 = quint8(a0 ^ ror4(b0, 1) ^ ((8 * a0) & 15));
        const quint8 a2 = t[0][a1], b2 = t[1][b1];
        const quint8 a3 = a2 ^ b2, b3 = quint8(a2 ^ ror4(b2, 1) ^ ((8 * a2) & 15));
        q[size_t(x)] = quint8(16 * t[3][b3] + t[2][a3]);
    }
    return q;
}

const quint8 kT0[4][16] = {{0x8, 0x1, 0x7, 0xD, 0x6, 0xF, 0x3, 0x2, 0x0, 0xB, 0x5, 0x9, 0xE, 0xC, 0xA, 0x4},
                           {0xE, 0xC, 0xB, 0x8, 0x1, 0x2, 0x3, 0x5, 0xF, 0x4, 0xA, 0x6, 0x7, 0x0, 0x9, 0xD},
                           {0xB, 0xA, 0x5, 0xE, 0x6, 0xD, 0x9, 0x0, 0xC, 0x8, 0xF, 0x3, 0x2, 0x4, 0x7, 0x1},
                           {0xD, 0x7, 0xF, 0x4, 0x1, 0x2, 0x6, 0xE, 0x9, 0xB, 0x3, 0x0, 0x8, 0x5, 0xC, 0xA}};
const quint8 kT1[4][16] = {{0x2, 0x8, 0xB, 0xD, 0xF, 0x7, 0x6, 0xE, 0x3, 0x1, 0x9, 0x4, 0x0, 0xA, 0xC, 0x5},
                           {0x1, 0xE, 0x2, 0xB, 0x4, 0xC, 0x3, 0x7, 0x6, 0xD, 0xA, 0x5, 0xF, 0x9, 0x0, 0x8},
                           {0x4, 0xC, 0x7, 0x5, 0x1, 0x6, 0x9, 0xA, 0x0, 0xE, 0xD, 0x8, 0x2, 0xB, 0x3, 0xF},
                           {0xB, 0x9, 0x5, 0x1, 0xC, 0x3, 0xD, 0xE, 0x6, 0x4, 0x7, 0xF, 0x2, 0x0, 0x8, 0xA}};

const std::array<quint8, 256> &q0()
{
    static const std::array<quint8, 256> q = makeQ(kT0);
    return q;
}
const std::array<quint8, 256> &q1()
{
    static const std::array<quint8, 256> q = makeQ(kT1);
    return q;
}

quint8 gfMul(quint8 a, quint8 b, int poly)
{
    int result = 0, x = a;
    while (b) {
        if (b & 1)
            result ^= x;
        x <<= 1;
        if (x & 0x100)
            x ^= poly;
        b >>= 1;
    }
    return quint8(result);
}

const quint8 kMds[4][4] = {{0x01, 0xEF, 0x5B, 0x5B}, {0x5B, 0xEF, 0xEF, 0x01}, {0xEF, 0x5B, 0x01, 0xEF}, {0xEF, 0x01, 0xEF, 0x5B}};
const quint8 kRs[4][8] = {{0x01, 0xA4, 0x55, 0x87, 0x5A, 0x58, 0xDB, 0x9E},
                          {0xA4, 0x56, 0x82, 0xF3, 0x1E, 0xC6, 0x68, 0xE5},
                          {0x02, 0xA1, 0xFC, 0xC1, 0x47, 0xAE, 0x3D, 0x19},
                          {0xA4, 0x55, 0x87, 0x5A, 0x58, 0xDB, 0x9E, 0x03}};

quint32 rol(quint32 x, int n) { return (x << n) | (x >> (32 - n)); }
quint32 ror(quint32 x, int n) { return (x >> n) | (x << (32 - n)); }
quint8 byteOf(quint32 x, int i) { return quint8(x >> (8 * i)); }

// The h function for a 128-bit key: two rounds of key-dependent q-box lookups, then MDS.
quint32 h(quint32 x, quint32 l0, quint32 l1)
{
    const quint8 y[4] = {
        q1()[q0()[q0()[byteOf(x, 0)] ^ byteOf(l1, 0)] ^ byteOf(l0, 0)],
        q0()[q0()[q1()[byteOf(x, 1)] ^ byteOf(l1, 1)] ^ byteOf(l0, 1)],
        q1()[q1()[q0()[byteOf(x, 2)] ^ byteOf(l1, 2)] ^ byteOf(l0, 2)],
        q0()[q1()[q1()[byteOf(x, 3)] ^ byteOf(l1, 3)] ^ byteOf(l0, 3)],
    };
    quint32 z = 0;
    for (int i = 0; i < 4; ++i) {
        quint8 v = 0;
        for (int j = 0; j < 4; ++j)
            v ^= gfMul(kMds[i][j], y[j], 0x169);
        z |= quint32(v) << (8 * i);
    }
    return z;
}

quint32 loadLe(const quint8 *p) { return quint32(p[0]) | quint32(p[1]) << 8 | quint32(p[2]) << 16 | quint32(p[3]) << 24; }
void storeLe(quint32 v, quint8 *p)
{
    p[0] = quint8(v);
    p[1] = quint8(v >> 8);
    p[2] = quint8(v >> 16);
    p[3] = quint8(v >> 24);
}

using Block = std::array<quint8, 16>;

Block xorBlocks(const Block &a, const Block &b)
{
    Block r;
    for (size_t i = 0; i < 16; ++i)
        r[i] = a[i] ^ b[i];
    return r;
}

// Doubling in GF(2^128), big-endian, as used by OMAC.
Block gfDouble(const Block &b)
{
    Block r;
    quint8 carry = 0;
    for (int i = 15; i >= 0; --i) {
        r[size_t(i)] = quint8((b[size_t(i)] << 1) | carry);
        carry = b[size_t(i)] >> 7;
    }
    if (carry)
        r[15] ^= 0x87;
    return r;
}

// OMAC of (15 zero bytes, tag, data): the tweaked MAC used by EAX.
Block omac(const Twofish &cipher, quint8 tag, const QByteArray &data)
{
    Block zero{}, l;
    cipher.encryptBlock(zero.data(), l.data());
    const Block b = gfDouble(l), p = gfDouble(b);

    QByteArray message(15, '\0');
    message.append(char(tag));
    message.append(data);

    Block x{};
    const qsizetype blocks = (message.size() + 15) / 16;
    for (qsizetype n = 0; n < blocks; ++n) {
        Block block{};
        const qsizetype length = qMin<qsizetype>(16, message.size() - n * 16);
        std::memcpy(block.data(), message.constData() + n * 16, size_t(length));
        if (n == blocks - 1) {
            if (length == 16) {
                block = xorBlocks(block, b);
            } else {
                block[size_t(length)] = 0x80;
                block = xorBlocks(block, p);
            }
        }
        block = xorBlocks(block, x);
        cipher.encryptBlock(block.data(), x.data());
    }
    return x;
}

// CTR keystream starting at `counter`, incremented as a big-endian integer.
QByteArray ctr(const Twofish &cipher, Block counter, const QByteArray &input)
{
    QByteArray output(input.size(), '\0');
    for (qsizetype offset = 0; offset < input.size(); offset += 16) {
        Block keystream;
        cipher.encryptBlock(counter.data(), keystream.data());
        const qsizetype length = qMin<qsizetype>(16, input.size() - offset);
        for (qsizetype i = 0; i < length; ++i)
            output[offset + i] = char(quint8(input[offset + i]) ^ keystream[size_t(i)]);
        for (int i = 15; i >= 0 && ++counter[size_t(i)] == 0; --i) {
        }
    }
    return output;
}

} // namespace

Twofish::Twofish(const std::array<quint8, 16> &key)
{
    const quint32 m0 = loadLe(&key[0]), m1 = loadLe(&key[4]), m2 = loadLe(&key[8]), m3 = loadLe(&key[12]);
    quint32 s[2];
    for (int i = 0; i < 2; ++i) {
        quint32 word = 0;
        for (int r = 0; r < 4; ++r) {
            quint8 v = 0;
            for (int c = 0; c < 8; ++c)
                v ^= gfMul(kRs[r][c], key[size_t(8 * i + c)], 0x14D);
            word |= quint32(v) << (8 * r);
        }
        s[i] = word;
    }
    m_s = {s[1], s[0]};
    for (quint32 i = 0; i < 20; ++i) {
        const quint32 a = h(2 * i * 0x01010101u, m0, m2);
        const quint32 b = rol(h((2 * i + 1) * 0x01010101u, m1, m3), 8);
        m_subkeys[2 * i] = a + b;
        m_subkeys[2 * i + 1] = rol(a + 2 * b, 9);
    }
}

quint32 Twofish::g(quint32 x) const
{
    return h(x, m_s[0], m_s[1]);
}

void Twofish::encryptBlock(const quint8 in[16], quint8 out[16]) const
{
    quint32 r[4];
    for (int i = 0; i < 4; ++i)
        r[i] = loadLe(in + 4 * i) ^ m_subkeys[size_t(i)];
    for (int round = 0; round < 16; ++round) {
        const quint32 t0 = g(r[0]), t1 = g(rol(r[1], 8));
        const quint32 f0 = t0 + t1 + m_subkeys[size_t(2 * round + 8)];
        const quint32 f1 = t0 + 2 * t1 + m_subkeys[size_t(2 * round + 9)];
        const quint32 r2 = ror(r[2] ^ f0, 1), r3 = rol(r[3], 1) ^ f1;
        r[2] = r[0];
        r[3] = r[1];
        r[0] = r2;
        r[1] = r3;
    }
    // Undo the last swap, then output whitening.
    const quint32 result[4] = {r[2], r[3], r[0], r[1]};
    for (int i = 0; i < 4; ++i)
        storeLe(result[i] ^ m_subkeys[size_t(4 + i)], out + 4 * i);
}

QByteArray eaxEncrypt(const Twofish &cipher, const QByteArray &nonce, const QByteArray &plaintext)
{
    const Block n = omac(cipher, 0, nonce);
    const Block hTag = omac(cipher, 1, QByteArray());
    QByteArray ciphertext = ctr(cipher, n, plaintext);
    const Block tag = xorBlocks(xorBlocks(n, hTag), omac(cipher, 2, ciphertext));
    ciphertext.append(reinterpret_cast<const char *>(tag.data()), 16);
    return ciphertext;
}

bool eaxDecrypt(const Twofish &cipher, const QByteArray &nonce, const QByteArray &data, QByteArray *plaintext)
{
    if (data.size() < 16)
        return false;
    const QByteArray ciphertext = data.left(data.size() - 16);
    const Block n = omac(cipher, 0, nonce);
    const Block expected = xorBlocks(xorBlocks(n, omac(cipher, 1, QByteArray())), omac(cipher, 2, ciphertext));
    quint8 difference = 0;
    for (int i = 0; i < 16; ++i)
        difference |= quint8(data[data.size() - 16 + i]) ^ expected[size_t(i)];
    if (difference != 0)
        return false;
    *plaintext = ctr(cipher, n, ciphertext);
    return true;
}

} // namespace sim
