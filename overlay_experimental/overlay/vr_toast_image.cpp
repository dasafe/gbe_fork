#ifdef EMU_OVERLAY

#include "overlay/vr_toast_image.h"
#include <algorithm>
#include "utfcpp/utf8.h"
#include <cmath>
#include <cstdio>
#include <cstring>

// Private stb_image_write instance (STATIC: each TU gets its own copy,
// same pattern as local_storage.cpp / steam_overlay.cpp stb usage).
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

// ---------------------------------------------------------------------------
// Embedded 5x7 bitmap font, column-major: 5 bytes per glyph, bit0 = top row.
// Covers A-Z, 0-9 and common punctuation. Lowercase maps to uppercase.
// Glyphs are hand-drawn simple sans, sized for wrist readability.
// ---------------------------------------------------------------------------

namespace {

struct Glyph { char ch; uint8_t col[5]; };

constexpr Glyph kGlyphs[] = {
    {' ', {0x00,0x00,0x00,0x00,0x00}},
    {'!', {0x00,0x00,0x5F,0x00,0x00}},
    {'"', {0x00,0x07,0x00,0x07,0x00}},
    {'#', {0x14,0x7F,0x14,0x7F,0x14}},
    {'$', {0x24,0x2A,0x7F,0x2A,0x12}},
    {'%', {0x23,0x13,0x08,0x64,0x62}},
    {'&', {0x36,0x49,0x55,0x22,0x50}},
    {'\'', {0x00,0x05,0x03,0x00,0x00}},
    {'(', {0x00,0x1C,0x22,0x41,0x00}},
    {')', {0x00,0x41,0x22,0x1C,0x00}},
    {'*', {0x14,0x08,0x3E,0x08,0x14}},
    {'+', {0x08,0x08,0x3E,0x08,0x08}},
    {',', {0x00,0x50,0x30,0x00,0x00}},
    {'-', {0x08,0x08,0x08,0x08,0x08}},
    {'.', {0x00,0x60,0x60,0x00,0x00}},
    {'/', {0x20,0x10,0x08,0x04,0x02}},
    {'0', {0x3E,0x51,0x49,0x45,0x3E}},
    {'1', {0x00,0x42,0x7F,0x40,0x00}},
    {'2', {0x42,0x61,0x51,0x49,0x46}},
    {'3', {0x21,0x41,0x45,0x4B,0x31}},
    {'4', {0x18,0x14,0x12,0x7F,0x10}},
    {'5', {0x27,0x45,0x45,0x45,0x39}},
    {'6', {0x3C,0x4A,0x49,0x49,0x30}},
    {'7', {0x01,0x71,0x09,0x05,0x03}},
    {'8', {0x36,0x49,0x49,0x49,0x36}},
    {'9', {0x06,0x49,0x49,0x29,0x1E}},
    {':', {0x00,0x36,0x36,0x00,0x00}},
    {';', {0x00,0x56,0x36,0x00,0x00}},
    {'<', {0x08,0x14,0x22,0x41,0x00}},
    {'=', {0x14,0x14,0x14,0x14,0x14}},
    {'>', {0x00,0x41,0x22,0x14,0x08}},
    {'?', {0x02,0x01,0x51,0x09,0x06}},
    {'@', {0x32,0x49,0x79,0x41,0x3E}},
    {'A', {0x7E,0x11,0x11,0x11,0x7E}},
    {'B', {0x7F,0x49,0x49,0x49,0x36}},
    {'C', {0x3E,0x41,0x41,0x41,0x22}},
    {'D', {0x7F,0x41,0x41,0x22,0x1C}},
    {'E', {0x7F,0x49,0x49,0x49,0x41}},
    {'F', {0x7F,0x48,0x48,0x48,0x40}},
    {'G', {0x3E,0x41,0x49,0x49,0x7A}},
    {'H', {0x7F,0x08,0x08,0x08,0x7F}},
    {'I', {0x00,0x41,0x7F,0x41,0x00}},
    {'J', {0x20,0x40,0x41,0x3F,0x01}},
    {'K', {0x7F,0x08,0x14,0x22,0x41}},
    {'L', {0x7F,0x40,0x40,0x40,0x40}},
    {'M', {0x7F,0x02,0x0C,0x02,0x7F}},
    {'N', {0x7F,0x04,0x08,0x10,0x7F}},
    {'O', {0x3E,0x41,0x41,0x41,0x3E}},
    {'P', {0x7F,0x09,0x09,0x09,0x06}},
    {'Q', {0x3E,0x41,0x51,0x21,0x5E}},
    {'R', {0x7F,0x09,0x19,0x29,0x46}},
    {'S', {0x46,0x49,0x49,0x49,0x31}},
    {'T', {0x01,0x01,0x7F,0x01,0x01}},
    {'U', {0x7F,0x40,0x40,0x40,0x7F}},
    {'V', {0x1F,0x20,0x40,0x20,0x1F}},
    {'W', {0x3F,0x40,0x38,0x40,0x3F}},
    {'X', {0x63,0x14,0x08,0x14,0x63}},
    {'Y', {0x07,0x08,0x70,0x08,0x07}},
    {'Z', {0x61,0x51,0x49,0x45,0x43}},
    {'[', {0x00,0x7F,0x41,0x41,0x00}},
    {']', {0x00,0x41,0x41,0x7F,0x00}},
    {'_', {0x40,0x40,0x40,0x40,0x40}},
};

const uint8_t *find_glyph(char c)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    for (const auto &g : kGlyphs) {
        if (g.ch == c) return g.col;
    }
    return nullptr; // unknown -> skip (blank)
}

