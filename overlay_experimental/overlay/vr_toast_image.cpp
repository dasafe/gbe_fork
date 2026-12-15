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
    uint32_t text_w(const std::string &s, uint32_t scale) {
        return (uint32_t)s.size() * 6 * scale;
    }
    void draw_text(const std::string &s, uint32_t x, uint32_t y, uint32_t scale, uint8_t r, uint8_t g, uint8_t b) {
        for (char c : s) x = draw_char(c, x, y, scale, r, g, b);
    }
};

// Measure and wrap Unicode code points, never individual UTF-8 bytes.
// The atlas uses a 16px em. Keep the small embedded font as a fallback.
bool draw_localized(Canvas *cv, const VRFont *font, const std::string &text,
                    uint32_t x, uint32_t &y, uint32_t max_w, uint32_t scale,
                    size_t max_lines, uint8_t r, uint8_t g, uint8_t b, uint32_t line_units = 9)
{
    const auto chars = utf8::utf8to32(utf8::replace_invalid(text));
    auto glyph = [&](char32_t c) -> const VRGlyph * {
        if (!font) return nullptr;
        auto found = font->find(c);
        return found == font->end() ? nullptr : &found->second;
    };
    auto advance = [&](char32_t c) {
        const auto *gl = glyph(c);
        return gl ? std::max(1u, uint32_t(gl->advance) * scale / 2) : 6 * scale;
    };
    bool complete = true;
    size_t i = 0;
    for (size_t line = 0; i < chars.size() && line < max_lines; ++line) {
        size_t end = i, space = i;
        uint32_t w = 0;
        while (end < chars.size() && chars[end] != '\n') {
            w += advance(chars[end]);
            if (w > max_w) break;
            if (chars[end] == ' ') space = end;
            ++end;
        }
        bool more = end < chars.size() && line + 1 == max_lines;
        if (more) {
            complete = false;
            w = 3 * 6 * scale;
            end = i;
            while (end < chars.size() && chars[end] != '\n' && (w += advance(chars[end])) <= max_w) ++end;
        } else if (space > i && end < chars.size() && chars[end] != '\n' && chars[end] != ' ') {
            end = space;
        }
        if (!cv) i = end; // Measure with exactly the same wrapping as the draw pass.
        uint32_t cx = x;
        for (; i < end; ++i) {
            const char32_t c = chars[i];
            if (auto *gl = glyph(c)) {
                for (int dy = 0; dy < gl->height * int(scale) / 2; ++dy) {
                    for (int dx = 0; dx < gl->width * int(scale) / 2; ++dx) {
                        auto alpha = gl->alpha[(dy * 2 / scale) * gl->width + dx * 2 / scale];
                        if (alpha >= 80)
                            cv->blend_px(cx + gl->left * int(scale) / 2 + dx,
                                        y + gl->top * int(scale) / 2 + dy, r, g, b);
                    }
                }
            } else {
                cv->draw_char(c < 128 ? char(c) : '?', cx, y, scale, r, g, b);
            }
            cx += advance(c);
        }
        if (cv && more) cv->draw_text("...", cx, y, scale, r, g, b);
        if (i < chars.size() && chars[i] == '\n') ++i;
        while (i < chars.size() && chars[i] == ' ') ++i;
        y += line_units * scale;
    }
    return complete;
}

} // namespace

