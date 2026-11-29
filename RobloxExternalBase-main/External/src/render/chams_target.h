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

    inline bool Ensure(int tw, int th) {
        if (!device || !context) return false;
        if (rtv && srv && tw == w && th == h) return true;

        if (rtv) { rtv->Release(); rtv = nullptr; }
        if (srv) { srv->Release(); srv = nullptr; }
        if (tex) { tex->Release(); tex = nullptr; }

        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(tw);
        td.Height = static_cast<UINT>(th);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

        if (FAILED(device->CreateTexture2D(&td, nullptr, &tex)) || !tex) return false;
        if (FAILED(device->CreateRenderTargetView(tex, nullptr, &rtv)) || !rtv) return false;
        if (FAILED(device->CreateShaderResourceView(tex, nullptr, &srv)) || !srv) return false;

        w = tw;
        h = th;
        return true;
    }

    inline bool Pass(ImDrawList* list, int tw, int th) {
        if (!list || list->VtxBuffer.Size == 0) return false;
        if (!Ensure(tw, th)) return false;

        const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        context->OMSetRenderTargets(1, &rtv, nullptr);
        context->ClearRenderTargetView(rtv, clear);

        ImDrawData dd{};
        dd.Valid = true;
        dd.DisplayPos = ImVec2(0.0f, 0.0f);
        dd.DisplaySize = ImVec2(static_cast<float>(tw), static_cast<float>(th));
        dd.FramebufferScale = ImVec2(1.0f, 1.0f);
        dd.AddDrawList(list);
        dd.TotalVtxCount = list->VtxBuffer.Size;
        dd.TotalIdxCount = list->IdxBuffer.Size;

        ImGui_ImplDX11_RenderDrawData(&dd);

        if (sceneTarget) context->OMSetRenderTargets(1, &sceneTarget, nullptr);
        return true;
    }
}