struct Canvas {
    std::vector<uint8_t> px; // RGBA
    uint32_t w, h;
    Canvas(uint32_t w_, uint32_t h_) : w(w_), h(h_) { px.assign((size_t)w * h * 4, 0); }

    void fill(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        for (size_t i = 0; i < px.size(); i += 4) {
            px[i] = r; px[i+1] = g; px[i+2] = b; px[i+3] = a;
        }
    }
    void rect(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        if (x0 >= w || y0 >= h) return;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        for (uint32_t y = y0; y < y1; ++y)
            for (uint32_t x = x0; x < x1; ++x) {
                size_t i = ((size_t)y * w + x) * 4;
                px[i] = r; px[i+1] = g; px[i+2] = b; px[i+3] = a;
            }
    }
    void blend_px(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b) {
        if (x >= w || y >= h) return;
        size_t i = ((size_t)y * w + x) * 4;
        px[i] = r; px[i+1] = g; px[i+2] = b; px[i+3] = 255;
    }
    void over(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, int alpha) {
        if (x >= w || y >= h || !alpha) return;
        auto *dst = px.data() + (size_t(y)*w+x)*4;
        const int base = dst[3] * (255-alpha) / 255, total = base + alpha;
        dst[0] = uint8_t((r * alpha + dst[0]*base) / total);
        dst[1] = uint8_t((g * alpha + dst[1]*base) / total);
        dst[2] = uint8_t((b * alpha + dst[2]*base) / total);
        dst[3] = uint8_t(total);
    }
    void rect_outline(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1,
                      uint32_t t, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        if (t == 0) return;
        rect(x0, y0, x1, y0 + t, r, g, b, a);                       // top
        rect(x0, y1 > t ? y1 - t : 0, x1, y1, r, g, b, a);          // bottom
        rect(x0, y0, x0 + t, y1, r, g, b, a);                       // left
        rect(x1 > t ? x1 - t : 0, y0, x1, y1, r, g, b, a);          // right
    }
    // Vertical flip in place (row swap).
    void flip_y() {
        std::vector<uint8_t> row((size_t)w * 4);
        for (uint32_t y = 0; y < h / 2; ++y) {
            uint8_t *a = &px[(size_t)y * w * 4];
            uint8_t *b = &px[(size_t)(h - 1 - y) * w * 4];
            memcpy(row.data(), a, row.size());
            memcpy(a, b, row.size());
            memcpy(b, row.data(), row.size());
        }
    }
    // Nearest-neighbor RGBA blit with alpha-over.
    void blit_rgba(uint32_t dx, uint32_t dy, uint32_t dw, uint32_t dh,
                   const uint8_t *src, uint32_t sw, uint32_t sh) {
        if (!src || !sw || !sh || !dw || !dh) return;
        for (uint32_t y = 0; y < dh; ++y) {
            uint32_t sy = y * sh / dh;
            uint32_t yy = dy + y;
            if (yy >= h) break;
            for (uint32_t x = 0; x < dw; ++x) {
                uint32_t sx = x * sw / dw;
                uint32_t xx = dx + x;
                if (xx >= w) break;
                size_t si = ((size_t)sy * sw + sx) * 4;
                uint8_t sr = src[si], sg = src[si+1], sb = src[si+2], sa = src[si+3];
                if (sa == 0) continue;
                size_t di = ((size_t)yy * w + xx) * 4;
                if (sa == 255) {
                    px[di] = sr; px[di+1] = sg; px[di+2] = sb; px[di+3] = 255;
                } else {
                    float a = sa / 255.0f;
                    px[di]   = (uint8_t)(sr * a + px[di] * (1 - a));
                    px[di+1] = (uint8_t)(sg * a + px[di+1] * (1 - a));
                    px[di+2] = (uint8_t)(sb * a + px[di+2] * (1 - a));
                    px[di+3] = 255;
                }
            }
        }
    }
    // scale=1 -> 5x7 px per char, advance 6*scale.
    uint32_t draw_char(char c, uint32_t x, uint32_t y, uint32_t scale, uint8_t r, uint8_t g, uint8_t b) {
        const uint8_t *gl = find_glyph(c);
        if (!gl) return x + 6 * scale;
        for (uint32_t cx = 0; cx < 5; ++cx)
            for (uint32_t cy = 0; cy < 7; ++cy)
                if (gl[cx] & (1u << cy))
                    for (uint32_t sy = 0; sy < scale; ++sy)
                        for (uint32_t sx = 0; sx < scale; ++sx)
                            blend_px(x + cx * scale + sx, y + cy * scale + sy, r, g, b);
        return x + 6 * scale;
    }
};

