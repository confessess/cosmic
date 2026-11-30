#pragma once
#include <d3d11.h>
#include "../../ext/imgui/imgui.h"
#include "../../ext/imgui/imgui_impl_dx11.h"

// offscreen target for the chams union. parts are filled opaque in here and the
// result is drawn once, so alpha never accumulates
namespace Chams {
    inline ID3D11Device* device = nullptr;
    inline ID3D11DeviceContext* context = nullptr;
    inline ID3D11RenderTargetView* sceneTarget = nullptr;

    inline ID3D11Texture2D* tex = nullptr;
    inline ID3D11RenderTargetView* rtv = nullptr;
    inline ID3D11ShaderResourceView* srv = nullptr;
    inline int w = 0;
    inline int h = 0;

    // surfaced in the misc tab so a failed pass is visible instead of silent
    inline int dbgOk = 0;
    inline int dbgFail = 0;
    inline int dbgVerts = 0;
    inline const char* dbgReason = "idle";

    inline void Shutdown() {
        if (rtv) { rtv->Release(); rtv = nullptr; }
        if (srv) { srv->Release(); srv = nullptr; }
        if (tex) { tex->Release(); tex = nullptr; }
        w = 0;
        h = 0;
    }

    inline bool Ensure(int tw, int th) {
        if (!device || !context) { dbgReason = "no device"; return false; }
        if (rtv && srv && tw == w && th == h) return true;

        Shutdown();

        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(tw);
        td.Height = static_cast<UINT>(th);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

        if (FAILED(device->CreateTexture2D(&td, nullptr, &tex)) || !tex) {
            dbgReason = "CreateTexture2D"; return false;
        }

        if (FAILED(device->CreateRenderTargetView(tex, nullptr, &rtv)) || !rtv) {
            dbgReason = "CreateRTV"; Shutdown(); return false;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = td.Format;
        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MipLevels = 1;

        if (FAILED(device->CreateShaderResourceView(tex, &sd, &srv)) || !srv) {
            dbgReason = "CreateSRV"; Shutdown(); return false;
        }

        w = tw;
        h = th;
        return true;
    }

    inline bool Pass(ImDrawList* list, int tw, int th) {
        if (!list || list->VtxBuffer.Size == 0) { dbgReason = "empty list"; ++dbgFail; return false; }
        if (!sceneTarget) { dbgReason = "no scene target"; ++dbgFail; return false; }
        if (!Ensure(tw, th)) { ++dbgFail; return false; }
        if (!rtv || !srv) { dbgReason = "no views"; ++dbgFail; return false; }

        dbgVerts = list->VtxBuffer.Size;

        ImDrawData dd;
        dd.DisplayPos = ImVec2(0.0f, 0.0f);
        dd.DisplaySize = ImVec2(static_cast<float>(tw), static_cast<float>(th));
        dd.FramebufferScale = ImVec2(1.0f, 1.0f);
        dd.AddDrawList(list);

        const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        context->OMSetRenderTargets(1, &rtv, nullptr);
        context->ClearRenderTargetView(rtv, clear);
        ImGui_ImplDX11_RenderDrawData(&dd);
        context->OMSetRenderTargets(1, &sceneTarget, nullptr);

        dbgReason = "ok";
        ++dbgOk;
        return true;
    }
}