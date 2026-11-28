#pragma once
#include <Windows.h>
#include <windowsx.h>
#include <d3d11.h>
#include <dwmapi.h>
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
#include "../../src/core/features/test/test.h"
#include "../../src/core/variables/variables.h"
#include "../../src/core/globals/globals.h"
#include "../../src/core/cache/cache.h"
#include "../../src/core/features/visuals/visuals.h"
#include "../../src/memory/memory.h"
#include "../../src/sdk/offsets.h"
#include "../../src/sdk/offsets_remote.h"
#include "../../src/sdk/structs.h"
#include "../../src/sdk/w2s.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dwmapi.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace overlay_hit {
    inline RECT menuRect{};
    inline bool menuOpen = false;
}

inline std::atomic<float> g_wheelAccum{ 0.0f };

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
    variables::Exploits::animation_changer = false;
    variables::ESP::enabled = false;
    variables::Aimbot::enabled = false;
    Test::cfg.camAim = false;
    Test::cfg.trigOn = false;
    Test::cfg.hitbox = false;
    Test::cfg.move = false;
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
    IDXGISwapChain* swapChain;
    ID3D11RenderTargetView* renderTarget;

    int clientX = 0, clientY = 0, clientW = 0, clientH = 0;

    void SetupD3D11(HWND hwnd, int w, int h) {
        DXGI_SWAP_CHAIN_DESC sd;
        ZeroMemory(&sd, sizeof(sd));
        sd.BufferCount = 1;
        sd.BufferDesc.Width = w;
        sd.BufferDesc.Height = h;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hwnd;
        sd.SampleDesc.Count = 1;
        sd.Windowed = TRUE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;

        D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
        D3D_FEATURE_LEVEL obtainedLevel;

        HRESULT hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
            levels, 2, D3D11_SDK_VERSION, &sd,
            &swapChain, &d3dDevice, &obtainedLevel, &d3dContext
        );

        if (hr == DXGI_ERROR_UNSUPPORTED) {
            D3D11CreateDeviceAndSwapChain(
                nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
                levels, 2, D3D11_SDK_VERSION, &sd,
                &swapChain, &d3dDevice, &obtainedLevel, &d3dContext
            );
        }

        ID3D11Texture2D* backBuffer = nullptr;
        if (swapChain) swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
        if (backBuffer) {
            d3dDevice->CreateRenderTargetView(backBuffer, nullptr, &renderTarget);
            backBuffer->Release();
        }
    }

    void ResizeSwapChain(int w, int h) {
        if (!swapChain || !d3dContext) return;
        if (renderTarget) { renderTarget->Release(); renderTarget = nullptr; }
        d3dContext->OMSetRenderTargets(0, nullptr, nullptr);
        if (FAILED(swapChain->ResizeBuffers(0, (UINT)w, (UINT)h, DXGI_FORMAT_UNKNOWN, 0))) return;

        ID3D11Texture2D* backBuffer = nullptr;
        if (SUCCEEDED(swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer))) && backBuffer) {
            d3dDevice->CreateRenderTargetView(backBuffer, nullptr, &renderTarget);
            backBuffer->Release();
        }
    }

    void CleanupD3D11() {
        if (renderTarget) { renderTarget->Release(); renderTarget = nullptr; }
        if (swapChain) { swapChain->Release(); swapChain = nullptr; }
        if (d3dContext) { d3dContext->Release(); d3dContext = nullptr; }
        if (d3dDevice) { d3dDevice->Release(); d3dDevice = nullptr; }
    }

    void ApplyStyle() {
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
        swapChain(nullptr), renderTarget(nullptr) {
        ZeroMemory(&windowClass, sizeof(windowClass));
    }

    bool Initialize() {
        windowClass.cbSize = sizeof(WNDCLASSEXW);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = OverlayWndProc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = L"Roblox External";

        if (!RegisterClassExW(&windowClass)) return false;

        const int screenW = GetSystemMetrics(SM_CXSCREEN);
        const int screenH = GetSystemMetrics(SM_CYSCREEN);

        windowHandle = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            windowClass.lpszClassName, L"Roblox External",
            WS_POPUP, 0, 0, screenW, screenH,
            nullptr, nullptr, windowClass.hInstance, nullptr
        );

        if (!windowHandle) return false;

        SetLayeredWindowAttributes(windowHandle, RGB(0, 0, 0), 255, LWA_ALPHA);

        MARGINS margins = { -1, -1, -1, -1 };
        DwmExtendFrameIntoClientArea(windowHandle, &margins);

        ShowWindow(windowHandle, SW_SHOWNA);
        UpdateWindow(windowHandle);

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
        if (!body) body = io.Fonts->AddFontDefault();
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

        overlay_hit::menuOpen = variables::menuOpen && active;

        if (variables::Misc::streamProof) SetWindowDisplayAffinity(windowHandle, WDA_EXCLUDEFROMCAPTURE);
        else SetWindowDisplayAffinity(windowHandle, WDA_NONE);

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
                if (ImGui::BeginTable("##esp", 2, ImGuiTableFlags_SizingStretchSame)) {
                    ImGui::TableNextColumn();
                    Section("Draw");
                    if (ImGui::Checkbox("Enable ESP", &variables::ESP::enabled)) Config::SyncMask();
                    if (ImGui::Checkbox("Boxes", &variables::ESP::boxes)) Config::SyncMask();
                    if (ImGui::Checkbox("Names", &variables::ESP::names)) Config::SyncMask();
                    if (ImGui::Checkbox("Distance", &variables::ESP::distance)) Config::SyncMask();
                    if (ImGui::Checkbox("Health bar", &variables::ESP::healthBar)) Config::SyncMask();
                    if (ImGui::Checkbox("Dead check", &variables::ESP::deadCheck)) Config::SyncMask();
                    ImGui::Checkbox("Team check", &variables::teamCheck);

                    ImGui::TableNextColumn();
                    Section("Skeleton");
                    if (ImGui::Checkbox("Skeleton", &variables::ESP::skeleton)) Config::SyncMask();
                    if (variables::ESP::skeleton) {
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##skelT", &variables::ESP::skeletonThickness, 0.5f, 5.0f, "Thickness  %.1f");
                        ImGui::Checkbox("Outline", &variables::ESP::skeletonOutline);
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
                        ImGui::Checkbox("Outline", &variables::ESP::snaplinesOutline);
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
                        auto data = memory->read<Structs::Humanoid>(humanoid.Addr);
                        ImGui::TextDisabled("current  %.2f", data.Walkspeed);
                    }
                    else ImGui::TextDisabled("current  n/a");

                    ImGui::TableNextColumn();
                    Section("Jump");
                    if (ImGui::Checkbox("JumpPower", &variables::Local::jumpEnabled)) Config::SyncMask();
                    ImGui::SetNextItemWidth(-1);
                    ImGui::SliderFloat("##jp", &variables::Local::jumpPower, 50.0f, 200.0f, "Jump  %.0f");
                    if (humanoid.Addr != 0) {
                        auto data = memory->read<Structs::Humanoid>(humanoid.Addr);
                        ImGui::TextDisabled("current  %.2f", data.JumpPower);
                    }
                    else ImGui::TextDisabled("current  n/a");

                    Section("State");
                    if (ImGui::Checkbox("Desync", &variables::Local::desyncEnabled)) Config::SyncMask();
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

            if (ImGui::BeginTabItem("Test")) {
                if (ImGui::BeginTable("##test", 2, ImGuiTableFlags_SizingStretchSame)) {
                    ImGui::TableNextColumn();
                    Section("Camera aim (no SendInput)");
                    ImGui::Checkbox("Enable camera aim", &Test::cfg.camAim);
                    if (Test::cfg.camAim) {
                        const char* parts[] = { "Head", "Root", "Closest" };
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##cpart", &Test::cfg.camPart, parts, 3);

                        const char* methods[] = { "Cursor", "Distance", "Screen centre" };
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##cmeth", &Test::cfg.camMethod, methods, 3);

                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##cfov", &Test::cfg.camFov, 10.0f, 800.0f, "FOV  %.0f");
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##csnap", &Test::cfg.camSnap, 1.0f, 100.0f, "Snap  %.0f%%");

                        if (variables::waitingForKey && variables::keyToRebind == &Test::cfg.camKey) {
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
                                        Test::cfg.camKey = vk;
                                        variables::waitingForKey = false;
                                        variables::keyToRebind = nullptr;
                                        Sleep(150);
                                        break;
                                    }
                                }
                            }
                        }
                        else if (ImGui::Button("Bind camera key", ImVec2(-1, 0))) {
                            variables::waitingForKey = true;
                            variables::keyToRebind = &Test::cfg.camKey;
                        }

                        ImGui::TextDisabled("turn the normal aimbot off first");
                        ImGui::TextDisabled("holds better in first person");
                    }

                    Section("Prediction");
                    ImGui::Checkbox("Lead moving targets", &Test::cfg.predict);
                    if (Test::cfg.predict) {
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##pms", &Test::cfg.predictMs, 0.0f, 200.0f, "Lead  %.0f ms");
                    }
                    ImGui::Checkbox("Air bone", &Test::cfg.airBone);
                    ImGui::TextDisabled("air bone snaps to head while falling");

                    ImGui::TableNextColumn();
                    Section("Per-part trigger");
                    ImGui::Checkbox("Enable", &Test::cfg.trigOn);
                    if (Test::cfg.trigOn) {
                        const char* tparts[] = { "Head", "Root", "Torso" };
                        ImGui::SetNextItemWidth(-1);
                        ImGui::Combo("##tpart", &Test::cfg.trigPart, tparts, 3);

                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##tfov", &Test::cfg.trigFov, 2.0f, 200.0f, "Radius  %.0f px");
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##tdelay", &Test::cfg.trigDelay, 0.0f, 800.0f, "Delay  %.0f ms");
                        ImGui::Checkbox("Team check", &Test::cfg.trigTeam);

                        static const char* kn[] = { "Always", "LMB", "RMB", "E", "Q", "F", "C", "X" };
                        static const int kc[] = { 0, VK_LBUTTON, VK_RBUTTON, 'E', 'Q', 'F', 'C', 'X' };
                        int sel = 0;
                        for (int i = 0; i < IM_ARRAYSIZE(kc); ++i) if (kc[i] == Test::cfg.trigKey) { sel = i; break; }
                        ImGui::SetNextItemWidth(-1);
                        if (ImGui::Combo("##tkey", &sel, kn, IM_ARRAYSIZE(kn)))
                            Test::cfg.trigKey = kc[sel];
                    }

                    Section("Hitbox");
                    ImGui::Checkbox("Resize target hitboxes", &Test::cfg.hitbox);
                    if (Test::cfg.hitbox) {
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##hbs", &Test::cfg.hitboxScale, 1.0f, 6.0f, "Scale  %.2f");
                        ImGui::TextDisabled("head + root, restored on uncheck");
                    }

                    Section("Movement");
                    ImGui::Checkbox("Override speed / jump", &Test::cfg.move);
                    if (Test::cfg.move) {
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##tws", &Test::cfg.speed, 16.0f, 200.0f, "Speed  %.0f");
                        ImGui::SetNextItemWidth(-1);
                        ImGui::SliderFloat("##tjp", &Test::cfg.jump, 50.0f, 200.0f, "Jump  %.0f");
                    }

                    ImGui::TextDisabled("state %d", Test::dbg);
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
    }

    void render(ImDrawList* drawList)
    {
        if (!drawList) return;
        if (!variables::Aimbot::showFOV) return;

        HWND game = FindWindowW(nullptr, L"Roblox");
        if (!game) return;

        // the overlay is positioned over the game client area, so client space is
        // the same space the esp and the aimbot work in
        POINT p{};
        if (!GetCursorPos(&p)) return;
        ScreenToClient(game, &p);

        const ImVec2 center(static_cast<float>(p.x), static_cast<float>(p.y));
        const float radius = variables::Aimbot::fovRadius;

        drawList->AddCircle(center, radius, IM_COL32(0, 0, 0, 200), 96, 3.0f);
        drawList->AddCircle(center, radius, IM_COL32(255, 255, 255, 230), 96, 1.0f);
        drawList->AddCircleFilled(center, 2.5f, IM_COL32(255, 255, 255, 170));
    }

    void EndFrame() {
        ImGui::Render();

        if (!d3dContext || !renderTarget) return;

        float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        d3dContext->OMSetRenderTargets(1, &renderTarget, nullptr);
        d3dContext->ClearRenderTargetView(renderTarget, clearColor);

        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        swapChain->Present(0, 0);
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

        CleanupD3D11();

        if (windowHandle) {
            DestroyWindow(windowHandle);
            windowHandle = nullptr;
        }

        UnregisterClassW(windowClass.lpszClassName, windowClass.hInstance);
    }

    HWND GetWindowHandle() const { return windowHandle; }
};