// Font masks are baked once at VR_FONT_EM. Keep subpixel coverage when
// resampling the same masks for both the wrist and the dashboard.
struct Text {
    const VRFont *font;
    int px;

    const VRGlyph *glyph(char32_t c) const {
        if (!font) return nullptr;
        const auto it = font->find(c);
        return it == font->end() ? nullptr : &it->second;
    }
    int scaled(int n) const { return int(std::lround(float(n * px) / VR_FONT_EM)); }
    int advance(char32_t c) const {
        const auto *g = glyph(c);
        return g ? std::max(1, scaled(g->advance)) : 6 * std::max(1, px / 8);
    }
    int spacing() const { return px + (px + 7) / 8; }

    std::vector<std::u32string> wrap(const std::string &text, int width, size_t limit) const {
        auto chars = utf8::utf8to32(utf8::replace_invalid(text));
        chars.erase(std::remove(chars.begin(), chars.end(), U'\r'), chars.end());
        std::vector<std::u32string> lines;
        for (size_t i = 0; i < chars.size() && lines.size() < limit;) {
            size_t end = i, space = i;
            int w = 0;
            while (end < chars.size() && chars[end] != U'\n') {
                w += advance(chars[end]);
                if (w > width && end > i) break;
                if (chars[end] == U' ') space = end;
                ++end;
            }
            if (space > i && end < chars.size() && chars[end] != U'\n' && chars[end] != U' ')
                end = space;
            lines.emplace_back(chars.substr(i, end - i));
            i = end;
            if (i < chars.size() && chars[i] == U'\n') ++i;
            while (i < chars.size() && chars[i] == U' ') ++i;
            if (i < chars.size() && lines.size() == limit) ellipsis(lines.back(), width);
        }
        return lines;
    }
    void ellipsis(std::u32string &line, int width) const {
        int w = 3 * advance('.');
        for (auto c : line) w += advance(c);
        while (!line.empty() && w > width) {
            w -= advance(line.back());
            line.pop_back();
        }
        line += U"...";
    }
    void line(Canvas &cv, const std::u32string &s, int x, int y, uint32_t color, bool shadow = false) const {
        const auto r = uint8_t(color >> 16), g = uint8_t(color >> 8), b = uint8_t(color);
        for (const auto c : s) {
            auto *gl = glyph(c);
            if (!gl) {
                cv.draw_char(c < 128 ? char(c) : '?', x, y, std::max(1, px / 8), r, g, b);
            } else if (gl->width && gl->height) {
                const int left = x + scaled(gl->left), top = y + scaled(gl->top);
                const int w = scaled(gl->width), h = scaled(gl->height);
                for (int j = 0; j < h; ++j) {
                    const int sy = ((2*j+1) * gl->height * 128 / h) - 128;
                    const int row = std::max(0, sy) / 256, fy = std::max(0, sy) % 256;
                    const auto *a = gl->alpha.data() + row * gl->width;
                    const auto *d = row+1 < gl->height ? a + gl->width : a;
                    for (int i = 0; i < w; ++i) {
                        const int sx = std::max(0, ((2*i+1) * gl->width * 128 / w) - 128);
                        const int u = sx / 256, v = std::min(u+1, gl->width-1), fx = sx % 256;
                        const int coverage = (((256-fx)*a[u] + fx*a[v]) * (256-fy) +
                                              ((256-fx)*d[u] + fx*d[v]) * fy + 32768) >> 16;
                        if (!coverage) continue;
                        if (shadow) cv.over(left+i+2, top+j+3, 0, 0, 0, coverage / 2);
                        cv.over(left+i, top+j, r, g, b, coverage);
                    }
                }
            }
            x += advance(c);
        }
    }
};

} // namespace

