// shot.h: screenshots of the game's frame for scripts (TakeVimpScreenshot), the parts with no Direct3D in them.
//
// The capture worker converts a mapped frame to BGR, then encodes it as a JPEG data URI.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "frame_format.h"  // the DXGI format and colour space values, kLinearWhite

namespace shot {

// The size the picture is made: `maxWidth` wide at most (never wider than the frame), the frame's shape kept.
constexpr uint32_t kMinWidth = 64, kMaxWidth = 3840, kDefaultWidth = 1280;
struct Size {
    uint32_t w = 0, h = 0;
};
inline Size sizeFor(uint32_t srcW, uint32_t srcH, uint32_t maxWidth) {
    if (!srcW || !srcH) return {};
    maxWidth = std::clamp(maxWidth ? maxWidth : kDefaultWidth, kMinWidth, kMaxWidth);
    const uint32_t w = std::min(srcW, maxWidth);
    const uint32_t h = std::max<uint32_t>(1, static_cast<uint32_t>((static_cast<uint64_t>(srcH) * w + srcW / 2) / srcW));
    return {w, h};
}

// JPEG quality, 0..1 (FiveM's screenshot-basic takes the same), 0.92 when not given or out of range.
inline float qualityOf(double q) { return (q > 0 && q <= 1) ? static_cast<float>(q) : 0.92f; }

// The back buffer's formats a picture can be made of. HDR10 (PQ) is not: its colours would be wrong as sRGB.
enum class Kind { None, Bgra8, Rgba8, Rgb10, Half };
inline Kind kindOf(uint32_t format, uint32_t colorSpace) {
    switch (format) {
        case frameformat::FMT_B8G8R8A8_UNORM: return Kind::Bgra8;
        case frameformat::FMT_R8G8B8A8_UNORM: return Kind::Rgba8;
        case frameformat::FMT_R10G10B10A2_UNORM: return colorSpace == frameformat::CS_HDR10 ? Kind::None : Kind::Rgb10;
        case frameformat::FMT_R16G16B16A16_FLOAT: return Kind::Half;
        default: return Kind::None;
    }
}
inline uint32_t bytesPerPixel(Kind k) { return k == Kind::Half ? 8 : k == Kind::None ? 0 : 4; }

// An IEEE half to a float.
inline float half(uint16_t h) {
    const uint32_t sign = (h >> 15) & 1, exp = (h >> 10) & 0x1F, man = h & 0x3FF;
    float v;
    if (exp == 0) v = std::ldexp(static_cast<float>(man), -24);
    else if (exp == 31) v = man ? 0.0f : 65504.0f;  // NaN as black, infinity as the brightest
    else v = std::ldexp(static_cast<float>(man | 0x400), static_cast<int>(exp) - 25);
    return sign ? -v : v;
}
// Linear 0..1 to sRGB 0..255.
inline uint8_t srgb(float linear) {
    if (!(linear > 0)) return 0;
    if (linear >= 1) return 255;
    const float s = linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1 / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::lround(s * 255));
}

// One pixel of the back buffer (at `p`) as 8-bit B, G, R. FP16 is scRGB: its SDR white is kLinearWhite (the value the
// pages are drawn at), so that is the picture's white.
inline void pixel(Kind k, const uint8_t* p, uint8_t& b, uint8_t& g, uint8_t& r) {
    switch (k) {
        case Kind::Bgra8: b = p[0], g = p[1], r = p[2]; return;
        case Kind::Rgba8: r = p[0], g = p[1], b = p[2]; return;
        case Kind::Rgb10: {
            uint32_t v;
            std::memcpy(&v, p, 4);
            r = static_cast<uint8_t>((v & 0x3FF) >> 2), g = static_cast<uint8_t>(((v >> 10) & 0x3FF) >> 2), b = static_cast<uint8_t>(((v >> 20) & 0x3FF) >> 2);
            return;
        }
        case Kind::Half: {
            uint16_t c[3];
            std::memcpy(c, p, 6);
            r = srgb(half(c[0]) / frameformat::kLinearWhite), g = srgb(half(c[1]) / frameformat::kLinearWhite), b = srgb(half(c[2]) / frameformat::kLinearWhite);
            return;
        }
        default: b = g = r = 0;
    }
}

// The frame (`srcW` x `srcH`, rows `pitch` bytes apart) made `out` big: each pixel of the picture is the average of the
// box of frame pixels it covers. 24-bit BGR rows, `out.w * 3` bytes each, as WIC's JPEG encoder takes them.
inline std::vector<uint8_t> shrink(Kind k, const uint8_t* src, uint32_t pitch, uint32_t srcW, uint32_t srcH, Size out) {
    std::vector<uint8_t> dst(static_cast<size_t>(out.w) * out.h * 3);
    const uint32_t bpp = bytesPerPixel(k);
    if (!bpp || !out.w || !out.h) return dst;
    for (uint32_t y = 0; y < out.h; ++y) {
        const uint32_t y0 = static_cast<uint32_t>(static_cast<uint64_t>(y) * srcH / out.h);
        const uint32_t y1 = std::max(y0 + 1, static_cast<uint32_t>(static_cast<uint64_t>(y + 1) * srcH / out.h));
        for (uint32_t x = 0; x < out.w; ++x) {
            const uint32_t x0 = static_cast<uint32_t>(static_cast<uint64_t>(x) * srcW / out.w);
            const uint32_t x1 = std::max(x0 + 1, static_cast<uint32_t>(static_cast<uint64_t>(x + 1) * srcW / out.w));
            uint32_t sb = 0, sg = 0, sr = 0, n = 0;
            for (uint32_t yy = y0; yy < y1 && yy < srcH; ++yy) {
                const uint8_t* row = src + static_cast<size_t>(yy) * pitch;
                for (uint32_t xx = x0; xx < x1 && xx < srcW; ++xx) {
                    uint8_t b, g, r;
                    pixel(k, row + static_cast<size_t>(xx) * bpp, b, g, r);
                    sb += b, sg += g, sr += r, ++n;
                }
            }
            uint8_t* o = dst.data() + (static_cast<size_t>(y) * out.w + x) * 3;
            if (n) o[0] = static_cast<uint8_t>((sb + n / 2) / n), o[1] = static_cast<uint8_t>((sg + n / 2) / n), o[2] = static_cast<uint8_t>((sr + n / 2) / n);
        }
    }
    return dst;
}

// Standard base64 (RFC 4648, with padding).
inline std::string base64(const uint8_t* p, size_t n) {
    static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string s;
    s.reserve((n + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < n; i += 3) {
        const uint32_t v = (p[i] << 16) | (p[i + 1] << 8) | p[i + 2];
        s += k[v >> 18], s += k[(v >> 12) & 63], s += k[(v >> 6) & 63], s += k[v & 63];
    }
    if (i + 1 == n) {
        const uint32_t v = p[i] << 16;
        s += k[v >> 18], s += k[(v >> 12) & 63], s += "==";
    } else if (i + 2 == n) {
        const uint32_t v = (p[i] << 16) | (p[i + 1] << 8);
        s += k[v >> 18], s += k[(v >> 12) & 63], s += k[(v >> 6) & 63], s += '=';
    }
    return s;
}

bool jpeg(const std::vector<uint8_t>& bgr, uint32_t w, uint32_t h, float quality, std::vector<uint8_t>& out, std::string& why);

// How long a request may wait for a Present that takes it, and for its picture, before it is answered with an error.
constexpr uint64_t kWaitMs = 5000;

}  // namespace shot
