#pragma once
#include <d3d11.h>
#include <wincodec.h>
#include <string>
#include <vector>
#include <utility>
#include <cmath>
#include <algorithm>
#include "../../../../ext/imgui/imgui.h"
#include "../../../../src/core/variables/variables.h"
#include "../../../../src/core/features/visuals/visuals.h"

#pragma comment(lib, "windowscodecs.lib")

namespace preview_hit {
    inline RECT rect{};
    inline bool active = false;
}

namespace Preview {
    inline ID3D11ShaderResourceView* g_tex = nullptr;
    inline ID3D11Device* g_device = nullptr;
    inline uint64_t g_nextTry = 0;

    inline std::wstring FindImage() {
        wchar_t exe[MAX_PATH]{};
        if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return L"";

        std::wstring dir(exe);
        const size_t slash = dir.find_last_of(L"\\/");
        if (slash == std::wstring::npos) return L"";
        dir = dir.substr(0, slash + 1);

        static const wchar_t* names[] = { L"preview.png", L"preview.jpg", L"preview.jpeg" };

        for (const auto* n : names) {
            std::wstring p = dir + n;
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;

            p = std::wstring(n);
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
        }

        return L"";
    }

    // white backdrop out, flood filled from the border so enclosed white areas
    // such as the head survive
    inline void KeyBackdrop(std::string& pixels, UINT w, UINT h) {
        std::vector<unsigned char> seen(static_cast<size_t>(w) * h, 0);
        std::vector<std::pair<UINT, UINT>> stack;
        stack.reserve(1024);

        const auto nearWhite = [&](UINT x, UINT y) {
            const size_t i = (static_cast<size_t>(y) * w + x) * 4;
            return static_cast<unsigned char>(pixels[i]) >= 236
                && static_cast<unsigned char>(pixels[i + 1]) >= 236
                && static_cast<unsigned char>(pixels[i + 2]) >= 236;
            };

        for (UINT x = 0; x < w; ++x) {
            if (nearWhite(x, 0)) stack.push_back({ x, 0 });
            if (nearWhite(x, h - 1)) stack.push_back({ x, h - 1 });
        }
        for (UINT y = 0; y < h; ++y) {
            if (nearWhite(0, y)) stack.push_back({ 0, y });
            if (nearWhite(w - 1, y)) stack.push_back({ w - 1, y });
        }

        while (!stack.empty()) {
            const auto point = stack.back();
            stack.pop_back();

            const UINT x = point.first;
            const UINT y = point.second;
            const size_t idx = static_cast<size_t>(y) * w + x;

            if (seen[idx]) continue;
            seen[idx] = 1;

            if (!nearWhite(x, y)) continue;

            pixels[idx * 4 + 3] = 0;

            if (x > 0) stack.push_back({ x - 1, y });
            if (x + 1 < w) stack.push_back({ x + 1, y });
            if (y > 0) stack.push_back({ x, y - 1 });
            if (y + 1 < h) stack.push_back({ x, y + 1 });
        }
    }