using achievement_effect::Rarity;
static constexpr int glow_inset = 27, frame_width = 8, margin = 48, icon_box = 288;

bool ComposeVRToastImage(const VRToastImageRequest &req, VRToastImage &out, const VRFont *font, const VRFont *description_font)
{
    if (req.title.empty() && req.description.empty()) return false;
    constexpr int W = VRToastImage::WIDTH;
    const bool icon = req.icon_size && req.icon_size <= 16384 &&
                      req.icon_rgba.size() == size_t(req.icon_size) * req.icon_size * 4;
    const int text_x = icon ? margin + icon_box + 40 : margin;
    const int text_w = W - text_x - margin;
    const bool progress = req.for_progress && req.max_progress;
    const int gap = req.title.empty() || req.description.empty() ? 0 : 10;
    Text heading{font, int(84 * std::clamp(req.title_scale, .75f, 1.5f))};
    Text body{description_font ? description_font : font, int(72 * std::clamp(req.description_scale, .75f, 1.5f))};
    const int decoration = 2 * margin + gap + (progress ? 44 : 0);
    const int available = VRToastImage::MAX_HEIGHT - decoration;
    const auto titles = heading.wrap(req.title, text_w, req.description.empty() ? available / heading.spacing() : 3);
    const int title_h = int(titles.size()) * heading.spacing();
    const auto lines = body.wrap(req.description, text_w, (available - title_h) / body.spacing());
    const int used = decoration + title_h + int(lines.size()) * body.spacing();
    out.height = std::max(VRToastImage::HEIGHT, uint32_t(used));
    const auto H = out.height;
    Canvas cv(W, H);
    // Draw nested rounded rectangles from the outside in. Four translucent
    // rings surround the accent frame, as on the desktop.
    auto channel = [](float c) { return uint8_t(std::clamp(c, 0.0f, 1.0f) * 255 + 0.5f); };
    const auto *bg = req.background;
    const auto alpha = channel(bg[3]);
    out.tier = req.for_progress ? Rarity::common : req.tier;
    out.flipped = req.flip_y;
    out.has_icon = icon;
    out.background = {channel(bg[0]), channel(bg[1]), channel(bg[2]), alpha};
    const uint32_t inset = out.tier == Rarity::common ? 0 : glow_inset;
    const float radius = std::clamp(req.rounding, 0.0f, 32.0f) * 4.5f;
    auto layer = [&](uint32_t gap, float round, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        for (uint32_t y = gap; y < H - gap; ++y) {
            const float dy = std::max(0.0f, round - (std::min(y, H - 1 - y) - gap + 0.5f));
            const auto left = gap + uint32_t(round - std::sqrt(round * round - dy * dy) + 0.5f);
            cv.rect(left, y, W - left, y + 1, r, g, b, a);
        }
    };
    if (out.tier == Rarity::legendary) {
        for (int ring = 4; ring > 0; --ring)
            layer(inset - ring * 6, radius + ring * 6, 222, 54, 91, (5 - ring) * 45 * alpha / 255);
        layer(inset, radius, 255, 100, 124, 235 * alpha / 255);
    } else if (out.tier == Rarity::epic) {
        for (int ring = 4; ring > 0; --ring)
            layer(inset - ring * 6, radius + ring * 6, 218, 165, 32, (5 - ring) * 45 * alpha / 255);
        layer(inset, radius, 255, 215, 90, 220 * alpha / 255);
    } else {
        layer(inset, radius, 255, 255, 255, 209 * alpha / 255);
    }
    layer(inset + frame_width, std::max(0.0f, radius - frame_width), out.background[0], out.background[1], out.background[2], alpha);

    if (icon)
        cv.blit_rgba(margin, (H - icon_box) / 2, icon_box, icon_box,
                     reinterpret_cast<const uint8_t *>(req.icon_rgba.data()), req.icon_size, req.icon_size);
    int y = margin + (int(H) - used) / 2;
    for (const auto &line : titles) {
        heading.line(cv, line, text_x, y, 0xffffff, true);
        y += heading.spacing();
    }
    y += gap;
    for (const auto &line : lines) {
        body.line(cv, line, text_x, y, 0xf1f4f9, true);
        y += body.spacing();
    }

    if (progress) {
        uint32_t bx0 = text_x, bx1 = W - 64;
        uint32_t by0 = H - margin - 28, by1 = H - margin;
        cv.rect(bx0, by0, bx1, by1, 20, 22, 30, 255);
        const float f = std::min(1.0f, float(req.progress) / req.max_progress);
        uint32_t fill = bx0 + (uint32_t)((bx1 - bx0) * f);
        if (fill > bx0) cv.rect(bx0, by0, fill, by1, 70, 140, 220, 255);
    }

    // Escape hatch for runtimes whose file loader flips images vertically.
    if (req.flip_y) cv.flip_y();

    out.rgba = std::move(cv.px);
    return true;
}