bool ComposeVRToastImage(const VRToastImageRequest &req, VRToastImage &out, const VRFont *font, const VRFont *description_font)
{
    if (req.title.empty() && req.description.empty()) return false;

    Canvas cv(VRToastImage::WIDTH, VRToastImage::HEIGHT);
    const uint32_t W = cv.w, H = cv.h;
    // Draw nested rounded rectangles from the outside in. Four translucent
    // rings surround the gold frame, as on the desktop.
    auto channel = [](float c) { return uint8_t(std::clamp(c, 0.0f, 1.0f) * 255 + 0.5f); };
    const auto *bg = req.background;
    const auto alpha = channel(bg[3]);
    const uint32_t inset = req.rare ? 36 : 0;
    const float radius = std::clamp(req.rounding, 0.0f, 32.0f) * 6;
    auto layer = [&](uint32_t gap, float round, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        for (uint32_t y = gap; y < H - gap; ++y) {
            const float dy = std::max(0.0f, round - (std::min(y, H - 1 - y) - gap + 0.5f));
            const auto left = gap + uint32_t(round - std::sqrt(round * round - dy * dy) + 0.5f);
            cv.rect(left, y, W - left, y + 1, r, g, b, a);
        }
    };
    if (req.rare) {
        for (int ring = 4; ring > 0; --ring)
            layer(inset - ring * 9, radius + ring * 9, 218, 165, 32, (5 - ring) * 45 * alpha / 255);
        layer(inset, radius, 255, 215, 90, 220 * alpha / 255);
    } else {
        layer(inset, radius, 255, 255, 255, 209 * alpha / 255);
    }
    layer(inset + 8, std::max(0.0f, radius - 8), channel(bg[0]), channel(bg[1]), channel(bg[2]), alpha);

    constexpr uint32_t margin = 60, icon_box = 392;
    const bool icon = req.icon_size > 0 && req.icon_size <= 16384 &&
                      req.icon_rgba.size() == size_t(req.icon_size) * req.icon_size * 4;
    if (icon) {
        cv.blit_rgba(margin, (H - icon_box) / 2, icon_box, icon_box,
                     reinterpret_cast<const uint8_t *>(req.icon_rgba.data()), req.icon_size, req.icon_size);
    }

    // Match the desktop's text-only layout if there is no icon. Choose the
    // largest readable pair that fits, reserving a separate progress row.
    const uint32_t text_x = icon ? margin + icon_box + 52 : margin;
    const uint32_t text_max_w = W - text_x - margin;
    const bool progress = req.for_progress && req.max_progress > 0;
    const uint32_t height = H - 2 * margin - (progress ? 56 : 0);
    const uint32_t gap = req.title.empty() || req.description.empty() ? 0 : 8;
    auto layout = [&](Canvas *target, uint32_t &y, uint32_t scale) {
        const auto start = y;
        // At the minimum size, fit two title lines and three description
        // lines above the bar without shrinking the glyphs further.
        const uint32_t line_units = scale == 9 ? 8 : 9;
        const auto title_lines = req.description.empty() ? height / (line_units * (scale + 2)) : 2u;
        bool full = draw_localized(target, font, req.title, text_x, y, text_max_w,
                                   scale + 2, title_lines, 255, 255, 255, line_units);
        y += gap;
        const auto lines = (height - (y - start)) / (line_units * scale);
        return draw_localized(target, description_font ? description_font : font, req.description, text_x, y, text_max_w,
                              scale, lines, 241, 244, 249, line_units) && full;
    };
    uint32_t scale = 12, used;
    for (;;) {
        used = 0;
        if (layout(nullptr, used, scale) || scale == 9) break;
        --scale;
    }
    uint32_t y = margin + (height - used) / 2;
    layout(&cv, y, scale);

    if (progress) {
        uint32_t bx0 = text_x, bx1 = W - 64;
        uint32_t by0 = H - margin - 36, by1 = H - margin;
        cv.rect(bx0, by0, bx1, by1, 20, 22, 30, 255);
        float f = (float)req.progress / (float)req.max_progress;
        if (f < 0) f = 0; if (f > 1) f = 1;
        uint32_t fill = bx0 + (uint32_t)((bx1 - bx0) * f);
        if (fill > bx0) cv.rect(bx0, by0, fill, by1, 70, 140, 220, 255);
    }

    // Escape hatch for runtimes whose file loader flips images vertically.
    if (req.flip_y) cv.flip_y();

    out.rgba = std::move(cv.px);
    return true;
}

// --- Dashboard tab UI (views + software widgets) ---------------------------
// Canvas coordinates: top-left origin, 1024x1024. Hit rects recorded here
// are matched against laser mouse events (GL bottom-left origin) by the
// bridge, which flips Y.

