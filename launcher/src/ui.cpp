#include "ui.h"
#include "platform.h"
#include "window.h"

#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace ui
{
    float scale = 1.0f;
    Fonts fonts;

    ImU32 rgba(unsigned rgb, float alpha)
    {
        return IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 255));
    }

    ImVec4 vec(unsigned rgb, float alpha)
    {
        return ImVec4(((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f, alpha);
    }

    void setup()
    {
        ImGuiIO &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; // Tab, arrows, Enter, Space, Esc as usual

        size_t size = 0;
        const void *exo = plat::resource("EXO2", size);
        if (exo && size)
        {
            ImFontConfig cfg;
            cfg.FontDataOwnedByAtlas = false; // the exe's resource, read only
            std::snprintf(cfg.Name, sizeof(cfg.Name), "Exo 2");
            fonts.text = io.Fonts->AddFontFromMemoryTTF(const_cast<void *>(exo), static_cast<int>(size), S(20), &cfg);
        }
#ifdef _WIN32
        const std::string windir = plat::getEnv("WINDIR").empty() ? "C:\\Windows" : plat::getEnv("WINDIR");
        std::vector<std::string> monoFiles;
        for (const char *name : {"CascadiaMono.ttf", "CascadiaCode.ttf", "consola.ttf"})
            monoFiles.push_back(windir + "\\Fonts\\" + name);
#else
        const std::vector<std::string> monoFiles = {
            "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
            "/usr/share/fonts/dejavu-sans-mono-fonts/DejaVuSansMono.ttf", "/usr/share/fonts/dejavu/DejaVuSansMono.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
            "/usr/share/fonts/liberation-mono/LiberationMono-Regular.ttf", "/usr/share/fonts/TTF/LiberationMono-Regular.ttf",
            "/usr/share/fonts/noto/NotoSansMono-Regular.ttf", "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf"};
#endif
        for (const std::string &file : monoFiles)
        {
            std::error_code ec;
            if (std::filesystem::exists(plat::path(file), ec))
            {
                fonts.mono = io.Fonts->AddFontFromFileTTF(file.c_str(), S(16));
                if (fonts.mono)
                    break;
            }
        }
        size_t czSize = 0;
        const void *cinzel = plat::resource("CINZEL", czSize); // absent when the build could not fetch it
        if (cinzel && czSize)
        {
            ImFontConfig cfg;
            cfg.FontDataOwnedByAtlas = false;
            std::snprintf(cfg.Name, sizeof(cfg.Name), "Cinzel");
            fonts.display = io.Fonts->AddFontFromMemoryTTF(const_cast<void *>(cinzel), static_cast<int>(czSize), S(30), &cfg);
        }
        if (!fonts.text)
            fonts.text = io.Fonts->Fonts[0];
        if (!fonts.display)
            fonts.display = fonts.text;
        if (!fonts.mono)
            fonts.mono = fonts.text;
        io.FontDefault = fonts.text;

        ImGuiStyle &st = ImGui::GetStyle();
        st.FontSizeBase = S(20);
        st.WindowPadding = ImVec2(0, 0);
        st.WindowBorderSize = 0;
        st.FramePadding = ImVec2(S(14), S(9));
        st.ItemSpacing = ImVec2(S(12), S(12));
        st.ItemInnerSpacing = ImVec2(S(10), S(8));
        st.FrameRounding = S(6);
        st.PopupRounding = S(8);
        st.GrabRounding = S(6);
        st.WindowRounding = S(8);
        st.ChildRounding = S(8);
        st.ScrollbarRounding = S(6);
        st.ScrollbarSize = S(12);
        st.FrameBorderSize = 1;
        st.PopupBorderSize = 1;
        st.SelectableTextAlign = ImVec2(0, 0.5f);

        ImVec4 *c = st.Colors;
        const ImVec4 none(0, 0, 0, 0);
        c[ImGuiCol_Text] = vec(color::ink);
        c[ImGuiCol_TextDisabled] = vec(color::inkFaint);
        c[ImGuiCol_WindowBg] = none;
        c[ImGuiCol_ChildBg] = none;
        c[ImGuiCol_PopupBg] = vec(color::surface, 0.98f);
        c[ImGuiCol_Border] = vec(color::gold, color::borderAlpha);
        c[ImGuiCol_BorderShadow] = none;
        c[ImGuiCol_FrameBg] = vec(color::raised);
        c[ImGuiCol_FrameBgHovered] = vec(color::gold, 0.18f);
        c[ImGuiCol_FrameBgActive] = vec(color::gold, 0.28f);
        c[ImGuiCol_Button] = c[ImGuiCol_FrameBg];
        c[ImGuiCol_ButtonHovered] = c[ImGuiCol_FrameBgHovered];
        c[ImGuiCol_ButtonActive] = c[ImGuiCol_FrameBgActive];
        c[ImGuiCol_Header] = vec(color::gold, 0.18f);
        c[ImGuiCol_HeaderHovered] = vec(color::gold, 0.28f);
        c[ImGuiCol_HeaderActive] = vec(color::gold, 0.4f);
        c[ImGuiCol_CheckMark] = vec(color::gold);
        c[ImGuiCol_SliderGrab] = vec(color::gold);
        c[ImGuiCol_SliderGrabActive] = vec(color::goldHi);
        c[ImGuiCol_ScrollbarBg] = none;
        c[ImGuiCol_ScrollbarGrab] = vec(color::gold, 0.4f);
        c[ImGuiCol_ScrollbarGrabHovered] = vec(color::gold, 0.65f);
        c[ImGuiCol_ScrollbarGrabActive] = vec(color::goldHi, 0.85f);
        c[ImGuiCol_Separator] = c[ImGuiCol_Border];
        c[ImGuiCol_TextSelectedBg] = vec(color::gold, 0.35f);
        c[ImGuiCol_NavCursor] = vec(color::goldHi);
        c[ImGuiCol_ModalWindowDimBg] = vec(color::bg, 0.75f);
        c[ImGuiCol_PlotHistogram] = vec(color::gold);
    }

    // ---- background ----

    namespace
    {
        float smoothstep(float a, float b, float x)
        {
            const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
            return t * t * (3 - 2 * t);
        }

        // The window's colour at (u, v) in 0..1: the warm near-black, an amber torchlight glow rising from below the
        // bottom centre (scaled by `glow`), and a vignette darkening the corners.
        ImU32 backgroundAt(float u, float v, float glow)
        {
            const float bgc[3] = {((color::bg >> 16) & 255) * 1.0f, ((color::bg >> 8) & 255) * 1.0f, (color::bg & 255) * 1.0f};
            const float em[3] = {((color::gold >> 16) & 255) * 1.0f, ((color::gold >> 8) & 255) * 1.0f, (color::gold & 255) * 1.0f};
            const float d = std::sqrt(((u - 0.5f) / 0.6f) * ((u - 0.5f) / 0.6f) + ((v - 1.08f) / 0.8f) * ((v - 1.08f) / 0.8f));
            const float k = 0.17f * glow * (1.0f - smoothstep(0.0f, 1.0f, d));
            const float e = std::sqrt((u - 0.5f) * (u - 0.5f) * 4 + (v - 0.5f) * (v - 0.5f) * 4) / 1.414f;
            const float vignette = 1.0f - 0.55f * smoothstep(0.45f, 1.0f, e);
            int rgb[3];
            for (int i = 0; i < 3; ++i)
                rgb[i] = static_cast<int>(std::min(255.0f, (bgc[i] + em[i] * k) * vignette));
            return IM_COL32(rgb[0], rgb[1], rgb[2], 255);
        }

        // A mesh of coloured quads (the GPU interpolates between the vertices: no texture).
        void drawBackgroundMesh(ImDrawList *dl, float W, float H, float glow)
        {
            constexpr int cols = 48, rows = 30;
            const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
            dl->PrimReserve(cols * rows * 6, (cols + 1) * (rows + 1));
            const ImDrawIdx base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
            for (int y = 0; y <= rows; ++y)
                for (int x = 0; x <= cols; ++x)
                    dl->PrimWriteVtx(ImVec2(W * x / cols, H * y / rows), uv,
                                     backgroundAt(static_cast<float>(x) / cols, static_cast<float>(y) / rows, glow));
            for (int y = 0; y < rows; ++y)
                for (int x = 0; x < cols; ++x)
                {
                    const ImDrawIdx a = static_cast<ImDrawIdx>(base + y * (cols + 1) + x), b = static_cast<ImDrawIdx>(a + 1),
                                    c = static_cast<ImDrawIdx>(a + cols + 1), d = static_cast<ImDrawIdx>(c + 1);
                    dl->PrimWriteIdx(a), dl->PrimWriteIdx(b), dl->PrimWriteIdx(d);
                    dl->PrimWriteIdx(a), dl->PrimWriteIdx(d), dl->PrimWriteIdx(c);
                }
        }
    }

    void drawBackground(double time, bool motion)
    {
        const float W = static_cast<float>(win::width()), H = static_cast<float>(win::height());
        // A very slow breath (about 13 s a cycle, +-8 %) unless motion is off.
        const float glow = motion ? 1.0f + 0.08f * static_cast<float>(std::sin(time * 0.5)) : 1.0f;
        drawBackgroundMesh(ImGui::GetBackgroundDrawList(), W, H, glow);
    }

    void releaseBackground() {}

    // ---- text ----

    void text(const char *s, float size, unsigned rgb, float alpha)
    {
        ImGui::PushFont(fonts.text, S(size));
        ImGui::PushStyleColor(ImGuiCol_Text, vec(rgb, alpha));
        ImGui::TextUnformatted(s);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }

    void textWrapped(const char *s, float size, unsigned rgb, float alpha)
    {
        ImGui::PushFont(fonts.text, S(size));
        ImGui::PushStyleColor(ImGuiCol_Text, vec(rgb, alpha));
        ImGui::TextWrapped("%s", s);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }

    ImVec2 measure(const char *s, float size, float spacing, ImFont *font)
    {
        if (!font)
            font = fonts.text;
        const ImVec2 base = font->CalcTextSizeA(S(size), FLT_MAX, 0.0f, s);
        if (spacing <= 0)
            return base;
        int glyphs = 0;
        for (const char *p = s; *p;)
        {
            unsigned c;
            p += ImTextCharFromUtf8(&c, p, nullptr);
            ++glyphs;
        }
        return ImVec2(base.x + S(spacing) * std::max(0, glyphs - 1), base.y);
    }

    namespace
    {
        void drawSpaced(ImDrawList *dl, ImFont *font, ImVec2 pos, const char *s, float px, ImU32 colour, float spacing)
        {
            if (spacing <= 0)
            {
                dl->AddText(font, px, pos, colour, s);
                return;
            }
            float x = pos.x;
            for (const char *p = s; *p;)
            {
                const char *start = p;
                unsigned c;
                p += ImTextCharFromUtf8(&c, p, nullptr);
                dl->AddText(font, px, ImVec2(x, pos.y), colour, start, p);
                x += font->CalcTextSizeA(px, FLT_MAX, 0.0f, start, p).x + S(spacing);
            }
        }
    }

    void glowText(ImVec2 pos, const char *s, float size, unsigned rgb, float spacing, bool bold, float glow, ImFont *font)
    {
        if (!font)
            font = fonts.text;
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float px = S(size);
        if (glow > 0)
        {
            // A faint ember halo: rings of faint copies in the gold.
            for (int ring = 1; ring <= 3; ++ring)
            {
                const float r = S(1.6f * ring);
                const ImU32 c = rgba(color::gold, glow * 0.08f / ring);
                for (int k = 0; k < 8; ++k)
                {
                    const float a = k * 3.14159265f / 4;
                    drawSpaced(dl, font, ImVec2(pos.x + std::cos(a) * r, pos.y + std::sin(a) * r), s, px, c, spacing);
                }
            }
        }
        const ImU32 c = rgba(rgb);
        drawSpaced(dl, font, pos, s, px, c, spacing);
        if (bold)
        {
            drawSpaced(dl, font, ImVec2(pos.x + S(0.55f), pos.y), s, px, c, spacing);
            drawSpaced(dl, font, ImVec2(pos.x + S(0.3f), pos.y + S(0.3f)), s, px, c, spacing);
        }
    }

    // ---- widgets ----

    namespace
    {
        // The keyboard focus ring (not drawn after a mouse click): gold, just outside the control.
        void focusRing(ImDrawList *dl, ImVec2 a, ImVec2 b, float rounding)
        {
            const float pad = S(3);
            dl->AddRect(ImVec2(a.x - pad, a.y - pad), ImVec2(b.x + pad, b.y + pad), rgba(color::goldHi), rounding + pad, 0, S(2));
        }

        bool focusVisible(bool focused) { return focused && ImGui::GetCurrentContext()->NavCursorVisible; }
    }

    bool button(const char *label, ImVec2 size, Kind kind, bool enabled, float textSize)
    {
        const char *visibleEnd = ImGui::FindRenderedTextEnd(label);
        const float px = S(textSize);
        const ImVec2 textSz = fonts.text->CalcTextSizeA(px, FLT_MAX, 0.0f, label, visibleEnd);
        if (size.x <= 0)
            size.x = textSz.x + S(kind == Kind::Quiet ? 4 : 44);
        if (size.y <= 0)
            size.y = textSz.y + S(kind == Kind::Quiet ? 4 : 22);
        if (kind != Kind::Quiet)
            size.y = std::max(size.y, S(44)); // a comfortable target
        if (!enabled)
            ImGui::BeginDisabled();
        const bool pressed = ImGui::InvisibleButton(label, size);
        const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive(), focused = focusVisible(ImGui::IsItemFocused());
        if (!enabled)
            ImGui::EndDisabled();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const float r = S(6);
        const float fade = enabled ? 1.0f : 0.4f;
        const ImVec2 tp(a.x + (size.x - textSz.x) / 2, a.y + (size.y - textSz.y) / 2 - S(1));
        switch (kind)
        {
        case Kind::Primary:
        {
            const unsigned fill = active ? color::goldPress : hovered || focused ? color::goldHi : color::gold;
            dl->AddRectFilled(a, b, rgba(fill, fade), r);
            // A lighter 1 px line along the top edge, between the rounded corners.
            dl->AddLine(ImVec2(a.x + r, a.y + S(0.5f)), ImVec2(b.x - r, a.y + S(0.5f)), rgba(color::goldShine, 0.75f * fade), S(1));
            dl->AddText(fonts.text, px, tp, rgba(color::onGold, fade), label, visibleEnd);
            dl->AddText(fonts.text, px, ImVec2(tp.x + S(0.5f), tp.y), rgba(color::onGold, fade), label, visibleEnd);
            if (focused)
                focusRing(dl, a, b, r);
            break;
        }
        case Kind::Normal:
        case Kind::Danger:
        {
            const unsigned edge = kind == Kind::Danger ? color::danger : color::gold;
            const unsigned fg = kind == Kind::Danger ? color::danger : hovered || focused ? color::goldHi : color::gold;
            if (hovered || focused || active)
                dl->AddRectFilled(a, b, rgba(edge, (active ? 0.22f : 0.12f) * fade), r);
            dl->AddRect(a, b, rgba(hovered || focused ? (kind == Kind::Danger ? color::danger : color::goldHi) : edge,
                                   (hovered || focused ? 0.95f : 0.55f) * fade),
                        r, 0, S(1));
            dl->AddText(fonts.text, px, tp, rgba(fg, fade), label, visibleEnd);
            if (focused)
                focusRing(dl, a, b, r);
            break;
        }
        case Kind::Quiet:
        {
            const unsigned c = hovered || focused ? color::goldHi : color::gold;
            dl->AddText(fonts.text, px, tp, rgba(c, fade), label, visibleEnd);
            if (hovered || focused)
                dl->AddLine(ImVec2(tp.x, tp.y + textSz.y), ImVec2(tp.x + textSz.x, tp.y + textSz.y), rgba(c, 0.8f), S(1));
            if (focused)
                focusRing(dl, a, b, S(3));
            break;
        }
        }
        if (pressed && enabled)
            return true;
        return false;
    }

    bool pill(const char *label, bool selected, float textSize, bool enabled)
    {
        const char *visibleEnd = ImGui::FindRenderedTextEnd(label);
        const float px = S(textSize);
        const ImVec2 textSz = fonts.text->CalcTextSizeA(px, FLT_MAX, 0.0f, label, visibleEnd);
        const ImVec2 size(textSz.x + S(30), textSz.y + S(14));
        if (!enabled)
            ImGui::BeginDisabled();
        const bool pressed = ImGui::InvisibleButton(label, size);
        const bool hovered = ImGui::IsItemHovered(), focused = focusVisible(ImGui::IsItemFocused());
        if (!enabled)
            ImGui::EndDisabled();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const float r = S(6);
        const float fade = enabled ? 1.0f : 0.4f;
        if (selected)
        {
            dl->AddRectFilled(a, b, rgba(color::gold, 0.16f * fade), r);
            dl->AddRect(a, b, rgba(color::gold, 0.8f * fade), r, 0, S(1));
        }
        else if (hovered || focused)
            dl->AddRectFilled(a, b, rgba(color::gold, 0.1f * fade), r);
        if (focused)
            focusRing(dl, a, b, r);
        const ImVec2 tp(a.x + (size.x - textSz.x) / 2, a.y + (size.y - textSz.y) / 2 - S(1));
        dl->AddText(fonts.text, px, tp, rgba(selected ? color::goldHi : hovered ? color::ink : color::inkDim, fade), label, visibleEnd);
        return pressed && enabled;
    }

    void progressBar(float fraction, ImVec2 size, double time)
    {
        ImGui::Dummy(size);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const float r = std::min(S(5), size.y / 2);
        dl->AddRectFilled(a, b, rgba(color::track), r);
        dl->AddRect(a, b, rgba(color::gold, color::borderAlpha), r, 0, S(1));
        fraction = std::clamp(fraction, 0.0f, 1.0f);
        if (fraction > 0.0f)
        {
            const ImVec2 fb(a.x + std::max(size.y, size.x * fraction), b.y);
            const int v0 = dl->VtxBuffer.Size;
            dl->AddRectFilled(a, fb, IM_COL32_WHITE, r);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, a, ImVec2(a.x + size.x, a.y),
                                                          rgba(color::gold), rgba(color::goldHi));
            // A soft light sweeping along the filled part while it works.
            if (fraction < 1.0f)
            {
                const float w = fb.x - a.x;
                const float x = a.x + std::fmod(static_cast<float>(time) * S(160), w + S(80)) - S(40);
                dl->PushClipRect(a, fb, true);
                dl->AddRectFilledMultiColor(ImVec2(x - S(40), a.y), ImVec2(x, b.y), IM_COL32(255, 255, 255, 0),
                                            IM_COL32(255, 244, 220, 50), IM_COL32(255, 244, 220, 50), IM_COL32(255, 255, 255, 0));
                dl->AddRectFilledMultiColor(ImVec2(x, a.y), ImVec2(x + S(40), b.y), IM_COL32(255, 244, 220, 50),
                                            IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 0), IM_COL32(255, 244, 220, 50));
                dl->PopClipRect();
            }
        }
    }

    namespace
    {
        ImVec2 g_cardStart;
        float g_cardWidth = 0, g_cardPad = 0;
    }

    void beginCard(float width, float padding)
    {
        g_cardStart = ImGui::GetCursorScreenPos();
        g_cardWidth = width;
        g_cardPad = S(padding);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);
        ImGui::SetCursorScreenPos(ImVec2(g_cardStart.x + g_cardPad, g_cardStart.y + g_cardPad));
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(g_cardStart.x + width - g_cardPad - ImGui::GetWindowPos().x);
    }

    void endCard()
    {
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        const float bottom = ImGui::GetItemRectMax().y + g_cardPad;
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->ChannelsSetCurrent(0);
        const ImVec2 a = g_cardStart, b(g_cardStart.x + g_cardWidth, bottom);
        const float r = S(8);
        dl->AddRectFilled(ImVec2(a.x, a.y + S(6)), ImVec2(b.x, b.y + S(10)), IM_COL32(0, 0, 0, 80), S(12));
        dl->AddRectFilled(a, b, rgba(color::surface, 0.95f), r);
        dl->AddRect(a, b, rgba(color::gold, color::borderAlpha), r, 0, S(1));
        // The gold accent along the top edge, fading out toward the corners.
        const float inset = r, mid = (a.x + b.x) / 2;
        dl->AddRectFilledMultiColor(ImVec2(a.x + inset, a.y), ImVec2(mid, a.y + S(2)), rgba(color::gold, 0.15f), rgba(color::gold, 0.85f),
                                    rgba(color::gold, 0.85f), rgba(color::gold, 0.15f));
        dl->AddRectFilledMultiColor(ImVec2(mid, a.y), ImVec2(b.x - inset, a.y + S(2)), rgba(color::gold, 0.85f), rgba(color::gold, 0.15f),
                                    rgba(color::gold, 0.15f), rgba(color::gold, 0.85f));
        dl->ChannelsMerge();
        ImGui::SetCursorScreenPos(ImVec2(a.x, b.y));
        ImGui::Dummy(ImVec2(g_cardWidth, 0));
    }

    void statusDot(ImVec2 c, int state, double time)
    {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float r = S(9);
        switch (state)
        {
        case 0: // pending
            dl->AddCircle(c, r * 0.7f, rgba(color::inkFaint, 0.8f), 0, S(1.5f));
            break;
        case 1: // running
        {
            const float pulse = 0.5f + 0.5f * static_cast<float>(std::sin(time * 4.0));
            dl->AddCircleFilled(c, r * (1.2f + 0.5f * pulse), rgba(color::gold, 0.15f));
            dl->AddCircleFilled(c, r * 0.75f, rgba(color::gold));
            break;
        }
        case 2: // done
        case 3: // done earlier
        {
            const unsigned g = color::good;
            dl->AddCircleFilled(c, r, rgba(g, state == 2 ? 0.22f : 0.12f));
            dl->AddCircle(c, r, rgba(g, state == 2 ? 0.9f : 0.5f), 0, S(1.5f));
            const ImVec2 pts[3] = {ImVec2(c.x - r * 0.45f, c.y + r * 0.02f), ImVec2(c.x - r * 0.1f, c.y + r * 0.38f),
                                   ImVec2(c.x + r * 0.5f, c.y - r * 0.38f)};
            dl->AddPolyline(pts, 3, rgba(g, state == 2 ? 1.0f : 0.6f), 0, S(2));
            break;
        }
        default: // failed
            dl->AddCircleFilled(c, r, rgba(color::danger, 0.22f));
            dl->AddCircle(c, r, rgba(color::danger), 0, S(1.5f));
            dl->AddLine(ImVec2(c.x - r * 0.4f, c.y - r * 0.4f), ImVec2(c.x + r * 0.4f, c.y + r * 0.4f), rgba(color::danger), S(2));
            dl->AddLine(ImVec2(c.x + r * 0.4f, c.y - r * 0.4f), ImVec2(c.x - r * 0.4f, c.y + r * 0.4f), rgba(color::danger), S(2));
            break;
        }
    }

    void spinner(ImVec2 c, float radius, double time)
    {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float a0 = static_cast<float>(time * 5.0);
        dl->PathArcTo(c, S(radius), a0, a0 + 4.2f, 32);
        dl->PathStroke(rgba(color::gold), 0, S(3));
    }
}