namespace {
constexpr int pearl_radius = int(VRToastImage::WIDTH * achievement_effect::Sweep::radius);
using Pixel = std::array<uint8_t, 4>;

// Tabulate once: each scanline uses the same colours with a different offset.
template<size_t N>
auto gradient(const std::array<achievement_effect::Stop, N> &stops)
{
    std::array<Pixel, 2 * pearl_radius + 1> result{};
    size_t i = 1;
    for (int x = -pearl_radius; x <= pearl_radius; ++x) {
        const float u = float(x) / pearl_radius;
        while (stops[i].x < u) ++i;
        const auto &a = stops[i-1], &b = stops[i];
        const float t = (u - a.x) / (b.x - a.x);
        auto mix = [t](int l, int r) { return uint8_t(l + t * (r - l) + .5f); };
        result[x + pearl_radius] = {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.alpha, b.alpha)};
    }
    return result;
}
}

void ComposeVRLegendaryFrame(const VRToastImage &original, VRToastImage &out, achievement_effect::Sweep sweep)
{
    out = original;
    if (sweep.strength <= 0 || original.tier != Rarity::legendary) return;
    static const auto band = gradient(achievement_effect::pearl);
    static const auto edge = gradient(achievement_effect::reflection);
    constexpr int width = VRToastImage::WIDTH;
    const int height = int(original.height);
    const int strength = int(original.background[3] * sweep.strength);
    const int glow = int(180 + 65 * sweep.pulse);
    const int icon_top = (height - icon_box) / 2;

    for (int y = 0; y < height; ++y) {
        auto *row = out.rgba.data() + (original.flipped ? height - 1 - y : y) * width * 4;
        const int center = int(sweep.at((y + .5f) / height) * width);
        const int top = (std::min)(y, height - 1 - y);
        const bool icon_row = original.has_icon && y >= icon_top && y < icon_top + icon_box;
        const int left = (std::max)(0, center - pearl_radius);
        const int right = (std::min)(width, center + pearl_radius + 1);
        // Only the perimeter needs an alpha pulse outside the moving band.
        const int rim = top < glow_inset ? width : glow_inset;
        auto brighten = [glow](uint8_t *p) {
            if (p[0] == 222 && p[1] == 54 && p[2] == 91)
                p[3] = uint8_t(p[3] * glow / 180);
        };
        for (int x = 0; x < rim; ++x) brighten(row + 4*x);
        if (rim < width)
            for (int x = width-rim; x < width; ++x) brighten(row + 4*x);

        for (int x = left; x < right; ++x) {
            auto *p = row + 4*x;
            const bool frame = top >= glow_inset && top < glow_inset + frame_width &&
                               p[0] == 255 && p[1] == 100 && p[2] == 124;
            const bool icon = icon_row && x >= margin && x < margin + icon_box;
            // Do not tint any part of the text, including antialiasing and shadows.
            if (!frame && !icon && std::memcmp(p, original.background.data(), 4)) continue;
            const auto &color = (frame ? edge : band)[x - center + pearl_radius];
            const int a = color[3] * strength / 255;
            for (int c = 0; c < 3; ++c) p[c] = uint8_t((p[c] * (255-a) + color[c] * a) / 255);
        }
    }
}