static const char *kDashAnchorNames[] = {
    "Left wrist", "Right wrist", "Head", "Chest", "Dash only"
};

// Tab headers shared by both dashboard views. Records tab hit rects.
static void draw_dash_tabs(Canvas &cv, bool achievements_active, std::vector<VRDashHitRect> *hits)
{
    const uint32_t y = 44, h = 52;
    struct Tab { const char *label; VRDashWidget id; bool active; };
    Tab tabs[] = {
        {"Achievements", VRDashWidget::tab_achievements, achievements_active},
        {"Toast Setup", VRDashWidget::tab_setup, !achievements_active},
    };
    uint32_t x = 48;
    for (const auto &t : tabs) {
        uint32_t tw = cv.text_w(t.label, 3) + 48;
        if (t.active) {
            cv.rect(x, y, x + tw, y + h, 218, 165, 32, 255);
            cv.draw_text(t.label, x + 24, y + 14, 3, 20, 22, 30);
        } else {
            cv.rect_outline(x, y, x + tw, y + h, 3, 120, 124, 140, 255);
            cv.draw_text(t.label, x + 24, y + 14, 3, 170, 170, 180);
        }
        if (hits) hits->push_back(VRDashHitRect{t.id, x, y, x + tw, y + h});
        x += tw + 24;
    }
    cv.rect(48, y + h + 12, cv.w - 48, y + h + 16, 80, 84, 100, 255);
}

struct DashSliderDraw {
    VRDashWidget id;
    const char *label;
    float min_v, max_v, value;
    const char *value_text; // pre-formatted
};

// y = top of the 62px row. Bar + knob + value; hit covers the bar column.
static void draw_dash_slider(Canvas &cv, uint32_t y, const DashSliderDraw &s, std::vector<VRDashHitRect> &hits)
{
    cv.draw_text(s.label, 48, y + 8, 3, 220, 220, 230);
    const uint32_t bx0 = 380, bx1 = 830, by = y + 14, bh = 12;
    cv.rect(bx0, by, bx1, by + bh, 20, 22, 30, 255);
    float f = (s.value - s.min_v) / (s.max_v - s.min_v);
    if (f < 0) f = 0; if (f > 1) f = 1;
    uint32_t kx = bx0 + (uint32_t)((bx1 - bx0) * f);
    if (kx < bx0 + 8) kx = bx0 + 8;
    if (kx > bx1 - 8) kx = bx1 - 8;
    cv.rect(kx - 8, by - 8, kx + 8, by + bh + 8, 218, 165, 32, 255);
    cv.draw_text(s.value_text, 850, y + 8, 3, 255, 255, 255);
    hits.push_back(VRDashHitRect{s.id, bx0, y - 6, bx1, y + 50});
}

static void draw_dash_check(Canvas &cv, uint32_t y, const char *label, bool on, VRDashWidget id, std::vector<VRDashHitRect> &hits)
{
    cv.rect_outline(48, y + 6, 48 + 26, y + 32, 3, 150, 150, 160, 255);
    if (on) cv.rect(48 + 5, y + 11, 48 + 21, y + 27, 218, 165, 32, 255);
    cv.draw_text(label, 92, y + 8, 3, 220, 220, 230);
    uint32_t xe = 92 + cv.text_w(label, 3) + 20;
    hits.push_back(VRDashHitRect{id, 48, y, xe, y + 44});
}

static void draw_dash_button(Canvas &cv, uint32_t x, uint32_t y, const char *label, VRDashWidget id, std::vector<VRDashHitRect> &hits)
{
    uint32_t tw = cv.text_w(label, 3) + 56, h = 52;
    cv.rect(x, y, x + tw, y + h, 48, 52, 66, 255);
    cv.rect_outline(x, y, x + tw, y + h, 3, 218, 165, 32, 255);
    cv.draw_text(label, x + 28, y + 14, 3, 255, 255, 255);
    hits.push_back(VRDashHitRect{id, x, y, x + tw, y + h});
}

