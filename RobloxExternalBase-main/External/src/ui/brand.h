#pragma once
#include <windows.h>
#include "../../ext/imgui/imgui.h"

namespace Brand
{
    inline constexpr const wchar_t* WindowClass = L"Cosmic_Loader";
    inline constexpr const wchar_t* WindowTitle = L"Cosmic";

    inline constexpr int ClientW = 700;
    inline constexpr int ClientH = 420;

    inline const ImVec4 Bg = ImVec4(0.035f, 0.035f, 0.031f, 1.00f);
    inline const ImVec4 Glow = ImVec4(0.145f, 0.105f, 0.070f, 1.00f);
    inline const ImVec4 Cream = ImVec4(0.937f, 0.878f, 0.776f, 1.00f);
    inline const ImVec4 CreamDim = ImVec4(0.620f, 0.580f, 0.510f, 1.00f);
    inline const ImVec4 Fill = ImVec4(0.055f, 0.055f, 0.050f, 1.00f);
    inline const ImVec4 Line = ImVec4(0.937f, 0.878f, 0.776f, 0.55f);
    inline const ImVec4 LineHot = ImVec4(0.937f, 0.878f, 0.776f, 0.95f);
    inline const ImVec4 Card = ImVec4(0.055f, 0.055f, 0.050f, 1.00f);
    inline const ImVec4 CardEdge = ImVec4(0.937f, 0.878f, 0.776f, 0.14f);
    inline const ImVec4 Dot = ImVec4(0.620f, 0.870f, 0.680f, 1.00f);
    inline const ImVec4 Danger = ImVec4(0.937f, 0.470f, 0.400f, 1.00f);
    inline const ImVec4 Good = ImVec4(0.620f, 0.870f, 0.680f, 1.00f);

    inline ImU32 U32(const ImVec4& c) { return ImGui::GetColorU32(c); }
    inline ImU32 U32(const ImVec4& c, float a)
    {
        return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * a));
    }

    inline constexpr ImWchar GlyphRanges[] =
    {
        0x0020, 0x00FF,
        0x2022, 0x2022,
        0
    };
}