namespace {
using Widget = VRDashWidget;
struct Panel {
    Canvas cv{VRDashboardImage::WIDTH, VRDashboardImage::HEIGHT};
    const VRFont *font;
    std::vector<VRDashHitRect> *hits;

    void label(const std::string &text, int x, int y, int width, int px = 30,
               uint32_t color = 0xf0f4fc, const VRFont *custom = nullptr) {
        Text type{custom ? custom : font, px};
        auto lines = type.wrap(text, width, 1);
        if (!lines.empty()) type.line(cv, lines.front(), x, y, color);
    }
    void hit(Widget id, int x, int y, int w, int h, size_t index = 0) {
        if (hits) hits->push_back({id, uint32_t(x), uint32_t(y), uint32_t(x+w), uint32_t(y+h), index});
    }
    void button(Widget id, const std::string &text, int x, int y, int w, bool active = false) {
        cv.rect(x,y,x+w,y+62, active ? 53 : 42,active ? 92 : 54,active ? 133 : 76,255);
        if (active) cv.rect(x,y+58,x+w,y+62,99,192,255,255);
        label(text,x+14,y+15,w-28,28);
        hit(id,x,y,w,62);
    }
    Panel(const VRFont *f, std::vector<VRDashHitRect> *h, const VRLabels &t, Widget active) : font(f), hits(h) {
        if (hits) hits->clear();
        cv.fill(19,25,38,255);
        button(Widget::tab_achievements,t.achievements,36,32,300,active==Widget::tab_achievements);
        button(Widget::tab_setup,t.settings,362,32,300,active==Widget::tab_setup);
        button(Widget::tab_history,t.history,688,32,300,active==Widget::tab_history);
    }
    void slider(Widget id, int y, const std::string &label_text, float value, float lo, float hi, const char *format) {
        label(label_text,44,y+7,280,26);
        cv.rect(332,y+17,814,y+25,68,81,104,255);
        const int at = 332 + int(482 * std::clamp((value-lo)/(hi-lo),0.f,1.f));
        cv.rect(332,y+17,at,y+25,78,158,225,255);
        cv.rect(at-8,y+5,at+8,y+37,164,215,255,255);
        hit(id,332,y,482,43);
        char buf[64]{};
        std::snprintf(buf,sizeof(buf),format,double(value));
        label(buf,836,y+7,154,25,0xaccfee);
    }
    void check(Widget id, const std::string &name, int x, int y, bool on) {
        cv.rect_outline(x,y+7,x+30,y+37,2,130,152,181,255);
        if (on) cv.rect(x+6,y+13,x+24,y+31,94,189,255,255);
        label(name,x+44,y+7,402,26);
        hit(id,x,y,452,46);
    }
    void progress(const VRDashboardEntry &e, int x, int y, int width) {
        if (!e.max_progress) return;
        cv.rect(x,y,x+width,y+9,66,79,98,255);
        const auto n = e.achieved ? e.max_progress : std::min(e.max_progress,e.progress);
        cv.rect(x,y,x+uint64_t(width)*n/e.max_progress,y+9,88,174,238,255);
    }
    void icon(const VRDashboardEntry &e, int x, int y, int side) {
        cv.rect(x,y,x+side,y+side,30,39,55,255);
        if (e.icon_size && e.icon_rgba.size() == size_t(e.icon_size)*e.icon_size*4)
            cv.blit_rgba(x,y,side,side,reinterpret_cast<const uint8_t *>(e.icon_rgba.data()),e.icon_size,e.icon_size);
        else
            label(e.hidden ? "?" : (e.achieved ? "+" : "-"),x+side/3,y+side/4,side/2,side/2,0xaec4da);
        if (e.tier == Rarity::legendary) cv.rect_outline(x,y,x+side,y+side,4,255,100,124,255);
        else if (e.tier == Rarity::epic) cv.rect_outline(x,y,x+side,y+side,4,255,205,83,255);
    }
    void sample(const VRDashView &view) {
        const auto &image = *view.panel_sample;
        const auto height = image.height * 944 / image.WIDTH;
        cv.blit_rgba(40, 480-height/2, 944, height, image.rgba.data(), image.WIDTH, image.height);
        button(Widget::back,view.labels.close,36,922,300);
    }
    void finish(VRDashboardImage &out, bool flip) {
        if (flip) cv.flip_y();
        out.rgba = std::move(cv.px);
    }
};
}

