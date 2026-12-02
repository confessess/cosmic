#pragma once
#include <Windows.h>
#include <windowsx.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <dcomp.h>
#include <atomic>
#include <algorithm>
#include <cstdio>
#include "../../ext/imgui/imgui.h"
#include "../../ext/imgui/imgui_impl_win32.h"
#include "../../ext/imgui/imgui_impl_dx11.h"
#include "../ui/menu_skin.h"
#include "../../src/core/config/config.h"
#include "../../src/core/config/apply.h"
#include "../../src/core/config/whitelist.h"
#include "../../src/core/features/aimbot/aimbot.h"
#include "../../src/core/features/local/fly.h"
#include "../../src/core/features/test/test.h"
#include "../../src/core/features/visuals/preview.h"
#include "../../src/core/variables/variables.h"
#include "../../src/core/globals/globals.h"
#include "../../src/core/cache/cache.h"
#include "../../src/core/features/visuals/visuals.h"
#include "../../src/memory/memory.h"
#include "../../src/sdk/offsets.h"
#include "../../src/sdk/offsets_remote.h"
#include "../../src/sdk/structs.h"
#include "../../src/sdk/humanoid_read.h"
#include "../../src/sdk/w2s.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "dcomp.lib")

#include "chams_target.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace overlay_hit {
    inline RECT menuRect{};
    inline bool menuOpen = false;
}

inline std::atomic<float> g_wheelAccum{ 0.0f };

// false: the layered window that is known to work. true: composition swap
// chain, one less compositor hop, but it has to succeed on your machine first
inline constexpr bool kUseComposition = false;

inline ImU32 GoldU(float a) { return ImGui::ColorConvertFloat4ToU32(ImVec4(0.85f, 0.68f, 0.30f, a)); }

LRESULT CALLBACK OverlayWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_INPUT) {
        RAWINPUT raw{};
        UINT size = sizeof(raw);
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &raw, &size,
            sizeof(RAWINPUTHEADER)) == size) {
            if (raw.header.dwType == RIM_TYPEMOUSE) {
                if (raw.data.mouse.usButtonFlags & RI_MOUSE_WHEEL) {
                    const float delta =
                        static_cast<float>(static_cast<short>(raw.data.mouse.usButtonData)) / WHEEL_DELTA;
                    g_wheelAccum.store(g_wheelAccum.load() + delta);
                }
            }
        }
        return DefWindowProc(hWnd, msg, wParam, lParam);
    }

    if (msg == WM_NCHITTEST) {
        if (!overlay_hit::menuOpen) return HTTRANSPARENT;

        POINT p{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        ScreenToClient(hWnd, &p);
        if (preview_hit::active && PtInRect(&preview_hit::rect, p)) return HTCLIENT;
        return PtInRect(&overlay_hit::menuRect, p) ? HTCLIENT : HTTRANSPARENT;
    }

    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProc(hWnd, msg, wParam, lParam);
}

inline void Panic()
{
    variables::Local::speedEnabled = false;
    variables::Local::jumpEnabled = false;
    variables::Local::desyncEnabled = false;
    variables::Local::flyEnabled = false;
    variables::Exploits::animation_changer = false;
    variables::ESP::enabled = false;
    variables::Aimbot::enabled = false;
    Test::cfg.hitbox = false;
    Skin::killswitch = true;

    Aimbot::Stop();

    if (auto* c = Config::Live()) {
        c->armed = false;
        Config::Save(*c);
    }

    if (memory) {
        auto ch = Globals::localPlayer.GetModelRef();
        auto hum = ch.Addr != 0 ? ch.FindChildByClass("Humanoid") : RBX::RbxInstance(0);
        if (hum.Addr != 0) {
            memory->write<float>(hum.Addr + Offsets::Humanoid::Walkspeed, 16.0f);
            memory->write<float>(hum.Addr + Offsets::Humanoid::JumpPower, 50.0f);
        }
    }

    Sleep(120);
    ExitProcess(0);
}

class OverlayWindow {
private:
    HWND windowHandle;
    WNDCLASSEXW windowClass;

    ID3D11Device* d3dDevice;
    ID3D11DeviceContext* d3dContext;
    IDXGISwapChain1* swapChain;
    ID3D11RenderTargetView* renderTarget;

    IDCompositionDevice* compDevice;
    IDCompositionTarget* compTarget;
    IDCompositionVisual* compVisual;
    bool tearing = false;

    int clientX = 0, clientY = 0, clientW = 0, clientH = 0;
    bool affinityOn = false;
    bool lastActive = false;

