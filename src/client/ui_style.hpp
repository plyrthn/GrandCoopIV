#pragma once

// The one place that decides how Grand Coop IV UI looks. The loader (F9 menu) and the payload (F7 menu, top bar,
// name tags) both draw through this, so nothing has its own colours, fonts or sizes.

#include "iv_hooks.hpp"
#include "iv_natives.hpp"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace gciv {
namespace ui {

inline constexpr uint32_t kFont = 0;

inline constexpr float kHeaderH = 0.056f;
inline constexpr float kRowH    = 0.032f;
inline constexpr float kFooterH = 0.026f;
inline constexpr float kNoticeH = 0.024f;

struct Row {
    std::string label;
    std::string value;
    bool        accent   = false;
    bool        disabled = false;
};

struct Toast {
    std::string text;
    uint32_t    createdMs  = 0;
    uint32_t    durationMs = 4500;
};

inline const IVHooks::EpisodeTheme& Theme() { return IVHooks::Instance().GetEpisodeTheme(); }

// --- primitives (top-left origin, 0..1 screen space) ---
inline void Rect(float x, float y, float w, float h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    iv::DrawRect(x + w * 0.5f, y + h * 0.5f, w, h, r, g, b, a);
}

inline void Rect(float x, float y, float w, float h, const uint8_t* c, uint8_t a) {
    Rect(x, y, w, h, c[0], c[1], c[2], a);
}

inline void TextSetup(float sx, float sy, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    iv::SetTextFont(kFont);
    iv::SetTextScale(sx, sy);
    iv::SetTextProportional(true);
    iv::SetTextCentre(false);
    iv::SetTextRightJustify(false);
    iv::SetTextWrap(0.0f, 1.0f);
    iv::SetTextDropshadow(true, 0, 0, 0, a);
    iv::SetTextColour(r, g, b, a);
}

inline void TextLeft(float x, float y, float sx, float sy, uint8_t r, uint8_t g, uint8_t b, uint8_t a, const char* text) {
    TextSetup(sx, sy, r, g, b, a);
    iv::DisplayTextWithLiteralString(x, y, "STRING", text);
}

inline void TextCentre(float cx, float y, float sx, float sy, uint8_t r, uint8_t g, uint8_t b, uint8_t a, const char* text) {
    TextSetup(sx, sy, r, g, b, a);
    iv::SetTextCentre(true);
    iv::DisplayTextWithLiteralString(cx, y, "STRING", text);
    iv::SetTextCentre(false);
}

inline void TextRight(float rightX, float y, float sx, float sy, uint8_t r, uint8_t g, uint8_t b, uint8_t a, const char* text) {
    TextSetup(sx, sy, r, g, b, a);
    iv::SetTextRightJustify(true);
    iv::SetTextWrap(0.0f, rightX);
    // x is 0 so the wrap width is [0..rightX] and the text does not get force wrapped
    iv::DisplayTextWithLiteralString(0.0f, y, "STRING", text);
    iv::SetTextRightJustify(false);
    iv::SetTextWrap(0.0f, 1.0f);
}

// --- shared widgets ---

// translucent black strip with the episode accent line on top (top bar, toasts, name tags)
inline void Strip(float x, float y, float w, float h, uint8_t alpha, bool accentOnBottom = false) {
    const auto& th = Theme();
    Rect(x, y, w, h, 0, 0, 0, static_cast<uint8_t>(alpha * 0.7f));
    Rect(x, accentOnBottom ? y + h - 0.003f : y, w, 0.003f, th.accent, alpha);
}

struct PanelSpec {
    const char*    title    = "";
    std::string    subtitle;
    const uint8_t* subColor = nullptr;   // defaults to the theme text colour
    const char*    footer   = "";
    const char*    notice   = nullptr;   // optional extra bar under the footer
    float          x = 0.04f, y = 0.14f, w = 0.35f;
};

inline float PanelHeight(int rows, bool notice) {
    return kHeaderH + rows * kRowH + kFooterH + (notice ? kNoticeH : 0.0f);
}

inline void Panel(const PanelSpec& p, const std::vector<Row>& rows, int sel) {
    const auto& th = Theme();
    const int count = static_cast<int>(rows.size());
    Rect(p.x, p.y, p.w, PanelHeight(count, p.notice != nullptr), 0, 0, 0, 180);
    Rect(p.x, p.y, p.w, 0.003f, th.accent, 255);

    const uint8_t* sc = p.subColor ? p.subColor : th.text;
    TextLeft(p.x + 0.012f, p.y + 0.010f, 0.27f, 0.41f, th.title[0], th.title[1], th.title[2], 255, p.title);
    TextLeft(p.x + 0.012f, p.y + 0.036f, 0.17f, 0.26f, sc[0], sc[1], sc[2], 240, p.subtitle.c_str());

    float ry = p.y + kHeaderH;
    for (int i = 0; i < count; ++i) {
        const bool s = (i == sel);
        if (s) Rect(p.x + 0.003f, ry + 0.002f, p.w - 0.006f, kRowH - 0.004f, th.back, 200);

        // the selected row's text takes the select colour, like the game's own menus
        const uint8_t* c = s ? th.select : th.text;
        uint8_t r = c[0], g = c[1], b = c[2];
        if (rows[i].disabled) r = g = b = s ? 170 : 100;
        else if (rows[i].accent && !s) { r = th.accent[0]; g = th.accent[1]; b = th.accent[2]; }

        TextLeft(p.x + 0.014f, ry + 0.006f, 0.21f, 0.32f, r, g, b, 255, rows[i].label.c_str());
        if (!rows[i].value.empty())
            TextRight(p.x + p.w - 0.012f, ry + 0.006f, 0.20f, 0.31f, r, g, b, 255, rows[i].value.c_str());
        ry += kRowH;
    }

    Rect(p.x, ry, p.w, kFooterH, 0, 0, 0, 255);
    TextLeft(p.x + 0.012f, ry + 0.005f, 0.16f, 0.24f, th.text[0], th.text[1], th.text[2], 230, p.footer);
    ry += kFooterH;

    if (p.notice) {
        Rect(p.x, ry, p.w, kNoticeH, 0, 0, 0, 255);
        TextLeft(p.x + 0.012f, ry + 0.004f, 0.15f, 0.22f, th.text[0], th.text[1], th.text[2], 220, p.notice);
    }
}

// expires old toasts and draws the rest, newest at the bottom, right aligned under the top bar
inline void ToastStack(std::deque<Toast>& toasts, uint32_t nowMs) {
    while (!toasts.empty()) {
        const Toast& f = toasts.front();
        if (nowMs >= f.createdMs && (nowMs - f.createdMs >= f.durationMs)) toasts.pop_front();
        else break;
    }
    float ty = 0.060f;
    for (const Toast& t : toasts) {
        const uint32_t age = (nowMs >= t.createdMs) ? (nowMs - t.createdMs) : 0;
        uint8_t alpha = 230;
        if (age + 600 > t.durationMs) {
            const float rem = static_cast<float>(t.durationMs > age ? t.durationMs - age : 0) / 600.0f;
            alpha = static_cast<uint8_t>(std::clamp(rem, 0.0f, 1.0f) * 230.0f);
        }
        const float w = std::clamp(0.020f + static_cast<float>(t.text.size()) * 0.0062f, 0.16f, 0.50f);
        const float x = 0.98f - w;
        Strip(x, ty, w, 0.034f, alpha, true);
        TextLeft(x + 0.008f, ty + 0.0055f, 0.20f, 0.30f, 255, 255, 255, alpha, t.text.c_str());
        ty += 0.038f;
    }
}

#ifdef GCIV_DEBUG
// debug only: one sample line per font id, to find which one the base game menus use
inline void FontPreview() {
    Rect(0.03f, 0.06f, 0.46f, 0.50f, 0, 0, 0, 200);
    TextLeft(0.04f, 0.07f, 0.24f, 0.34f, 255, 255, 255, 255, "Font ids (Insert closes)");
    for (uint32_t id = 0; id < 8; ++id) {
        char line[64];
        std::snprintf(line, sizeof(line), "%u  Grand Coop IV 0123 abcxyz", id);
        TextSetup(0.30f, 0.42f, 255, 255, 255, 255);
        iv::SetTextFont(id);
        iv::DisplayTextWithLiteralString(0.04f, 0.12f + 0.052f * id, "STRING", line);
    }
}
#endif

} // namespace ui
} // namespace gciv
