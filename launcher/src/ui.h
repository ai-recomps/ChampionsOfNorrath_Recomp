#pragma once

// The launcher's look: dark fantasy on Dear ImGui, in an SDL3 window (window.h). A warm near-black with an ember glow
// at the bottom, gold on parchment, cards with a gold hairline and accent, Exo 2 for text and Cinzel for the title and
// card headings.

#include "imgui.h"

#include <string>

namespace ui
{
    // The palette: every colour the launcher draws comes from here (0xRRGGBB; alphas are the *Alpha constants).
    namespace color
    {
        constexpr unsigned bg = 0x0f0d0b;      // the window, warm near-black
        constexpr unsigned surface = 0x1a1612; // cards, popups
        constexpr unsigned raised = 0x221c16;  // inputs, key caps, anything on a card
        constexpr unsigned track = 0x2a231b;   // the progress bar's empty part
        constexpr unsigned gold = 0xd4a24c;    // primary
        constexpr unsigned goldHi = 0xe6b862;  // primary hovered, focus ring, highlights
        constexpr unsigned goldPress = 0xbf8f3d; // primary pressed
        constexpr unsigned goldShine = 0xf6dba0; // the 1 px highlight on a gold fill
        constexpr unsigned onGold = 0x1a1208;  // text on a gold fill
        constexpr unsigned ink = 0xede3d1;     // parchment: body text
        constexpr unsigned inkDim = 0xcdc1ab;  // secondary text
        constexpr unsigned inkFaint = 0xa89a84; // muted text (6.5:1 on the card)
        constexpr unsigned danger = 0xf87171;
        constexpr unsigned good = 0x6fcf8e;
        constexpr unsigned wip = 0xf0b04a; // "needs attention" amber, apart from the gold
        constexpr float borderAlpha = 0.22f; // gold hairlines
    }
    ImU32 rgba(unsigned rgb, float alpha = 1.0f);
    ImVec4 vec(unsigned rgb, float alpha = 1.0f);

    extern float scale; // the monitor's DPI scale
    inline float S(float v) { return v * scale; }

    struct Fonts
    {
        ImFont *text = nullptr;    // Exo 2
        ImFont *display = nullptr; // Cinzel (the title, card headings), else Exo 2
        ImFont *mono = nullptr;    // Cascadia Mono or Consolas (logs), else Exo 2
    };
    extern Fonts fonts;
    // After win::open: Exo 2 and Cinzel from the exe's resources, the monospace font from Windows, the style.
    void setup();

    // The background, on ImGui's background draw list (after win::beginFrame): a warm ember glow near the bottom and a
    // vignette (the glow breathes very slowly unless motion is off).
    void drawBackground(double time, bool motion);
    void releaseBackground();

    // Text helpers (sizes before the DPI scale).
    void text(const char *s, float size, unsigned rgb, float alpha = 1.0f);
    void textWrapped(const char *s, float size, unsigned rgb, float alpha = 1.0f);
    // Text with a faint ember glow, a faux-bold weight and letter spacing (the wordmark, the title); font null = Exo 2.
    void glowText(ImVec2 pos, const char *s, float size, unsigned rgb, float spacing, bool bold, float glow, ImFont *font = nullptr);
    ImVec2 measure(const char *s, float size, float spacing = 0.0f, ImFont *font = nullptr);

    enum class Kind
    {
        Primary, // solid gold
        Normal,  // outlined in gold
        Danger,  // outlined in red
        Quiet,   // text only (links)
    };
    bool button(const char *label, ImVec2 size, Kind kind = Kind::Normal, bool enabled = true, float textSize = 20.0f);
    // A tab or segmented choice that is selected or not.
    bool pill(const char *label, bool selected, float textSize = 17.0f, bool enabled = true);
    void progressBar(float fraction, ImVec2 size, double time);
    // A card from the cursor: begin returns its inner origin; end closes it at the content's height.
    void beginCard(float width, float padding = 28.0f);
    void endCard();
    // A status dot (Pending, Running, Done, Skipped, Failed: 0..4).
    void statusDot(ImVec2 centre, int state, double time);
    void spinner(ImVec2 centre, float radius, double time);
}
