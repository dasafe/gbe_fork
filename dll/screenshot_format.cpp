#include "dll/screenshot_format.h"

#ifdef EMU_OVERLAY
#include "dll/screenshot_library.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace ScreenshotFormat {
using Format = InGameOverlay::ScreenshotDataFormat_t;
using Capture = InGameOverlay::ScreenshotCallbackParameter_t;

bool Valid(const Capture &s)
{
    if (!s.Data || !screenshots::valid_size(s.Width, s.Height)) return false;
    unsigned bytes;
    switch (s.Format) {
    case Format::R5G6B5: case Format::B5G6R5: case Format::A1R5G5B5:
    case Format::X1R5G5B5: case Format::B5G5R5A1: bytes = 2; break;
    case Format::R8G8B8: bytes = 3; break;
    case Format::R8G8B8A8: case Format::B8G8R8A8: case Format::B8G8R8X8:
    case Format::A8R8G8B8: case Format::X8R8G8B8: case Format::A2R10G10B10:
    case Format::A2B10G10R10: case Format::R10G10B10A2: bytes = 4; break;
    case Format::R16G16B16A16_FLOAT: case Format::R16G16B16A16_UNORM: bytes = 8; break;
    case Format::R32G32B32A32_FLOAT: bytes = 16; break;
    default: return false;
    }
    return s.PixelSize == bytes && s.Pitch >= s.Width * bytes &&
        uint64_t(s.Pitch) * s.Height <= 512ULL * 1024 * 1024;
}

template<class T>
static T read(const uint8_t *src)
{
    T value;
    std::memcpy(&value, src, sizeof(value));
    return value;
}

static float half(uint16_t h)
{
    const int exponent = (h >> 10) & 31;
    if (exponent == 31) return 0;
    const auto significand = (h & 1023) + (exponent ? 1024 : 0);
    return std::ldexp(float(h & 0x8000 ? -significand : significand), (exponent ? exponent : 1) - 25);
}

static uint8_t srgb(float x)
{
    static const auto lut = [] {
        std::array<uint8_t, 4097> table{};
        for (size_t i = 0; i < table.size(); ++i) {
            const float v = float(i) / 4096;
            const float s = v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
            table[i] = static_cast<uint8_t>(s * 255 + 0.5f);
        }
        return table;
    }();
    return lut[static_cast<size_t>(std::clamp(x, 0.f, 1.f) * 4096 + 0.5f)];
}

// Linear scRGB (1.0 = 80 nits). Apply one shoulder to all channels to
// preserve hue and roll off highlights before encoding the SDR PNG.
static void tone_map(float r, float g, float b, uint8_t *out)
{
    for (float *p : {&r, &g, &b}) *p = std::isfinite(*p) ? std::max(*p, 0.f) : 0.f;
    float peak = std::max({r, g, b});
    const float scale = peak > 0.75f ? (1.f - 0.0625f / (peak - 0.5f)) / peak : 1.f;
    out[0] = srgb(r * scale);
    out[1] = srgb(g * scale);
    out[2] = srgb(b * scale);
}

// ST 2084 EOTF. A ten-bit back buffer alone does not imply HDR10.
static float pq(unsigned channel)
{
    static const auto lut = [] {
        std::array<float, 1024> table{};
        for (unsigned i = 0; i < table.size(); ++i) {
            const double n = std::pow(i / 1023.0, 32.0 / 2523);
            table[i] = float(125 * std::pow(std::max(n - 3424.0 / 4096, 0.0) /
                (2413.0 / 128 - (2392.0 / 128) * n), 16384.0 / 2610));
        }
        return table;
    }();
    return lut[channel];
}

std::vector<uint8_t> ConvertToRGBA(const Capture *s, int channels, bool hdr10, InGameOverlay::RendererHookType_t renderer)
{
    if (!s || !Valid(*s) || (channels != 3 && channels != 4)) return {};
    // The overlay library exposes the same enum for DXGI and Vulkan
    // packed formats. DXGI names channels from the low bits, Vulkan from
    // the high bits. D3D9 also stores D3DFMT_R8G8B8 in BGR byte order.
    using Hook = InGameOverlay::RendererHookType_t;
    auto format = s->Format;
    if (renderer == Hook::DirectX10 || renderer == Hook::DirectX11 || renderer == Hook::DirectX12) {
        if (format == Format::B5G6R5) format = Format::R5G6B5;
        if (format == Format::B5G5R5A1) format = Format::A1R5G5B5;
    }
    const bool bgr24 = renderer == Hook::DirectX9 && format == Format::R8G8B8;
    std::vector<uint8_t> data(size_t(s->Width) * s->Height * channels, 255);
    auto *dst = data.data();
    for (unsigned y = 0; y < s->Height; ++y) {
        const auto *src = static_cast<const uint8_t *>(s->Data) + size_t(y) * s->Pitch;
        for (unsigned x = 0; x < s->Width; ++x, src += s->PixelSize, dst += channels) {
            switch (format) {
            case Format::R8G8B8: case Format::R8G8B8A8:
                std::memcpy(dst, src, 3);
                if (bgr24) std::swap(dst[0], dst[2]);
                break;
            case Format::B8G8R8A8: case Format::B8G8R8X8: case Format::A8R8G8B8: case Format::X8R8G8B8:
                dst[0] = src[2]; dst[1] = src[1]; dst[2] = src[0];
                break;
            case Format::A2R10G10B10: case Format::A2B10G10R10: case Format::R10G10B10A2: {
                const auto pixel = read<uint32_t>(src);
                auto r = pixel & 1023u, g = (pixel >> 10) & 1023u, b = (pixel >> 20) & 1023u;
                if (format == Format::A2R10G10B10) std::swap(r, b);
                if (hdr10) {
                    const float R = pq(r), G = pq(g), B = pq(b);
                    tone_map(1.6605f*R - 0.5876f*G - 0.0729f*B, -0.1246f*R + 1.1329f*G - 0.0083f*B,
                             -0.0182f*R - 0.1006f*G + 1.1188f*B, dst);
                } else {
                    dst[0] = (r*255+511)/1023; dst[1] = (g*255+511)/1023; dst[2] = (b*255+511)/1023;
                }
                break;
            }
            case Format::R5G6B5: case Format::B5G6R5: case Format::A1R5G5B5:
            case Format::X1R5G5B5: case Format::B5G5R5A1: {
                unsigned v = read<uint16_t>(src);
                const bool six = format == Format::R5G6B5 || format == Format::B5G6R5;
                if (format == Format::B5G5R5A1) v >>= 1;
                dst[0] = ((v >> (six ? 11 : 10)) & 31) * 255 / 31;
                dst[1] = six ? ((v >> 5) & 63) * 255 / 63 : ((v >> 5) & 31) * 255 / 31;
                dst[2] = (v & 31) * 255 / 31;
                if (format == Format::B5G6R5 || format == Format::B5G5R5A1) std::swap(dst[0], dst[2]);
                break;
            }
            case Format::R16G16B16A16_UNORM:
                dst[0] = src[1]; dst[1] = src[3]; dst[2] = src[5];
                break;
            case Format::R16G16B16A16_FLOAT:
                tone_map(half(read<uint16_t>(src)), half(read<uint16_t>(src+2)), half(read<uint16_t>(src+4)), dst);
                break;
            case Format::R32G32B32A32_FLOAT:
                tone_map(read<float>(src), read<float>(src+4), read<float>(src+8), dst);
                break;
            default: return {};
            }
        }
    }
    return data; // screenshots are opaque even if back-buffer alpha was unused
}
} // namespace ScreenshotFormat
#endif