bool ComposeVRDashboardSetupImage(const VROverlayConfig &setup, const std::string &header,
                                  VRDashboardImage &out, std::vector<VRDashHitRect> &hits,
                                  bool flip_y, const VRFont *font, const VRDashView &view)
{
    const auto &t = view.labels;
    Panel ui(font,&hits,t,Widget::tab_setup);
    if (view.panel_sample) {
        ui.sample(view);
        ui.finish(out,flip_y);
        return true;
    }
    const std::string anchors[] = {t.left,t.right,t.head,t.chest,t.panel};
    const std::string samples[] = {t.normal,t.epic,t.legendary,t.progress,t.long_text,t.real};
    static_assert(sizeof(samples)/sizeof(samples[0]) == size_t(VRSample::count));
    ui.button(Widget::anchor_cycle, anchors[size_t(setup.anchor)] + "  >", 36,116,456);
    ui.button(Widget::sample, samples[size_t(view.sample)] + "  >", 516,116,472);
    ui.slider(Widget::slider_size,190,t.width,setup.width_m,.08f,.30f,"%.2f m");
    ui.slider(Widget::slider_ox,236,"X",setup.offset_x,-.5f,.5f,"%+.2f m");
    ui.slider(Widget::slider_oy,282,"Y",setup.offset_y,-.5f,.5f,"%+.2f m");
    ui.slider(Widget::slider_oz,328,"Z",setup.offset_z,-.5f,.5f,"%+.2f m");
    ui.slider(Widget::slider_title,374,t.title,setup.title_scale,.75f,1.5f,"%.2fx");
    ui.slider(Widget::slider_description,420,t.description,setup.description_scale,.75f,1.5f,"%.2fx");
    ui.slider(Widget::slider_smoothing,466,t.smoothing,setup.smoothing_ms,0,150,"%.0f ms");
    ui.slider(Widget::slider_duration,512,t.duration,setup.duration_sec,-1,15,setup.duration_sec<=0 ? "Auto" : "%.1f s");
    if (!setup.face_user) ui.slider(Widget::slider_tilt,558,t.tilt,setup.tilt_deg,0,90,"%.0f");
    ui.check(Widget::check_face_user,t.face,44,612,setup.face_user);
    ui.check(Widget::check_angular,t.angular,522,612,setup.angular_size);
    ui.check(Widget::check_fallback,t.fallback,44,665,setup.fallback_to_head);
    ui.check(Widget::check_flip,t.flip,522,665,setup.flip_image_y);
    ui.check(Widget::check_suppress,t.suppress,44,718,setup.suppress_desktop_achievements);
    ui.button(Widget::test_toast,t.test,36,796,290,true);
    ui.button(Widget::save,t.save,344,796,270);
    ui.label(header,44,900,930,32,0xb9dbff);
    ui.finish(out,flip_y);
    return true;
}