bool ComposeVRDashboardSetupImage(const VROverlayConfig &setup,
                                  const std::string &header,
                                  VRDashboardImage &out,
                                  std::vector<VRDashHitRect> &hits,
                                  bool flip_y)
{
    Canvas cv(VRDashboardImage::WIDTH, VRDashboardImage::HEIGHT);
    cv.fill(31, 36, 51, 255);
    cv.rect_outline(2, 2, cv.w - 2, cv.h - 2, 4, 255, 255, 255, 120);

    draw_dash_tabs(cv, false, &hits);

    uint32_t y = 148;
    cv.draw_text(header.empty() ? "Toast Setup" : header, 48, y, 3, 150, 150, 160);
    y += 52;

    // Anchor cycler row.
    {
        cv.draw_text("Anchor", 48, y + 8, 3, 220, 220, 230);
        int a = static_cast<int>(setup.anchor);
        std::string cap = std::string("< ") + kDashAnchorNames[a] + " >";
        draw_dash_button(cv, 380, y, cap.c_str(), VRDashWidget::anchor_cycle, hits);
        y += 62;
    }

    char buf[6][32];
    snprintf(buf[0], sizeof(buf[0]), "%.2f", setup.width_m);
    snprintf(buf[1], sizeof(buf[1]), "%+.2f", setup.offset_x);
    snprintf(buf[2], sizeof(buf[2]), "%+.2f", setup.offset_y);
    snprintf(buf[3], sizeof(buf[3]), "%+.2f", setup.offset_z);
    snprintf(buf[4], sizeof(buf[4]), "%.0f", setup.tilt_deg);
    if (setup.duration_sec <= 0.0f) snprintf(buf[5], sizeof(buf[5]), "auto");
    else snprintf(buf[5], sizeof(buf[5]), "%.1f s", setup.duration_sec);

    DashSliderDraw sliders[] = {
        {VRDashWidget::slider_size, "Size (m)", 0.08f, 0.30f, setup.width_m, buf[0]},
        {VRDashWidget::slider_ox, "Offset X", -0.5f, 0.5f, setup.offset_x, buf[1]},
        {VRDashWidget::slider_oy, "Offset Y", -0.5f, 0.5f, setup.offset_y, buf[2]},
        {VRDashWidget::slider_oz, "Offset Z", -0.5f, 0.5f, setup.offset_z, buf[3]},
        {VRDashWidget::slider_tilt, "Tilt", 0.0f, 90.0f, setup.tilt_deg, buf[4]},
        {VRDashWidget::slider_duration, "Duration", -1.0f, 15.0f, setup.duration_sec, buf[5]},
    };
    for (const auto &s : sliders) {
        if (s.id == VRDashWidget::slider_tilt) {
            draw_dash_check(cv, y, "Face headset", setup.face_user, VRDashWidget::check_face_user, hits);
            if (!setup.face_user) {
                auto manual = s;
                manual.label = "";
                draw_dash_slider(cv, y, manual, hits);
            }
        } else
            draw_dash_slider(cv, y, s, hits);
        y += 62;
    }

    draw_dash_check(cv, y, "Suppress desktop toast in VR", setup.suppress_desktop_achievements, VRDashWidget::check_suppress, hits);
    y += 52;
    draw_dash_check(cv, y, "Fall back to head if untracked", setup.fallback_to_head, VRDashWidget::check_fallback, hits);
    y += 52;
    draw_dash_check(cv, y, "Flip image vertically", setup.flip_image_y, VRDashWidget::check_flip, hits);
    y += 62;

    draw_dash_button(cv, 48, y, "Test toast", VRDashWidget::test_toast, hits);
    {
        uint32_t tw = cv.text_w("Test toast", 3) + 56;
        draw_dash_button(cv, 48 + tw + 24, y, "Save", VRDashWidget::save, hits);
    }
    cv.draw_text(setup.anchor == VRToastAnchor::dashboard_only ? "Dashboard only" : "Preview live", 560, y + 14, 3, 150, 150, 160);

    if (flip_y) cv.flip_y();

    out.rgba = std::move(cv.px);
    return true;
}