    inline bool EnsureTexture() {
        if (g_tex) return true;
        if (!g_device) return false;

        const uint64_t now = GetTickCount64();
        if (now < g_nextTry) return false;
        g_nextTry = now + 1000;

        const std::wstring path = FindImage();
        if (path.empty()) return false;

        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const bool uninit = (com == S_OK || com == S_FALSE);

        IWICImagingFactory* factory = nullptr;
        IWICBitmapDecoder* decoder = nullptr;
        IWICBitmapFrameDecode* frame = nullptr;
        IWICFormatConverter* converter = nullptr;

        bool ok = false;
        UINT w = 0, h = 0;

        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            __uuidof(IWICImagingFactory), (void**)&factory)) && factory
            && SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr,
                GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder)) && decoder
            && SUCCEEDED(decoder->GetFrame(0, &frame)) && frame
            && SUCCEEDED(factory->CreateFormatConverter(&converter)) && converter
            && SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA,
                WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))
            && SUCCEEDED(converter->GetSize(&w, &h)) && w > 0 && h > 0)
        {
            const UINT stride = w * 4;
            std::string pixels(static_cast<size_t>(stride) * h, '\0');

            if (SUCCEEDED(converter->CopyPixels(nullptr, stride,
                static_cast<UINT>(pixels.size()), reinterpret_cast<BYTE*>(pixels.data()))))
            {
                KeyBackdrop(pixels, w, h);

                D3D11_TEXTURE2D_DESC td{};
                td.Width = w;
                td.Height = h;
                td.MipLevels = 1;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_IMMUTABLE;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

                D3D11_SUBRESOURCE_DATA sd{};
                sd.pSysMem = pixels.data();
                sd.SysMemPitch = stride;

                ID3D11Texture2D* tex = nullptr;
                if (SUCCEEDED(g_device->CreateTexture2D(&td, &sd, &tex)) && tex) {
                    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
                    sv.Format = td.Format;
                    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                    sv.Texture2D.MipLevels = 1;

                    ok = SUCCEEDED(g_device->CreateShaderResourceView(tex, &sv, &g_tex)) && g_tex;
                    tex->Release();
                }
            }
        }

        if (converter) converter->Release();
        if (frame) frame->Release();
        if (decoder) decoder->Release();
        if (factory) factory->Release();
        if (uninit) CoUninitialize();

        return ok;
    }

    inline ImVec2 P(const ImVec2& origin, const ImVec2& size, float nx, float ny) {
        return ImVec2(origin.x + size.x * nx, origin.y + size.y * ny);
    }

    inline std::string SampleName() {
        const auto n = Globals::localPlayer.GetName();
        return n.empty() ? std::string("player") : n;
    }

    inline float SampleHealth() {
        auto lc = Globals::localPlayer.GetModelRef();
        if (lc.Addr == 0) return 1.0f;

        auto hum = lc.FindChildByClass("Humanoid");
        if (hum.Addr == 0) return 1.0f;

        const float h = memory->read<float>(hum.Addr + Offsets::Humanoid::Health);
        const float m = memory->read<float>(hum.Addr + Offsets::Humanoid::MaxHealth);
        if (m <= 0.0f || !std::isfinite(h)) return 1.0f;

        return std::clamp(h / m, 0.0f, 1.0f);
    }

    inline void RenderPreview(ID3D11Device* device)
    {
        preview_hit::active = false;

        if (!variables::menuOpen) return;
        if (variables::selectedTab != 1) return;

        g_device = device;

        ImGui::SetNextWindowSize(ImVec2(300.0f, 340.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(920.0f, 90.0f), ImGuiCond_FirstUseEver);

        ImGui::Begin("preview##card", nullptr,
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar);

        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        preview_hit::rect = {
            static_cast<LONG>(wp.x), static_cast<LONG>(wp.y),
            static_cast<LONG>(wp.x + ws.x), static_cast<LONG>(wp.y + ws.y)
        };
        preview_hit::active = true;

        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 avail = ImGui::GetContentRegionAvail();

        if (avail.x < 8.0f || avail.y < 8.0f) {
            ImGui::End();
            return;
        }

        const float side = (std::min)(avail.x, avail.y);
        const ImVec2 bodyOrigin(origin.x + (avail.x - side) * 0.5f, origin.y);
        const ImVec2 bodySize(side, side);

        ImDrawList* dl = ImGui::GetWindowDrawList();

        if (EnsureTexture() && g_tex) {
            dl->AddImage(reinterpret_cast<ImTextureID>(g_tex),
                ImVec2(bodyOrigin.x, bodyOrigin.y),
                ImVec2(bodyOrigin.x + side, bodyOrigin.y + side));
        }
        else {
            dl->AddRectFilled(bodyOrigin,
                ImVec2(bodyOrigin.x + side, bodyOrigin.y + side),
                IM_COL32(24, 24, 27, 255));
            dl->AddText(ImVec2(bodyOrigin.x + 8.0f, bodyOrigin.y + 8.0f),
                IM_COL32(255, 255, 255, 110), "preview.png");
            dl->AddText(ImVec2(bodyOrigin.x + 8.0f, bodyOrigin.y + 24.0f),
                IM_COL32(255, 255, 255, 70), "next to External.exe");
        }

        if (variables::ESP::chams) {
            const ImU32 fill = IM_COL32(140, 120, 230, 120);
            const ImU32 edge = IM_COL32(240, 240, 255, 245);

            const float armW = side * 0.075f;
            const float legW = side * 0.085f;

            dl->AddLine(P(bodyOrigin, bodySize, 0.30f, 0.245f),
                P(bodyOrigin, bodySize, 0.19f, 0.57f), fill, armW);
            dl->AddLine(P(bodyOrigin, bodySize, 0.70f, 0.245f),
                P(bodyOrigin, bodySize, 0.81f, 0.57f), fill, armW);

            dl->AddQuadFilled(
                P(bodyOrigin, bodySize, 0.31f, 0.215f),
                P(bodyOrigin, bodySize, 0.69f, 0.215f),
                P(bodyOrigin, bodySize, 0.67f, 0.58f),
                P(bodyOrigin, bodySize, 0.33f, 0.58f), fill);

            dl->AddLine(P(bodyOrigin, bodySize, 0.43f, 0.58f),
                P(bodyOrigin, bodySize, 0.39f, 0.955f), fill, legW);
            dl->AddLine(P(bodyOrigin, bodySize, 0.57f, 0.58f),
                P(bodyOrigin, bodySize, 0.61f, 0.955f), fill, legW);

            dl->AddCircleFilled(P(bodyOrigin, bodySize, 0.50f, 0.185f),
                side * 0.052f, fill, 24);

            dl->AddCircle(P(bodyOrigin, bodySize, 0.50f, 0.185f),
                side * 0.052f, edge, 24, 1.2f);
        }

        if (variables::ESP::skeleton) {
            const float thick = variables::ESP::skeletonThickness;
            const bool outline = variables::ESP::skeletonOutline;
            const ImU32 bone = IM_COL32(255, 255, 255, 255);

            const auto boneLine = [&](float ax, float ay, float bx, float by) {
                Visuals::DrawLine(dl, P(bodyOrigin, bodySize, ax, ay),
                    P(bodyOrigin, bodySize, bx, by), bone, thick, outline);
                };

            boneLine(0.50f, 0.215f, 0.50f, 0.26f);
            boneLine(0.50f, 0.26f, 0.50f, 0.58f);
            boneLine(0.50f, 0.26f, 0.30f, 0.245f);
            boneLine(0.50f, 0.26f, 0.70f, 0.245f);
            boneLine(0.30f, 0.245f, 0.20f, 0.40f);
            boneLine(0.20f, 0.40f, 0.19f, 0.57f);
            boneLine(0.70f, 0.245f, 0.80f, 0.40f);
            boneLine(0.80f, 0.40f, 0.81f, 0.57f);
            boneLine(0.50f, 0.58f, 0.42f, 0.76f);
            boneLine(0.42f, 0.76f, 0.39f, 0.955f);
            boneLine(0.50f, 0.58f, 0.58f, 0.76f);
            boneLine(0.58f, 0.76f, 0.61f, 0.955f);
        }

        const float boxW = side * 0.86f;
        const float cx = bodyOrigin.x + side * 0.5f;
        const ImVec2 tl(cx - boxW * 0.5f, bodyOrigin.y + side * 0.110f);
        const ImVec2 br(cx + boxW * 0.5f, bodyOrigin.y + side * 0.965f);

        if (variables::ESP::boxes) {
            if (variables::ESP::boxStyle == 0) {
                dl->AddRect(tl, br, IM_COL32(0, 0, 0, 255), 0.0f, 0, 3.0f);
                dl->AddRect(tl, br, IM_COL32(255, 255, 255, 255), 0.0f, 0, 1.0f);
            }
            else if (variables::ESP::boxStyle == 1) {
                Visuals::DrawCorners(dl, tl, br, IM_COL32(255, 255, 255, 255), 1.0f, true);
            }
            else if (variables::ESP::boxStyle == 2) {
                // depth offset toward the top right, matching the in-game axis
                const float dx = side * 0.030f;
                const float dy = side * 0.030f;

                const ImVec2 btl(tl.x + dx, tl.y - dy);
                const ImVec2 bbr(br.x + dx, br.y - dy);

                dl->AddRect(btl, bbr, IM_COL32(0, 0, 0, 255), 0.0f, 0, 3.0f);
                dl->AddRect(btl, bbr, IM_COL32(255, 255, 255, 255), 0.0f, 0, 1.0f);
                dl->AddRect(tl, br, IM_COL32(0, 0, 0, 255), 0.0f, 0, 3.0f);
                dl->AddRect(tl, br, IM_COL32(255, 255, 255, 255), 0.0f, 0, 1.0f);

                const ImVec2 link[4][2] = {
                    { tl, btl },{ ImVec2(br.x, tl.y), ImVec2(bbr.x, btl.y) },
                    { ImVec2(tl.x, br.y), ImVec2(btl.x, bbr.y) },{ br, bbr }
                };

                for (auto& l : link) {
                    dl->AddLine(l[0], l[1], IM_COL32(0, 0, 0, 255), 3.0f);
                    dl->AddLine(l[0], l[1], IM_COL32(255, 255, 255, 255), 1.0f);
                }
            }
        }

        if (variables::ESP::names) {
            const std::string nm = SampleName();
            const ImVec2 ts = ImGui::CalcTextSize(nm.c_str());
            Visuals::DrawOutlinedText(dl,
                ImVec2((tl.x + br.x) * 0.5f - ts.x * 0.5f, tl.y - ts.y - 2.0f),
                nm, IM_COL32(255, 255, 255, 255));
        }

        if (variables::ESP::distance) {
            const std::string dist = "0m";
            const ImVec2 ts = ImGui::CalcTextSize(dist.c_str());
            Visuals::DrawOutlinedText(dl,
                ImVec2((tl.x + br.x) * 0.5f - ts.x * 0.5f, br.y + 2.0f),
                dist, IM_COL32(255, 255, 255, 255));
        }

        if (variables::ESP::healthBar) {
            const float hp = SampleHealth();

            dl->AddRectFilled(ImVec2(tl.x - 9.0f, tl.y), ImVec2(tl.x - 2.0f, br.y),
                IM_COL32(0, 0, 0, 200));

            const float barH = (br.y - tl.y) * hp;
            dl->AddRectFilled(ImVec2(tl.x - 8.0f, br.y - barH), ImVec2(tl.x - 3.0f, br.y),
                IM_COL32(static_cast<int>(255 * (1.0f - hp)), static_cast<int>(255 * hp), 0, 255));
        }

        if (variables::ESP::headDot) {
            const ImVec2 head = P(bodyOrigin, bodySize, 0.50f, 0.185f);
            dl->AddCircleFilled(head, 3.0f, IM_COL32(0, 0, 0, 255), 12);
            dl->AddCircleFilled(head, 1.7f, IM_COL32(255, 255, 255, 255), 12);
        }

        ImGui::Dummy(avail);
        ImGui::End();
    }
}