bool ComposeVRDashboardImage(const std::vector<VRDashboardEntry> &entries, const std::string &header,
                             VRDashboardImage &out, bool flip_y, std::vector<VRDashHitRect> *hits,
                             size_t page, const VRFont *font, const VRDashView &view)
{
    const auto &t = view.labels;
    Panel ui(font,hits,t,view.history ? Widget::tab_history : Widget::tab_achievements);
    if (view.panel_sample) {
        ui.sample(view);
    } else if (view.selected < entries.size()) {
        const auto &e = entries[view.selected];
        ui.icon(e,40,130,158);
        ui.label(e.achieved ? t.unlocked : t.locked,224,142,450,34,e.achieved ? 0x9fe5bb : 0xb9c7d7);
        ui.label((e.tier == Rarity::legendary ? t.legendary+"  " : e.tier == Rarity::epic ? t.epic+"  " : "")+e.detail,690,142,300,30,
                 e.tier == Rarity::legendary ? 0xff647c : e.tier == Rarity::epic ? 0xffd76c : 0xc3d2e7);
        ui.label(e.date,224,199,745,29,0xb9c7d7);
        if (e.max_progress) {
            ui.progress(e,224,269,520);
            ui.label(std::to_string(e.achieved ? e.max_progress : e.progress)+"/"+std::to_string(e.max_progress),
                     765,257,220,24);
        }
        // Paginate the complete title and body, including manual line breaks.
        Text title{font,42}, body{view.body ? view.body : font,36};
        auto titles = title.wrap(e.title,926,SIZE_MAX);
        auto lines = body.wrap(e.description,926,SIZE_MAX);
        constexpr size_t rows = 11;
        const auto pages = std::max<size_t>(1,(titles.size()+lines.size()+rows-1)/rows);
        const auto part = std::min(view.detail_page,pages-1);
        for (size_t n=0; n<rows; ++n) {
            const size_t i = part*rows+n;
            const int y = 320+int(n)*51;
            if (i<titles.size()) title.line(ui.cv,titles[i],48,y,0xffffff);
            else if (i-titles.size()<lines.size()) body.line(ui.cv,lines[i-titles.size()],48,y,0xc3d2e7);
        }
        ui.button(Widget::back,t.close,36,922,238);
        if (part) ui.button(Widget::previous_detail,"<",302,922,88);
        if (pages>1) ui.label(std::to_string(part+1)+" / "+std::to_string(pages),416,940,140,26);
        if (part+1<pages) ui.button(Widget::next_detail,">",564,922,88);
        if (!e.hidden) ui.button(Widget::test_toast,t.test,680,922,308,true);
    } else if (entries.empty()) {
        ui.label(view.history ? t.empty : t.achievements+"  (0)",48,146,928,36);
    } else {
        const size_t pages = (entries.size()-1)/VR_PAGE_SIZE+1;
        page = std::min(page,pages-1);
        const auto first = page*VR_PAGE_SIZE;
        ui.label(view.history ? t.history : header,42,120,940,32,0xa9d7ff);
        for (size_t i=first; i<std::min(entries.size(),first+VR_PAGE_SIZE); ++i) {
            const auto &e = entries[i];
            const int y = 174+int(i-first)*121;
            ui.cv.rect(36,y,988,y+112,32,42,60,255);
            ui.icon(e,48,y+10,92);
            ui.label(e.title,162,y+12,654,32,e.achieved ? 0xffffff : 0xb7c5d9);
            ui.label(e.detail,830,y+14,145,27,e.tier == Rarity::legendary ? 0xff647c : e.tier == Rarity::epic ? 0xffd76c : 0xb4cbe6);
            ui.label(e.description,162,y+55,806,26,0xb0c3d9,view.body);
            ui.progress(e,162,y+94,800);
            ui.hit(Widget::entry,36,y,952,112,i);
        }
        if (pages>1) {
            ui.label(std::to_string(page+1)+" / "+std::to_string(pages),450,940,170);
            if (page) ui.button(Widget::previous_page,"<",36,922,190);
            if (page+1<pages) ui.button(Widget::next_page,">",798,922,190);
        }
    }
    ui.finish(out,flip_y);
    return true;
}

static bool encode_png_mem(const uint8_t *rgba, uint32_t w, uint32_t h,
                           std::vector<uint8_t> &out_png)
{
    if (!rgba || !w || !h) return false;
    int len = 0;
    unsigned char *mem = stbi_write_png_to_mem(
        rgba, 0, (int)w, (int)h, 4, &len);
    if (!mem || len <= 0) return false;
    out_png.assign(mem, mem + len);
    STBIW_FREE(mem);
    return true;
}

bool EncodeVRToastPNG(const VRToastImage &img, std::vector<uint8_t> &out_png)
{
    if (img.rgba.size() != (size_t)VRToastImage::WIDTH * img.height * 4) return false;
    return encode_png_mem(img.rgba.data(), VRToastImage::WIDTH, img.height, out_png);
}

bool EncodeVRDashboardPNG(const VRDashboardImage &img, std::vector<uint8_t> &out_png)
{
    if (img.rgba.size() != (size_t)VRDashboardImage::WIDTH * VRDashboardImage::HEIGHT * 4) return false;
    return encode_png_mem(img.rgba.data(), VRDashboardImage::WIDTH, VRDashboardImage::HEIGHT, out_png);
}

#endif // EMU_OVERLAY