bool ComposeVRDashboardImage(const std::vector<VRDashboardEntry> &entries,
                             const std::string &header,
                             VRDashboardImage &out,
                             bool flip_y,
                             std::vector<VRDashHitRect> *hits,
                             size_t page, const VRFont *font)
{
    Canvas cv(VRDashboardImage::WIDTH, VRDashboardImage::HEIGHT);
    cv.fill(31, 36, 51, 255);
    cv.rect_outline(2, 2, cv.w - 2, cv.h - 2, 4, 255, 255, 255, 120);

    draw_dash_tabs(cv, true, hits);

    uint32_t y = 148;
    cv.draw_text(header.empty() ? "GSE Achievements" : header, 48, y, 4, 255, 255, 255);
    y += 7 * 4 + 24;
    cv.rect(48, y, cv.w - 48, y + 4, 80, 84, 100, 255);
    y += 28;

    if (entries.empty()) {
        cv.draw_text("No achievements yet.", 48, y, 3, 160, 160, 170);
        cv.draw_text("Unlock one in-game and it", 48, y + 7 * 3 + 10, 3, 160, 160, 170);
        cv.draw_text("will show up here.", 48, y + 2 * (7 * 3 + 10), 3, 160, 160, 170);
        if (flip_y) cv.flip_y();
        out.rgba = std::move(cv.px);
        return true;
    }

    const uint32_t row_h = 7 * 3 + 12;
    const size_t pages = (entries.size() - 1) / VR_PAGE_SIZE + 1;
    page = std::min(page, pages - 1);
    const auto first = page * VR_PAGE_SIZE;
    for (size_t i = first; i < std::min(entries.size(), first + VR_PAGE_SIZE); ++i) {
        const auto &e = entries[i];
        // Marker box: gold filled when unlocked (+bright edge if rare),
        // gray outline when locked.
        if (e.achieved) {
            cv.rect(48, y + 4, 48 + 22, y + 26, 218, 165, 32, 255);
            if (e.rare) cv.rect_outline(48, y + 4, 48 + 22, y + 26, 3, 255, 215, 90, 255);
        } else {
            cv.rect_outline(48, y + 4, 48 + 22, y + 26, 3, 130, 130, 140, 255);
        }
        auto title_y = y;
        const auto available = 870u - std::min(800u, cv.text_w(e.detail, 3));
        const auto shade = e.achieved ? 255 : 150;
        draw_localized(&cv, font, e.title, 88, title_y, available, 3, 1, shade, shade, e.achieved ? 255 : 160);
        if (!e.detail.empty()) {
            uint32_t dw = cv.text_w(e.detail, 3);
            uint8_t dr = e.rare ? 255 : 150, dg = e.rare ? 215 : 150, db = e.rare ? 90 : 160;
            cv.draw_text(e.detail, cv.w - 48 - dw, y, 3, dr, dg, db);
        }
        y += row_h;
    }
    if (pages > 1) {
        cv.draw_text(std::to_string(page + 1) + " / " + std::to_string(pages), 400, 936, 3, 220, 220, 230);
        if (hits && page) draw_dash_button(cv, 48, 920, "Previous", VRDashWidget::previous_page, *hits);
        if (hits && page + 1 < pages) draw_dash_button(cv, 810, 920, "Next", VRDashWidget::next_page, *hits);
    }

    if (flip_y) cv.flip_y();

    out.rgba = std::move(cv.px);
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
    if (img.rgba.size() != (size_t)VRToastImage::WIDTH * VRToastImage::HEIGHT * 4) return false;
    return encode_png_mem(img.rgba.data(), VRToastImage::WIDTH, VRToastImage::HEIGHT, out_png);
}

bool EncodeVRDashboardPNG(const VRDashboardImage &img, std::vector<uint8_t> &out_png)
{
    if (img.rgba.size() != (size_t)VRDashboardImage::WIDTH * VRDashboardImage::HEIGHT * 4) return false;
    return encode_png_mem(img.rgba.data(), VRDashboardImage::WIDTH, VRDashboardImage::HEIGHT, out_png);
}

#endif // EMU_OVERLAY