    bool BindBackBuffer() {
        if (!swapChain || !d3dDevice) return false;

        ID3D11Texture2D* backBuffer = nullptr;
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer))) || !backBuffer) return false;

        const HRESULT hr = d3dDevice->CreateRenderTargetView(backBuffer, nullptr, &renderTarget);
        backBuffer->Release();
        return SUCCEEDED(hr);
    }

    bool SetupComposition(HWND hwnd, int w, int h) {
        IDXGIDevice* dxgiDevice = nullptr;
        if (FAILED(d3dDevice->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDevice)) || !dxgiDevice)
            return false;

        IDXGIAdapter* adapter = nullptr;
        dxgiDevice->GetAdapter(&adapter);

        IDXGIFactory2* factory = nullptr;
        if (adapter) {
            adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory);
            adapter->Release();
        }

        bool ok = false;

        if (factory) {
            DXGI_SWAP_CHAIN_DESC1 sd{};
            sd.Width = static_cast<UINT>(w);
            sd.Height = static_cast<UINT>(h);
            sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            sd.SampleDesc.Count = 1;
            sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sd.BufferCount = 2;
            sd.Scaling = DXGI_SCALING_STRETCH;
            sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
            sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;

            ok = SUCCEEDED(factory->CreateSwapChainForComposition(d3dDevice, &sd, nullptr, &swapChain))
                && swapChain != nullptr;

            if (ok) {
                tearing = true;
            }
            else {
                sd.Flags = 0;
                ok = SUCCEEDED(factory->CreateSwapChainForComposition(d3dDevice, &sd, nullptr, &swapChain))
                    && swapChain != nullptr;
            }

            factory->Release();
        }

        if (ok) {
            IDCompositionDevice* comp = nullptr;
            if (SUCCEEDED(DCompositionCreateDevice(dxgiDevice, __uuidof(IDCompositionDevice), (void**)&comp)) && comp) {
                compDevice = comp;

                if (!(SUCCEEDED(compDevice->CreateTargetForHwnd(hwnd, TRUE, &compTarget)) &&
                    SUCCEEDED(compDevice->CreateVisual(&compVisual)) &&
                    SUCCEEDED(compVisual->SetContent(swapChain)) &&
                    SUCCEEDED(compTarget->SetRoot(compVisual)) &&
                    SUCCEEDED(compDevice->Commit())))
                {
                    ok = false;
                }
            }
            else {
                ok = false;
            }
        }

        dxgiDevice->Release();

        if (!ok) {
            if (compVisual) { compVisual->Release(); compVisual = nullptr; }
            if (compTarget) { compTarget->Release(); compTarget = nullptr; }
            if (compDevice) { compDevice->Release(); compDevice = nullptr; }
            if (swapChain) { swapChain->Release(); swapChain = nullptr; }
            tearing = false;
        }

        return ok;
    }

    void CreateHwndChain(HWND hwnd, int w, int h) {
        IDXGIDevice* dxgiDevice = nullptr;
        IDXGIAdapter* adapter = nullptr;
        IDXGIFactory2* factory = nullptr;

        if (SUCCEEDED(d3dDevice->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDevice)) && dxgiDevice) {
            dxgiDevice->GetAdapter(&adapter);
            if (adapter) {
                adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory);
                adapter->Release();
            }
            dxgiDevice->Release();
        }

        if (factory) {
            DXGI_SWAP_CHAIN_DESC1 sd{};
            sd.Width = static_cast<UINT>(w);
            sd.Height = static_cast<UINT>(h);
            sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            sd.SampleDesc.Count = 1;
            sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sd.BufferCount = 1;
            sd.Scaling = DXGI_SCALING_STRETCH;
            sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            sd.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;

            factory->CreateSwapChainForHwnd(d3dDevice, hwnd, &sd, nullptr, nullptr, &swapChain);
            factory->Release();
        }
    }

    void SetupSurfaces(HWND hwnd, int w, int h) {
        if (kUseComposition) {
            LONG ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
            SetWindowLongW(hwnd, GWL_EXSTYLE, (ex & ~WS_EX_LAYERED) | WS_EX_NOREDIRECTIONBITMAP);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

            if (SetupComposition(hwnd, w, h) && BindBackBuffer()) {
                printf("[*] composition path\n");
                return;
            }

            if (compVisual) { compVisual->Release(); compVisual = nullptr; }
            if (compTarget) { compTarget->Release(); compTarget = nullptr; }
            if (compDevice) { compDevice->Release(); compDevice = nullptr; }
            if (swapChain) { swapChain->Release(); swapChain = nullptr; }
            tearing = false;

            ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
            SetWindowLongW(hwnd, GWL_EXSTYLE, (ex & ~WS_EX_NOREDIRECTIONBITMAP) | WS_EX_LAYERED);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

            SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);

            MARGINS margins = { -1, -1, -1, -1 };
            DwmExtendFrameIntoClientArea(hwnd, &margins);
        }

        CreateHwndChain(hwnd, w, h);

        if (!BindBackBuffer()) printf("[!] layered chain produced no back buffer\n");
        else printf("[*] layered path\n");
    }

    void SetupD3D11(HWND hwnd, int w, int h) {
        D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
        D3D_FEATURE_LEVEL obtained{};

        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2, D3D11_SDK_VERSION,
            &d3dDevice, &obtained, &d3dContext);

        if (FAILED(hr)) {
            D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2, D3D11_SDK_VERSION,
                &d3dDevice, &obtained, &d3dContext);
        }

        if (!d3dDevice || !d3dContext) {
            printf("[!] d3d11 device creation failed\n");
            return;
        }

        // default is three queued frames. one is the difference between
        // responsive and behind, and it works on either surface
        IDXGIDevice1* dxgiDevice1 = nullptr;
        if (SUCCEEDED(d3dDevice->QueryInterface(__uuidof(IDXGIDevice1), (void**)&dxgiDevice1)) && dxgiDevice1) {
            dxgiDevice1->SetMaximumFrameLatency(1);
            dxgiDevice1->Release();
        }

        // the offscreen union pass needs the device to make its own targets
        Chams::device = d3dDevice;
        Chams::context = d3dContext;

        SetupSurfaces(hwnd, w, h);
    }

    void ResizeSwapChain(int w, int h) {
        if (!swapChain || !d3dContext) return;

        if (renderTarget) { renderTarget->Release(); renderTarget = nullptr; }
        d3dContext->OMSetRenderTargets(0, nullptr, nullptr);

        if (FAILED(swapChain->ResizeBuffers(0, static_cast<UINT>(w), static_cast<UINT>(h),
            DXGI_FORMAT_UNKNOWN, 0))) {
            CleanupD3D11();
            SetupD3D11(windowHandle, w, h);
            return;
        }

        BindBackBuffer();

        if (compVisual && swapChain && compDevice) {
            compVisual->SetContent(swapChain);
            compDevice->Commit();
        }
    }

    void CleanupD3D11() {
        Chams::sceneTarget = nullptr;
        Chams::Shutdown();
        Chams::context = nullptr;
        Chams::device = nullptr;

        if (renderTarget) { renderTarget->Release(); renderTarget = nullptr; }
        if (compVisual) { compVisual->Release(); compVisual = nullptr; }
        if (compTarget) { compTarget->Release(); compTarget = nullptr; }
        if (compDevice) { compDevice->Release(); compDevice = nullptr; }
        if (swapChain) { swapChain->Release(); swapChain = nullptr; }
        if (d3dContext) { d3dContext->Release(); d3dContext = nullptr; }
        if (d3dDevice) { d3dDevice->Release(); d3dDevice = nullptr; }
    }

    void ApplyStyle()
    {
        ImGuiStyle& s = ImGui::GetStyle();

        s.WindowPadding = ImVec2(14, 12);
        s.FramePadding = ImVec2(8, 4);
        s.ItemSpacing = ImVec2(8, 6);
        s.ItemInnerSpacing = ImVec2(6, 4);
        s.ScrollbarSize = 8;
        s.CellPadding = ImVec2(9, 3);

        s.WindowRounding = 10.0f;
        s.ChildRounding = 8.0f;
        s.FrameRounding = 5.0f;
        s.PopupRounding = 8.0f;
        s.GrabRounding = 5.0f;
        s.ScrollbarRounding = 8.0f;
        s.TabRounding = 6.0f;

        s.WindowBorderSize = 0.0f;
        s.ChildBorderSize = 0.0f;
        s.FrameBorderSize = 0.0f;
        s.PopupBorderSize = 1.0f;

        const ImVec4 white(1.0f, 1.0f, 1.0f, 1.0f);
        const ImVec4 gold(0.85f, 0.68f, 0.30f, 1.0f);

        ImVec4* c = s.Colors;
        c[ImGuiCol_WindowBg] = ImVec4(0.010f, 0.010f, 0.010f, 1.0f);
        c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_PopupBg] = ImVec4(0.030f, 0.030f, 0.030f, 1.0f);
        c[ImGuiCol_Border] = ImVec4(gold.x, gold.y, gold.z, 0.18f);
        c[ImGuiCol_Text] = white;
        c[ImGuiCol_TextDisabled] = ImVec4(white.x, white.y, white.z, 0.38f);

        c[ImGuiCol_TitleBg] = ImVec4(0.010f, 0.010f, 0.010f, 1.0f);
        c[ImGuiCol_TitleBgActive] = ImVec4(0.010f, 0.010f, 0.010f, 1.0f);
        c[ImGuiCol_TitleBgCollapsed] = ImVec4(0.010f, 0.010f, 0.010f, 1.0f);

        c[ImGuiCol_FrameBg] = ImVec4(gold.x, gold.y, gold.z, 0.06f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(gold.x, gold.y, gold.z, 0.11f);
        c[ImGuiCol_FrameBgActive] = ImVec4(gold.x, gold.y, gold.z, 0.16f);

        c[ImGuiCol_Button] = ImVec4(gold.x, gold.y, gold.z, 0.09f);
        c[ImGuiCol_ButtonHovered] = ImVec4(gold.x, gold.y, gold.z, 0.17f);
        c[ImGuiCol_ButtonActive] = ImVec4(gold.x, gold.y, gold.z, 0.25f);

        c[ImGuiCol_Header] = ImVec4(gold.x, gold.y, gold.z, 0.07f);
        c[ImGuiCol_HeaderHovered] = ImVec4(gold.x, gold.y, gold.z, 0.14f);
        c[ImGuiCol_HeaderActive] = ImVec4(gold.x, gold.y, gold.z, 0.20f);

        c[ImGuiCol_CheckMark] = gold;
        c[ImGuiCol_SliderGrab] = gold;
        c[ImGuiCol_SliderGrabActive] = ImVec4(1.0f, 0.88f, 0.58f, 1.0f);
        c[ImGuiCol_Separator] = ImVec4(gold.x, gold.y, gold.z, 0.14f);

        c[ImGuiCol_Tab] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_TabHovered] = ImVec4(gold.x, gold.y, gold.z, 0.14f);
        c[ImGuiCol_TabSelected] = ImVec4(gold.x, gold.y, gold.z, 0.20f);

        c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_ScrollbarGrab] = ImVec4(gold.x, gold.y, gold.z, 0.20f);
        c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(gold.x, gold.y, gold.z, 0.32f);
        c[ImGuiCol_ScrollbarGrabActive] = gold;
    }

