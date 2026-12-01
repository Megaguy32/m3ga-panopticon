#pragma once

// GPU-compressed thumbnails: BC7 (mode 6) takes 1 byte a pixel against 4 for RGBA, so a
// thumbnail costs a quarter of the memory, in RAM and on the GPU, and the GPU samples it
// directly. Only opaque images are compressed; anything with transparency stays RGBA.
//
// Mode 6 is one 7-bit-per-channel colour pair with a p-bit each, and sixteen 4-bit
// indices choosing a step between them: a good fit for photographs and screenshots at
// thumbnail size. Written from the BC7 format description; nothing is copied from any
// encoder. Image sizes must be multiples of 4 (see roundTo4).

#include <QByteArray>
#include <QImage>
#include <QSize>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace bc7 {

constexpr int kBlockBytes = 16;
constexpr uint8_t kWeights[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

inline int roundTo4(int v) { return std::max(4, (v + 2) & ~3); }

namespace detail {

struct BitWriter {
    uint64_t lo = 0, hi = 0;
    int pos = 0;
    void put(uint32_t value, int bits) {
        for (int i = 0; i < bits && pos < 128; ++i, ++pos) {
            const uint64_t bit = (value >> i) & 1u;
            if (pos < 64) {
                lo |= bit << pos;
            } else {
                hi |= bit << (pos - 64);
            }
        }
    }
};

struct BitReader {
    uint64_t lo, hi;
    int pos = 0;
    uint32_t get(int bits) {
        uint32_t v = 0;
        for (int i = 0; i < bits && pos < 128; ++i, ++pos) {
            const uint64_t bit = pos < 64 ? (lo >> pos) & 1u : (hi >> (pos - 64)) & 1u;
            v |= uint32_t(bit) << i;
        }
        return v;
    }
};

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Quantises a 0..255 value to an 8-bit endpoint whose low bit is 1 (the p-bit; opaque
// alpha of 255 forces it): 7 bits of precision
inline int quantise(float v) { return 2 * clampi(int(std::lround((v - 1.0f) * 0.5f)), 0, 127) + 1; }

// The 16 colours between endpoints e0 and e1 (8-bit values)
inline void palette(const int *e0, const int *e1, int pal[16][3]) {
    for (int k = 0; k < 16; ++k) {
        for (int c = 0; c < 3; ++c) {
            pal[k][c] = ((64 - kWeights[k]) * e0[c] + kWeights[k] * e1[c] + 32) >> 6;
        }
    }
}

// Best palette index for a pixel
inline int nearestIndex(const float *p, const int pal[16][3]) {
    int best = 0;
    float bestErr = 1e30f;
    for (int k = 0; k < 16; ++k) {
        const float d0 = pal[k][0] - p[0], d1 = pal[k][1] - p[1], d2 = pal[k][2] - p[2];
        const float err = d0 * d0 + d1 * d1 + d2 * d2;
        if (err < bestErr) {
            bestErr = err;
            best = k;
        }
    }
    return best;
}

} // namespace detail

// Encodes one 4x4 block of RGBA8 (row-major, 16 pixels, alpha ignored) into 16 bytes
inline void encodeBlock(const uint8_t *rgba, uint8_t *out) {
    float px[16][3];
    float mean[3] = {0, 0, 0};
    for (int i = 0; i < 16; ++i) {
        for (int c = 0; c < 3; ++c) {
            px[i][c] = rgba[i * 4 + c];
            mean[c] += px[i][c] / 16.0f;
        }
    }
    // Principal axis of the colours (power iteration on the covariance)
    float cov[3][3] = {};
    for (int i = 0; i < 16; ++i) {
        float d[3] = {px[i][0] - mean[0], px[i][1] - mean[1], px[i][2] - mean[2]};
        for (int a = 0; a < 3; ++a) {
            for (int b = 0; b < 3; ++b) {
                cov[a][b] += d[a] * d[b];
            }
        }
    }
    float axis[3] = {0.57f, 0.58f, 0.58f};
    for (int it = 0; it < 4; ++it) {
        float n[3];
        for (int a = 0; a < 3; ++a) {
            n[a] = cov[a][0] * axis[0] + cov[a][1] * axis[1] + cov[a][2] * axis[2];
        }
        const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len < 1e-6f) {
            break;
        }
        for (int a = 0; a < 3; ++a) {
            axis[a] = n[a] / len;
        }
    }
    float tmin = 1e30f, tmax = -1e30f;
    for (int i = 0; i < 16; ++i) {
        const float t = (px[i][0] - mean[0]) * axis[0] + (px[i][1] - mean[1]) * axis[1] + (px[i][2] - mean[2]) * axis[2];
        tmin = std::min(tmin, t);
        tmax = std::max(tmax, t);
    }
    float f0[3], f1[3];
    for (int c = 0; c < 3; ++c) {
        f0[c] = std::clamp(mean[c] + axis[c] * tmin, 0.0f, 255.0f);
        f1[c] = std::clamp(mean[c] + axis[c] * tmax, 0.0f, 255.0f);
    }

    int e0[3], e1[3], idx[16];
    for (int pass = 0; pass < 3; ++pass) {
        for (int c = 0; c < 3; ++c) {
            e0[c] = detail::quantise(f0[c]);
            e1[c] = detail::quantise(f1[c]);
        }
        int pal[16][3];
        detail::palette(e0, e1, pal);
        for (int i = 0; i < 16; ++i) {
            idx[i] = detail::nearestIndex(px[i], pal);
        }
        if (pass == 2) {
            break;
        }
        // Least squares: pull the endpoints to where these indices say they should be
        double saa = 0, sab = 0, sbb = 0, sap[3] = {}, sbp[3] = {};
        for (int i = 0; i < 16; ++i) {
            const double b = kWeights[idx[i]] / 64.0, a = 1.0 - b;
            saa += a * a;
            sab += a * b;
            sbb += b * b;
            for (int c = 0; c < 3; ++c) {
                sap[c] += a * px[i][c];
                sbp[c] += b * px[i][c];
            }
        }
        const double det = saa * sbb - sab * sab;
        if (std::abs(det) < 1e-9) {
            break;
        }
        for (int c = 0; c < 3; ++c) {
            f0[c] = float(std::clamp((sap[c] * sbb - sbp[c] * sab) / det, 0.0, 255.0));
            f1[c] = float(std::clamp((sbp[c] * saa - sap[c] * sab) / det, 0.0, 255.0));
        }
    }
    // The first index has no top bit: if it needs one, swap the endpoints and invert
    if (idx[0] >= 8) {
        for (int c = 0; c < 3; ++c) {
            std::swap(e0[c], e1[c]);
        }
        for (int i = 0; i < 16; ++i) {
            idx[i] = 15 - idx[i];
        }
    }
    detail::BitWriter w;
    w.put(0x40, 7); // mode 6
    for (int c = 0; c < 3; ++c) {
        w.put(uint32_t(e0[c] >> 1), 7);
        w.put(uint32_t(e1[c] >> 1), 7);
    }
    w.put(127, 7); // alpha 255 = 127 with the p-bit
    w.put(127, 7);
    w.put(1, 1); // p-bits
    w.put(1, 1);
    for (int i = 0; i < 16; ++i) {
        w.put(uint32_t(idx[i]), i == 0 ? 3 : 4);
    }
    std::memcpy(out, &w.lo, 8);
    std::memcpy(out + 8, &w.hi, 8);
}

// Compresses an opaque image (width and height multiples of 4)
inline QByteArray encode(const QImage &source) {
    const QImage img = source.format() == QImage::Format_RGBA8888 ? source : source.convertToFormat(QImage::Format_RGBA8888);
    const int bw = img.width() / 4, bh = img.height() / 4;
    QByteArray out(qsizetype(bw) * bh * kBlockBytes, Qt::Uninitialized);
    uint8_t block[64];
    for (int by = 0; by < bh; ++by) {
        for (int bx = 0; bx < bw; ++bx) {
            for (int y = 0; y < 4; ++y) {
                std::memcpy(block + y * 16, img.constScanLine(by * 4 + y) + bx * 16, 16);
            }
            encodeBlock(block, reinterpret_cast<uint8_t *>(out.data()) + (qsizetype(by) * bw + bx) * kBlockBytes);
        }
    }
    return out;
}

// Whether an image can be compressed: no transparency, sizes already rounded
inline bool suitable(const QImage &img) {
    if (img.isNull() || img.width() % 4 || img.height() % 4) {
        return false;
    }
    if (!img.hasAlphaChannel()) {
        return true;
    }
    const QImage rgba = img.convertToFormat(QImage::Format_RGBA8888);
    for (int y = 0; y < rgba.height(); ++y) {
        const uchar *line = rgba.constScanLine(y);
        for (int x = 0; x < rgba.width(); ++x) {
            if (line[x * 4 + 3] != 255) {
                return false;
            }
        }
    }
    return true;
}

// Back to pixels: for an unsupported GPU and for drag images
inline QImage decode(const QByteArray &blocks, QSize size) {
    QImage img(size, QImage::Format_RGBA8888);
    const int bw = size.width() / 4, bh = size.height() / 4;
    for (int by = 0; by < bh; ++by) {
        for (int bx = 0; bx < bw; ++bx) {
            detail::BitReader r{0, 0};
            std::memcpy(&r.lo, blocks.constData() + (qsizetype(by) * bw + bx) * kBlockBytes, 8);
            std::memcpy(&r.hi, blocks.constData() + (qsizetype(by) * bw + bx) * kBlockBytes + 8, 8);
            r.get(7);
            int e0[4], e1[4];
            for (int c = 0; c < 3; ++c) {
                e0[c] = int(r.get(7));
                e1[c] = int(r.get(7));
            }
            e0[3] = int(r.get(7));
            e1[3] = int(r.get(7));
            const int p0 = int(r.get(1)), p1 = int(r.get(1));
            for (int c = 0; c < 4; ++c) {
                e0[c] = e0[c] * 2 + p0;
                e1[c] = e1[c] * 2 + p1;
            }
            for (int i = 0; i < 16; ++i) {
                const int k = int(r.get(i == 0 ? 3 : 4));
                uchar *px = img.scanLine(by * 4 + i / 4) + (bx * 4 + i % 4) * 4;
                for (int c = 0; c < 4; ++c) {
                    px[c] = uchar(((64 - kWeights[k]) * e0[c] + kWeights[k] * e1[c] + 32) >> 6);
                }
            }
        }
    }
    return img;
}

} // namespace bc7