public:
    OverlayWindow() : windowHandle(nullptr), d3dDevice(nullptr), d3dContext(nullptr),
        swapChain(nullptr), renderTarget(nullptr), compDevice(nullptr),
        compTarget(nullptr), compVisual(nullptr) {
        ZeroMemory(&windowClass, sizeof(windowClass));
    }

    bool Initialize() {
        windowClass.cbSize = sizeof(WNDCLASSEXW);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = OverlayWndProc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = L"Roblox External";

        if (!RegisterClassExW(&windowClass)) {
            printf("[!] RegisterClassExW failed %lu\n", GetLastError());
            return false;
        }

        const int screenW = GetSystemMetrics(SM_CXSCREEN);
        const int screenH = GetSystemMetrics(SM_CYSCREEN);

        windowHandle = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            windowClass.lpszClassName, L"Roblox External",
            WS_POPUP, 0, 0, screenW, screenH,
            nullptr, nullptr, windowClass.hInstance, nullptr
        );

        if (!windowHandle) {
            printf("[!] CreateWindowExW failed %lu\n", GetLastError());
            return false;
        }

        SetLayeredWindowAttributes(windowHandle, RGB(0, 0, 0), 255, LWA_ALPHA);

        MARGINS margins = { -1, -1, -1, -1 };
        DwmExtendFrameIntoClientArea(windowHandle, &margins);

        ShowWindow(windowHandle, SW_SHOWNA);
        UpdateWindow(windowHandle);

        SetWindowDisplayAffinity(windowHandle, WDA_NONE);
        affinityOn = false;

        SetupD3D11(windowHandle, screenW, screenH);

        RAWINPUTDEVICE rid{};
        rid.usUsagePage = 0x01;
        rid.usUsage = 0x02;
        rid.dwFlags = RIDEV_INPUTSINK;
        rid.hwndTarget = windowHandle;
        RegisterRawInputDevices(&rid, 1, sizeof(rid));

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();

        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;

        ImFontConfig cfg;
        cfg.OversampleH = 2;
        cfg.OversampleV = 2;
        cfg.PixelSnapH = true;

        ImFont* body = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 16.0f, &cfg);
        if (!body) io.Fonts->AddFontDefault();
        io.FontDefault = body;

        ApplyStyle();
        ImGui_ImplWin32_Init(windowHandle);
        ImGui_ImplDX11_Init(d3dDevice, d3dContext);

        return true;
    }

    void BeginFrame() {
        MSG msg;
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }

        HWND game = FindWindowW(nullptr, L"Roblox");
        const bool active = game && GetForegroundWindow() == game;

        if (active != lastActive) {
            lastActive = active;
            printf("[ovl] active=%d hwnd=%p vis=%d\n", active ? 1 : 0,
                (void*)windowHandle, IsWindowVisible(windowHandle) ? 1 : 0);
        }

        if (!active) {
            overlay_hit::menuRect = {};
            if (IsWindowVisible(windowHandle)) ShowWindow(windowHandle, SW_HIDE);
        }
        else {
            if (!IsWindowVisible(windowHandle)) ShowWindow(windowHandle, SW_SHOWNA);

            RECT cr{};
            if (GetClientRect(game, &cr)) {
                POINT tl{ cr.left, cr.top };
                ClientToScreen(game, &tl);

                const int w = cr.right - cr.left;
                const int h = cr.bottom - cr.top;

                if (w > 0 && h > 0 &&
                    (w != clientW || h != clientH || tl.x != clientX || tl.y != clientY)) {
                    SetWindowPos(windowHandle, HWND_TOPMOST, tl.x, tl.y, w, h, SWP_NOACTIVATE);
                    ResizeSwapChain(w, h);
                    clientX = tl.x; clientY = tl.y; clientW = w; clientH = h;
                }
            }
        }

        // republished every frame so the chams pass never holds a dead view
        Chams::sceneTarget = renderTarget;

        overlay_hit::menuOpen = variables::menuOpen && active;

        if (variables::Misc::streamProof != affinityOn) {
            affinityOn = variables::Misc::streamProof;
            SetWindowDisplayAffinity(windowHandle, affinityOn ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();

        {
            ImGuiIO& io = ImGui::GetIO();

            POINT p{};
            GetCursorPos(&p);
            ScreenToClient(windowHandle, &p);
            io.AddMousePosEvent(static_cast<float>(p.x), static_cast<float>(p.y));

            io.AddMouseButtonEvent(0, (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
            io.AddMouseButtonEvent(1, (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0);
            io.AddMouseButtonEvent(2, (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0);

            const float wheel = g_wheelAccum.exchange(0.0f);
            if (wheel != 0.0f) io.AddMouseWheelEvent(0.0f, wheel);
        }

        ImGui::NewFrame();
    }

    void RenderMenu() {
        if (!variables::menuOpen || !overlay_hit::menuOpen) return;

        variables::selectedTab = -1;

        ImGui::SetNextWindowSize(ImVec2(780.0f, 440.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(120.0f, 90.0f), ImGuiCond_FirstUseEver);

        ImGui::Begin("cosmic##menu", &variables::menuOpen, ImGuiWindowFlags_NoCollapse);

        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        overlay_hit::menuRect = {
            static_cast<LONG>(wp.x), static_cast<LONG>(wp.y),
            static_cast<LONG>(wp.x + ws.x), static_cast<LONG>(wp.y + ws.y)
        };

        ImDrawList* dl = ImGui::GetWindowDrawList();

        const float titleH = ImGui::GetFrameHeight();
        dl->AddRectFilledMultiColor(ImVec2(wp.x + 10.0f, wp.y + titleH), ImVec2(wp.x + ws.x - 10.0f, wp.y + titleH + 1.0f),
            GoldU(0.015f), GoldU(0.36f), GoldU(0.10f), GoldU(0.015f));
        dl->AddRect(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), GoldU(0.18f), 10.0f, 0, 1.0f);

        auto Section = [](const char* text) {
            ImGui::Dummy(ImVec2(0, 7));
            ImGui::SeparatorText(text);
            };

        if (ImGui::BeginTabBar("##tabs")) {

            if (ImGui::BeginTabItem("Aim")) {
                if (ImGui::BeginTable("##aim", 2, ImGuiTableFlags_SizingStretchSame)) {
                    ImGui::TableNextColumn();
                    Section("Aimbot");
                    ImGui::Checkbox("Enable aimbot", &variables::Aimbot::enabled);
                    ImGui::Checkbox("Show FOV", &variables::Aimbot::showFOV);
                    ImGui::Checkbox("Sticky aim", &Aimbot::stickyAim);
                    ImGui::Checkbox("Unlock on kill", &Aimbot::unlockOnKill);

                    Section("Tuning");
                    ImGui::SetNextItemWidth(-1);
                    ImGui::SliderFloat("##fov", &variables::Aimbot::fovRadius, 10.0f, 500.0f, "FOV  %.0f");

                    ImGui::Checkbox("Smoothing", &Aimbot::smoothingOn);
                    if (Aimbot::smoothingOn) {
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##smooth", &variables::Aimbot::smoothing, 0.0f, 20.0f, "Smoothing  %.1f");
                    }
                    else {
                        ImGui::TextDisabled("smoothing  instant");
                    }

                    Section("Output");
                    {
                        const char* outputs[] = { "Mouse (SendInput)", "Camera (rotation write)" };
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##output", &variables::Aimbot::aimMethod, outputs, 2);
                        if (variables::Aimbot::aimMethod == 1) {
                            ImGui::Checkbox("Force scriptable camera", &variables::Aimbot::cameraScriptable);
                            ImGui::Checkbox("Flip direction", &variables::Aimbot::camFlip);
                            if (Globals::camera.Addr != 0) {
                                const uintptr_t c = Globals::camera.Addr;
                                for (uintptr_t o = 0x100; o <= 0x1b0; o += 4) {
                                    const int v = memory->read<int>(c + o);
                                    if (v >= 0 && v <= 15)
                                        ImGui::TextDisabled("%03x = %d", static_cast<unsigned>(o), v);
                                }
                            }
                            ImGui::TextDisabled("off only if a game breaks");
                        }
                        else {
                            ImGui::TextDisabled("smoothing = divisor");
                        }
                    }

                    Section("Prediction");
                    ImGui::Checkbox("Enable prediction", &Aimbot::prediction);
                    if (Aimbot::prediction) {
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##predms", &Aimbot::predictionMs, 0.0f, 200.0f, "Lead  %.0f ms");
                        ImGui::SetNextItemWidth(-1);
                        if (ImGui::BeginCombo("##predcurve", Aimbot::CurveName(Aimbot::predictionCurve))) {
                            for (int i = 0; i < 7; ++i) {
                                if (ImGui::Selectable(Aimbot::CurveName(i), i == Aimbot::predictionCurve))
                                    Aimbot::predictionCurve = i;
                            }
                            ImGui::EndCombo();
                        }
                        ImGui::TextDisabled("lead scales with distance");
                    }

                    Section("Trigger bot");
                    ImGui::Checkbox("Enable trigger", &Aimbot::trigOn);
                    if (Aimbot::trigOn) {
                        const char* modes[] = { "Hold LMB", "Always", "On key" };
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##trigmode", &Aimbot::trigMode, modes, 3);
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##trigdelay", &Aimbot::trigDelay, 0.0f, 1000.0f, "Delay  %.0f ms");
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##trigfov", &Aimbot::trigFov, 2.0f, 300.0f, "Radius  %.0f px");
                        ImGui::Checkbox("Trigger team check", &Aimbot::trigTeamCheck);
                        if (Aimbot::trigMode == 2) {
                            static const char* kn[] = { "E", "Q", "F", "C", "X", "R", "T", "G", "V", "B" };
                            static const int kc[] = { 'E', 'Q', 'F', 'C', 'X', 'R', 'T', 'G', 'V', 'B' };
                            int sel = 0;
                            for (int i = 0; i < IM_ARRAYSIZE(kc); ++i) if (kc[i] == Aimbot::trigKey) { sel = i; break; }
                            ImGui::SetNextItemWidth(-1);
                            if (ImGui::Combo("##trigkey", &sel, kn, IM_ARRAYSIZE(kn)))
                                Aimbot::trigKey = kc[sel];
                        }
                    }

                    ImGui::TableNextColumn();
                    Section("Target");
                    const char* targets[] = { "Head", "HumanoidRootPart", "Closest" };
                    ImGui::SetNextItemWidth(-1);
                    ImGui::Combo("##bone", &variables::Aimbot::aimTarget, targets, 3);

                    const char* methods[] = { "Closest to cursor", "Closest by distance", "FOV centre" };
                    ImGui::SetNextItemWidth(-1);
                    ImGui::Combo("##method", &Aimbot::targetMethod, methods, 3);

                    Section("Checks");
                    ImGui::Checkbox("Team check", &variables::teamCheck);
                    ImGui::Checkbox("Dead check", &Aimbot::deadCheck);

                    Section("Hitbox");
                    ImGui::Checkbox("Resize target hitboxes", &Test::cfg.hitbox);
                    if (Test::cfg.hitbox) {
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##hbs", &Test::cfg.hitboxScale, 1.0f, 6.0f, "Scale  %.2f");
                        ImGui::TextDisabled("head + root, restored on uncheck");
                    }

                    Section("Keybind");
                    {
                        static const char* names[] = {
                            "None", "LMB", "RMB", "MMB", "X1", "X2", "Backspace", "Tab", "Enter",
                            "Shift", "Ctrl", "Alt", "CapsLock", "Space", "Left", "Up", "Right", "Down"
                        };
                        static const int codes[] = {
                            0, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2, VK_BACK, VK_TAB, VK_RETURN,
                            VK_SHIFT, VK_CONTROL, VK_MENU, VK_CAPITAL, VK_SPACE, VK_LEFT, VK_UP, VK_RIGHT, VK_DOWN
                        };

                        if (variables::waitingForKey && variables::keyToRebind == &variables::Aimbot::aimbotKey) {
                            ImGui::Button("press any key", ImVec2(-1, 0));

                            if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
                                variables::waitingForKey = false;
                                variables::keyToRebind = nullptr;
                                Sleep(150);
                            }
                            else {
                                for (int vk = 1; vk <= 254; ++vk) {
                                    if (vk == VK_ESCAPE) continue;
                                    if (GetAsyncKeyState(vk) & 0x8000) {
                                        variables::Aimbot::aimbotKey = vk;
                                        variables::waitingForKey = false;
                                        variables::keyToRebind = nullptr;
                                        Sleep(150);
                                        break;
                                    }
                                }
                            }
                        }
                        else {
                            int sel = 0;
                            for (int i = 0; i < IM_ARRAYSIZE(codes); ++i)
                                if (codes[i] == variables::Aimbot::aimbotKey) { sel = i; break; }

                            ImGui::SetNextItemWidth(-1);
                            if (ImGui::Combo("##key", &sel, names, IM_ARRAYSIZE(names))) {
                                variables::Aimbot::aimbotKey = codes[sel];
                            }
                            if (ImGui::Button("Bind from keyboard", ImVec2(-1, 0))) {
                                variables::waitingForKey = true;
                                variables::keyToRebind = &variables::Aimbot::aimbotKey;
                            }
                        }
                    }

                    Section("Whitelist");
                    ImGui::Checkbox("Ignore whitelist", &Whitelist::ignore);
                    {
                        int wlCount = 0;
                        for (auto& plr : PlayerCache::players)
                            if (plr.isValid) ++wlCount;

                        char wlPreview[64];
                        snprintf(wlPreview, sizeof(wlPreview), "players  (%d)", wlCount);

                        ImGui::SetNextItemWidth(-1);
                        if (ImGui::BeginCombo("##wladd", wlPreview, ImGuiComboFlags_HeightLarge)) {
                            int listed = 0;
                            for (auto& plr : PlayerCache::players) {
                                if (!plr.isValid) continue;
                                ++listed;

                                const bool on = Whitelist::Contains(plr.name);
                                ImGui::PushID(listed);
                                if (ImGui::Selectable(plr.name.c_str(), on)) {
                                    if (on) {
                                        for (size_t i = 0; i < Whitelist::names.size(); ++i)
                                            if (Whitelist::names[i] == plr.name) { Whitelist::Remove(i); break; }
                                    }
                                    else {
                                        Whitelist::Add(plr.name.c_str());
                                    }
                                }
                                ImGui::PopID();
                            }
                            if (listed == 0) ImGui::TextDisabled("no players");
                            ImGui::EndCombo();
                        }
                    }
                    if (Whitelist::names.empty()) {
                        ImGui::TextDisabled("empty");
                    }
                    else {
                        int removeAt = -1;
                        for (int i = 0; i < static_cast<int>(Whitelist::names.size()); ++i) {
                            ImGui::PushID(i);
                            ImGui::TextDisabled("%s", Whitelist::names[i].c_str());
                            ImGui::SameLine(ImGui::GetContentRegionAvail().x - 18.0f);
                            if (ImGui::SmallButton("x")) removeAt = i;
                            ImGui::PopID();
                        }
                        if (removeAt >= 0) Whitelist::Remove(static_cast<size_t>(removeAt));
                    }

                    ImGui::EndTable();
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("ESP")) {
                variables::selectedTab = 1;

                if (ImGui::BeginTable("##esp", 2, ImGuiTableFlags_SizingStretchSame)) {
                    ImGui::TableNextColumn();
                    Section("Draw");
                    if (ImGui::Checkbox("Enable ESP", &variables::ESP::enabled)) Config::SyncMask();
                    if (ImGui::Checkbox("Boxes", &variables::ESP::boxes)) Config::SyncMask();
                    if (variables::ESP::boxes) {
                        const char* styles[] = { "Outline", "Corners", "3D boxes" };
                        ImGui::SetNextItemWidth(-1);
                        if (ImGui::Combo("##boxstyle", &variables::ESP::boxStyle, styles, 3)) Config::SyncMask();
                    }
                    if (ImGui::Checkbox("Head dot", &variables::ESP::headDot)) Config::SyncMask();
                    if (ImGui::Checkbox("Names", &variables::ESP::names)) Config::SyncMask();
                    if (ImGui::Checkbox("Distance", &variables::ESP::distance)) Config::SyncMask();
                    if (ImGui::Checkbox("Health bar", &variables::ESP::healthBar)) Config::SyncMask();
                    if (ImGui::Checkbox("Chams", &variables::ESP::chams)) Config::SyncMask();
                    if (ImGui::Checkbox("Dead check", &variables::ESP::deadCheck)) Config::SyncMask();
                    ImGui::Checkbox("Team check", &variables::teamCheck);

                    ImGui::TableNextColumn();
                    Section("Skeleton");
                    if (ImGui::Checkbox("Skeleton", &variables::ESP::skeleton)) Config::SyncMask();
                    if (variables::ESP::skeleton) {
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##skelT", &variables::ESP::skeletonThickness, 0.5f, 5.0f, "Thickness  %.1f");
                        ImGui::Checkbox("Outline##skel", &variables::ESP::skeletonOutline);
                    }

                    Section("Snaplines");
                    if (ImGui::Checkbox("Snaplines", &variables::ESP::snaplines)) Config::SyncMask();
                    if (variables::ESP::snaplines) {
                        const char* origins[] = { "Cursor", "Center", "Top", "Bottom", "Local head", "Local HRP" };
                        const char* dests[] = { "Head", "HumanoidRootPart", "Closest part" };
                        const char* styles[] = { "Straight", "Curved", "Dashed" };

                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##orig", &variables::ESP::snaplinesOrigin, origins, IM_ARRAYSIZE(origins));
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##dest", &variables::ESP::snaplinesDestination, dests, IM_ARRAYSIZE(dests));
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##style", &variables::ESP::snaplinesStyle, styles, IM_ARRAYSIZE(styles));
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##snapT", &variables::ESP::snaplinesThickness, 0.5f, 5.0f, "Thickness  %.1f");
                        ImGui::Checkbox("Outline##snap", &variables::ESP::snaplinesOutline);
                    }
                    ImGui::EndTable();
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Movement")) {
                auto localCharacter = Globals::localPlayer.GetModelRef();
                auto humanoid = localCharacter.Addr != 0 ? localCharacter.FindChildByClass("Humanoid") : RBX::RbxInstance(0);

                if (ImGui::BeginTable("##move", 2, ImGuiTableFlags_SizingStretchSame)) {
                    ImGui::TableNextColumn();
                    Section("Speed");
                    if (ImGui::Checkbox("WalkSpeed", &variables::Local::speedEnabled)) Config::SyncMask();
                    ImGui::SetNextItemWidth(-1);
                    ImGui::SliderFloat("##ws", &variables::Local::walkSpeed, 16.0f, 200.0f, "Speed  %.0f");
                    if (humanoid.Addr != 0) {
                        ImGui::TextDisabled("current  %.2f", RBX::GetWalkSpeed(humanoid));
                    }
                    else ImGui::TextDisabled("current  n/a");

                    ImGui::TableNextColumn();
                    Section("Jump");
                    if (ImGui::Checkbox("JumpPower", &variables::Local::jumpEnabled)) Config::SyncMask();
                    ImGui::SetNextItemWidth(-1);
                    ImGui::SliderFloat("##jp", &variables::Local::jumpPower, 50.0f, 200.0f, "Jump  %.0f");
                    if (humanoid.Addr != 0) {
                        ImGui::TextDisabled("current  %.2f", RBX::GetJumpPower(humanoid));
                    }
                    else ImGui::TextDisabled("current  n/a");

                    ImGui::TableNextColumn();
                    Section("State");
                    if (ImGui::Checkbox("Desync", &variables::Local::desyncEnabled)) Config::SyncMask();

                    Section("Fly");
                    ImGui::Checkbox("Enable fly", &variables::Local::flyEnabled);

                    if (variables::Local::flyEnabled) {
                        const char* flyModes[] = { "Velocity", "CFrame", "Tween", "Anchored" };
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##flymode", &variables::Local::flyMode, flyModes, 4);

                        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 62.0f);
                        ImGui::SliderFloat("##flyspeed", &variables::Local::flySpeed, 1.0f, 500.0f, "Speed  %.0f");

                        ImGui::SameLine(0, 6);
                        ImGui::SetNextItemWidth(-1);
                        ImGui::InputFloat("##flyspeedin", &variables::Local::flySpeed, 0.0f, 0.0f, "%.0f",
                            ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_AutoSelectAll);

                        if (variables::Local::flySpeed < 0.5f) variables::Local::flySpeed = 0.5f;

                        ImGui::Checkbox("Flip forward", &variables::Local::flyFlip);
                        ImGui::TextDisabled("WASD move  space up  ctrl down");
                    }

                    ImGui::TableNextColumn();
                    Section("Info");
                    ImGui::TextDisabled("velocity  collides");
                    ImGui::TextDisabled("cframe  instant, clips");
                    ImGui::TextDisabled("tween  eased, clips");
                    ImGui::TextDisabled("anchored  rigid, clips");
                    ImGui::EndTable();
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Misc")) {
                if (ImGui::BeginTable("##misc", 2, ImGuiTableFlags_SizingStretchSame)) {
                    ImGui::TableNextColumn();
                    Section("Match");
                    ImGui::Checkbox("Team check", &variables::teamCheck);

                    Section("Animation changer");
                    ImGui::Checkbox("Enabled", &variables::Exploits::animation_changer);

                    Section("Debug");
                    ImGui::TextDisabled("%s", Offsets::AppliedVersion.c_str());
                    ImGui::TextDisabled("resolved %d  /  cached %zu", Offsets::ResolvedFields, PlayerCache::players.size());
                    ImGui::TextDisabled("aim %d  cand %d  steps %d  dx %.1f  dy %.1f",
                        Aimbot::dbgState, Aimbot::dbgCandidates, Aimbot::dbgSteps, Aimbot::dbgDx, Aimbot::dbgDy);
                    ImGui::TextDisabled("key %d  fov %.0f  smooth %s %.1f",
                        variables::Aimbot::aimbotKey, variables::Aimbot::fovRadius,
                        Aimbot::smoothingOn ? "on" : "off", variables::Aimbot::smoothing);
                    ImGui::TextDisabled("read %.2f ms  frame %.2f ms  #%llu",
                        Perf::readMs.load(), Perf::frameMs.load(),
                        static_cast<unsigned long long>(Perf::frames.load()));
                    ImGui::TextDisabled("fly %s  src %s  look %.2f %.2f %.2f",
                        variables::Local::flyEnabled ? "on" : "off", Fly::dbgSrc,
                        Fly::dbgLook.X, Fly::dbgLook.Y, Fly::dbgLook.Z);

                    ImGui::TableNextColumn();
                    if (variables::Exploits::animation_changer) {
                        const char* idle[] = { "Default Idle 1", "Default Idle 2", "Zombie Idle 1", "Ninja Idle 1", "Robot Idle 1", "Stylish Idle 1", "Cartoony Idle 1", "Super Hero Idle 1", "Elder Idle 1", "Toy Idle 1", "Old School Idle 1", "Mage Idle" };
                        const char* run[] = { "Default Run", "Zombie Run", "Ninja Run", "Robot Run", "Levitation Run", "Stylish Run", "Cartoony Run", "Super Hero Run", "Elder Run", "Toy Run", "Old School Run", "Mage Run" };
                        const char* walk[] = { "Default Walk", "Zombie Walk", "Ninja Walk", "Robot Walk", "Levitation Walk", "Stylish Walk", "Cartoony Walk", "Super Hero Walk", "Elder Walk", "Toy Walk", "Old School Walk", "Mage Walk" };
                        const char* jump[] = { "Default Jump", "Zombie Jump", "Ninja Jump", "Robot Jump", "Levitation Jump", "Stylish Jump", "Cartoony Jump", "Super Hero Jump", "Elder Jump", "Toy Jump", "Old School Jump", "Mage Jump" };
                        const char* fall[] = { "Default Fall", "Zombie Fall", "Ninja Fall", "Robot Fall", "Levitation Fall", "Stylish Fall", "Cartoony Fall", "Super Hero Fall", "Elder Fall", "Toy Fall", "Old School Fall", "Mage Fall" };

                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##idle", &variables::Exploits::idle_animation, idle, IM_ARRAYSIZE(idle));
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##run", &variables::Exploits::run_animation, run, IM_ARRAYSIZE(run));
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##walk", &variables::Exploits::walk_animation, walk, IM_ARRAYSIZE(walk));
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##jmp", &variables::Exploits::jump_animation, jump, IM_ARRAYSIZE(jump));
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##fall", &variables::Exploits::fall_animation, fall, IM_ARRAYSIZE(fall));
                    }
                    else {
                        ImGui::TextDisabled("idle / run / walk / jump / fall");
                    }
                    ImGui::EndTable();
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Settings")) {
                if (ImGui::BeginTable("##set", 2, ImGuiTableFlags_SizingStretchSame)) {
                    ImGui::TableNextColumn();
                    Section("Capture");
                    if (ImGui::Checkbox("Stream proof", &variables::Misc::streamProof)) {
                        if (auto* c = Config::Live()) {
                            c->streamProof = variables::Misc::streamProof;
                            Config::Save(*c);
                        }
                    }

                    Section("Panic");
                    if (ImGui::Button("kill process", ImVec2(-1, 0))) Panic();

                    ImGui::TableNextColumn();
                    Section("Profile");
                    {
                        static int profileIndex =
                            Profiles::IndexOf(Config::Live() ? Config::Live()->profile.c_str() : "universal");

                        const char* names[Profiles::Count];
                        for (int i = 0; i < Profiles::Count; ++i) names[i] = Profiles::kProfiles[i].name;

                        ImGui::SetNextItemWidth(-1);
                        if (ImGui::Combo("##prof", &profileIndex, names, Profiles::Count))
                            Config::SelectProfile(profileIndex);

                        const Profiles::GameProfile* sel = Profiles::At(profileIndex);
                        ImGui::TextDisabled("%s", sel->note);
                        if (!sel->supported) ImGui::TextDisabled("not wired yet");
                    }

                    Section("Configs");
                    {
                        const float w = ImGui::GetContentRegionAvail().x;
                        ImGui::Button("Save", ImVec2((w - 8.0f) * 0.5f, 0));
                        ImGui::SameLine(0, 8);
                        ImGui::Button("Load", ImVec2((w - 8.0f) * 0.5f, 0));
                        ImGui::Button("Open folder", ImVec2(-1, 0));
                    }

                    Section("Session");
                    ImGui::TextDisabled("menu key  right shift");
                    ImGui::TextDisabled("%s", Skin::Version);
                    ImGui::EndTable();
                }
                ImGui::EndTabItem();
            }

            ImGui::EndTabBar();
        }

        ImGui::End();

        Preview::RenderPreview(Device());
    }

    void EndFrame() {
        ImGui::Render();

        if (!swapChain) return;

        if (renderTarget && d3dContext) {
            float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            d3dContext->OMSetRenderTargets(1, &renderTarget, nullptr);
            d3dContext->ClearRenderTargetView(renderTarget, clearColor);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }

        const HRESULT presentHr = swapChain->Present(0, (tearing && compVisual) ? DXGI_PRESENT_ALLOW_TEARING : 0);
        static int frameNo = 0;
        if (++frameNo % 60 == 0)
            printf("[ovl] present hr=0x%lx rt=%p visible=%d\n",
                (unsigned long)presentHr, (void*)renderTarget, IsWindowVisible(windowHandle) ? 1 : 0);
    }

    void Cleanup() {
        RAWINPUTDEVICE rid{};
        rid.usUsagePage = 0x01;
        rid.usUsage = 0x02;
        rid.dwFlags = RIDEV_REMOVE;
        rid.hwndTarget = nullptr;
        RegisterRawInputDevices(&rid, 1, sizeof(rid));

        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();

        Chams::Shutdown();
        Chams::sceneTarget = nullptr;
        Chams::context = nullptr;
        Chams::device = nullptr;

        CleanupD3D11();

        if (windowHandle) {
            DestroyWindow(windowHandle);
            windowHandle = nullptr;
        }

        UnregisterClassW(windowClass.lpszClassName, windowClass.hInstance);
    }

    HWND GetWindowHandle() const { return windowHandle; }
    ID3D11Device* Device() const { return d3dDevice; }
};