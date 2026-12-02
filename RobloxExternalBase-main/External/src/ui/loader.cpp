#include "loader.h"
#include "brand.h"
#include "icon.h"

#include "../../ext/imgui/imgui.h"
#include "../../ext/imgui/imgui_impl_win32.h"
#include "../../ext/imgui/imgui_impl_dx11.h"

#include <cfloat>
#include <cstring>
#include <thread>
#include <vector>
#include <dwmapi.h>
#include <windowsx.h>
#include <wincodec.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dwmapi.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace
{
    constexpr float kMargin = 56.0f;
    constexpr float kNavZone = 340.0f;

    struct FeatLabel { uint32_t bit; const char* label; };
    const FeatLabel kFeatLabels[] =
    {
        { Profiles::F_Boxes,    "boxes" },
        { Profiles::F_Names,    "names" },
        { Profiles::F_Distance, "distance" },
        { Profiles::F_Health,   "health" },
        { Profiles::F_Snapline, "snaplines" },
        { Profiles::F_Skeleton, "skeleton" },
        { Profiles::F_Speed,    "speed" },
        { Profiles::F_Jump,     "jump" },
        { Profiles::F_Desync,   "desync" },
    };

    ID3D11ShaderResourceView* LoadTexture(ID3D11Device* dev, const wchar_t* path, float* outAspect)
    {
        IWICImagingFactory* f = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&f))))
            return nullptr;

        IWICBitmapDecoder* d = nullptr;
        IWICBitmapFrameDecode* fr = nullptr;
        IWICFormatConverter* cv = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;

        const bool ok =
            SUCCEEDED(f->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
                WICDecodeMetadataCacheOnDemand, &d)) && d &&
            SUCCEEDED(d->GetFrame(0, &fr)) && fr &&
            SUCCEEDED(f->CreateFormatConverter(&cv)) && cv &&
            SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                nullptr, 0.0, WICBitmapPaletteTypeCustom));

        if (ok)
        {
            UINT w = 0, h = 0;
            cv->GetSize(&w, &h);

            if (w && h)
            {
                const UINT stride = w * 4;
                std::vector<BYTE> px(size_t(stride) * h);

                if (SUCCEEDED(cv->CopyPixels(nullptr, stride, UINT(px.size()), px.data())))
                {
                    UINT x0 = w, y0 = h, x1 = 0, y1 = 0;
                    for (UINT y = 0; y < h; ++y)
                        for (UINT x = 0; x < w; ++x)
                        {
                            BYTE* p = &px[(size_t(y) * stride) + x * 4];
                            const BYTE lum = (BYTE)((p[0] + p[1] + p[2]) / 3);
                            p[3] = lum < 10 ? 0 : lum > 90 ? 255 : (BYTE)((lum - 10) * 255 / 80);
                            if (p[3] > 24)
                            {
                                if (x < x0) x0 = x;
                                if (y < y0) y0 = y;
                                if (x > x1) x1 = x;
                                if (y > y1) y1 = y;
                            }
                        }

                    if (x1 <= x0 || y1 <= y0) { x0 = 0; y0 = 0; x1 = w - 1; y1 = h - 1; }

                    const UINT tw = x1 - x0 + 1;
                    const UINT th = y1 - y0 + 1;
                    std::vector<BYTE> crop(size_t(tw) * th * 4);
                    for (UINT y = 0; y < th; ++y)
                        std::memcpy(&crop[size_t(y) * tw * 4],
                            &px[size_t(y + y0) * stride + size_t(x0) * 4], size_t(tw) * 4);

                    D3D11_TEXTURE2D_DESC td = {};
                    td.Width = tw;
                    td.Height = th;
                    td.MipLevels = 1;
                    td.ArraySize = 1;
                    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                    td.SampleDesc.Count = 1;
                    td.Usage = D3D11_USAGE_IMMUTABLE;
                    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

                    D3D11_SUBRESOURCE_DATA sd = {};
                    sd.pSysMem = crop.data();
                    sd.SysMemPitch = tw * 4;

                    ID3D11Texture2D* tex = nullptr;
                    if (SUCCEEDED(dev->CreateTexture2D(&td, &sd, &tex)) && tex)
                    {
                        D3D11_SHADER_RESOURCE_VIEW_DESC sv = {};
                        sv.Format = td.Format;
                        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                        sv.Texture2D.MipLevels = 1;
                        dev->CreateShaderResourceView(tex, &sv, &srv);
                        tex->Release();
                    }

                    if (outAspect) *outAspect = float(tw) / float(th);
                }
            }
        }

        if (cv) cv->Release();
        if (fr) fr->Release();
        if (d) d->Release();
        f->Release();
        return srv;
    }

    std::wstring ExeDir()
    {
        wchar_t buf[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, buf, MAX_PATH);
        std::wstring s(buf);
        const size_t p = s.find_last_of(L"\\/");
        return p == std::wstring::npos ? std::wstring() : s.substr(0, p + 1);
    }
}

namespace Loader
{
    LRESULT CALLBACK LoaderWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        LoaderWindow* self = nullptr;

        if (msg == WM_NCCREATE)
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<LoaderWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        }
        else
        {
            self = reinterpret_cast<LoaderWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }

        if (self) return self->Handle(hwnd, msg, wp, lp);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    LRESULT LoaderWindow::Handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp))
            return 1;

        switch (msg)
        {
        case WM_MOUSEACTIVATE:
            return MA_ACTIVATE;

        case WM_LBUTTONDOWN:
        {
            if (GetForegroundWindow() != hwnd) SetForegroundWindow(hwnd);

            RECT rc; GetClientRect(hwnd, &rc);
            const int mx = GET_X_LPARAM(lp);
            const int my = GET_Y_LPARAM(lp);

            if (my < 72 && mx < (rc.right - rc.left) - 380)
            {
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
            break;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) m_running = false;
            break;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) Resize();
            break;
        case WM_SYSCOMMAND:
            if ((wp & 0xFFF0) == SC_KEYMENU) return 0;
            break;
        case WM_CLOSE:
            m_running = false;
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    bool LoaderWindow::Initialize()
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        Config::Load(m_cfg);
        m_selected = Profiles::IndexOf(m_cfg.profile.c_str());
        m_cfg.profile = Profiles::At(m_selected)->id;

        if (!m_cfg.user.empty())
            strncpy_s(m_user, m_cfg.user.c_str(), _TRUNCATE);

        if (!m_cfg.pass.empty())
        {
            std::string plain;
            if (Config::Unprotect(m_cfg.pass, plain))
                strncpy_s(m_key, plain.c_str(), _TRUNCATE);
        }

        m_auto = m_user[0] != 0 && m_key[0] != 0;

        HINSTANCE inst = GetModuleHandleW(nullptr);
        const std::wstring dir = ExeDir();
        const std::wstring logoPath = dir + L"logo.png";

        HICON bigIcon = UI::IconFromPng(logoPath.c_str(), 32);
        HICON smallIcon = UI::IconFromPng(logoPath.c_str(), 16);

        WNDCLASSEXW wc = { sizeof(wc) };
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = Brand::WindowClass;
        wc.hIcon = bigIcon;
        wc.hIconSm = smallIcon;

        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return false;

        RECT rc = { 0, 0, Brand::ClientW, Brand::ClientH };
        AdjustWindowRectEx(&rc, WS_POPUP, FALSE, WS_EX_APPWINDOW);
        const int w = rc.right - rc.left;
        const int h = rc.bottom - rc.top;
        const int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
        const int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

        m_hwnd = CreateWindowExW(WS_EX_APPWINDOW, Brand::WindowClass, Brand::WindowTitle,
            WS_POPUP, x, y, w, h, nullptr, nullptr, inst, this);
        if (!m_hwnd) return false;

        if (bigIcon) SendMessageW(m_hwnd, WM_SETICON, ICON_BIG, (LPARAM)bigIcon);
        if (smallIcon) SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, (LPARAM)smallIcon);

        int corner = 2;
        DwmSetWindowAttribute(m_hwnd, (DWM_WINDOW_CORNER_PREFERENCE)33, &corner, sizeof(corner));

        if (!InitD3D(m_hwnd)) return false;
        if (!InitImGui(m_hwnd)) return false;

        m_logo = LoadTexture(m_dev, logoPath.c_str(), &m_logoAspect);

        ShowWindow(m_hwnd, SW_SHOW);
        UpdateWindow(m_hwnd);
        return true;
    }

    bool LoaderWindow::InitD3D(HWND hwnd)
    {
        DXGI_SWAP_CHAIN_DESC sd = {};
        sd.BufferCount = 2;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hwnd;
        sd.SampleDesc.Count = 1;
        sd.Windowed = TRUE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

        D3D_FEATURE_LEVEL lvl = D3D_FEATURE_LEVEL_11_0;
        D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;

        if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            0, &lvl, 1, D3D11_SDK_VERSION, &sd, &m_swap, &m_dev, &got, &m_ctx)))
            return false;

        Resize();
        return true;
    }

    void LoaderWindow::Resize()
    {
        if (!m_swap || !m_ctx || !m_hwnd) return;

        RECT rc; GetClientRect(m_hwnd, &rc);
        const UINT w = UINT(rc.right - rc.left);
        const UINT h = UINT(rc.bottom - rc.top);
        if (!w || !h) return;
        if (float(w) == m_lastW && float(h) == m_lastH) return;

        m_lastW = float(w);
        m_lastH = float(h);

        if (m_rtv) { m_ctx->OMSetRenderTargets(0, nullptr, nullptr); m_rtv->Release(); m_rtv = nullptr; }

        m_swap->ResizeBuffers(2, w, h, DXGI_FORMAT_R8G8B8A8_UNORM, 0);

        ID3D11Texture2D* back = nullptr;
        if (SUCCEEDED(m_swap->GetBuffer(0, IID_PPV_ARGS(&back))) && back)
        {
            m_dev->CreateRenderTargetView(back, nullptr, &m_rtv);
            back->Release();
        }
    }

    void LoaderWindow::ResizeTo(int cw, int ch)
    {
        if (!m_hwnd) return;

        RECT rc = { 0, 0, cw, ch };
        AdjustWindowRectEx(&rc, WS_POPUP, FALSE, WS_EX_APPWINDOW);
        const int w = rc.right - rc.left;
        const int h = rc.bottom - rc.top;
        const int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
        const int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

        SetWindowPos(m_hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        Resize();
    }

    bool LoaderWindow::InitImGui(HWND hwnd)
    {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();

        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;

        const std::string fonts = "C:\\Windows\\Fonts\\";
        m_fText = io.Fonts->AddFontFromFileTTF((fonts + "segoeui.ttf").c_str(), 16.0f, nullptr, Brand::GlyphRanges);
        m_fHead = io.Fonts->AddFontFromFileTTF((fonts + "segoeuib.ttf").c_str(), 44.0f, nullptr, Brand::GlyphRanges);
        m_fBig = io.Fonts->AddFontFromFileTTF((fonts + "segoeuib.ttf").c_str(), 30.0f, nullptr, Brand::GlyphRanges);
        m_fMid = io.Fonts->AddFontFromFileTTF((fonts + "segoeuib.ttf").c_str(), 18.0f, nullptr, Brand::GlyphRanges);

        if (!m_fText) { io.Fonts->AddFontDefault(); m_fText = io.Fonts->Fonts[0]; }
        if (!m_fHead) m_fHead = m_fText;
        if (!m_fBig) m_fBig = m_fHead;
        if (!m_fMid) m_fMid = m_fText;

        ImGui::StyleColorsDark();
        ImGuiStyle& st = ImGui::GetStyle();
        st.WindowRounding = 0.0f;
        st.FrameRounding = 27.0f;
        st.WindowBorderSize = 0.0f;
        st.FrameBorderSize = 0.0f;

        if (!ImGui_ImplWin32_Init(hwnd)) return false;
        if (!ImGui_ImplDX11_Init(m_dev, m_ctx)) return false;
        return true;
    }

    void LoaderWindow::Frame()
    {
        if (m_pendingW && m_pendingH)
        {
            ResizeTo(m_pendingW, m_pendingH);
            m_pendingW = 0;
            m_pendingH = 0;
        }

        ImGuiIO& io = ImGui::GetIO();
        const float a = m_time < 0.30f ? m_time / 0.30f : 1.0f;

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::Begin("##p", nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoBackground);
        ImGui::PopStyleVar();

        auto* dl = ImGui::GetWindowDrawList();
        const float W = io.DisplaySize.x;
        const float H = io.DisplaySize.y;

        dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), Brand::U32(Brand::Bg));
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W * 0.7f, H),
            Brand::U32(Brand::Glow, a), Brand::U32(Brand::Glow, 0.0f),
            Brand::U32(Brand::Glow, 0.0f), Brand::U32(Brand::Glow, a * 0.45f));
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, H * 0.65f),
            Brand::U32(Brand::Glow, a * 0.75f), Brand::U32(Brand::Glow, 0.0f),
            Brand::U32(Brand::Glow, 0.0f), Brand::U32(Brand::Glow, 0.0f));

        if (m_result.load() == 2 && m_err.empty() && !m_threadErr.empty())
            m_err = m_threadErr;

        if (m_auto && m_time > 0.40f)
        {
            m_auto = false;
            Submit();
        }

        if (m_page == Page::Login) DrawLogin(a);
        else if (m_page == Page::Home) { DrawTopBar(a); DrawHome(a); }
        else if (m_page == Page::Settings) { DrawTopBar(a); DrawSettings(a); }
        else DrawOutdated(a);

        if (m_page != Page::Outdated)
        {
            ImGui::SetCursorScreenPos(ImVec2(W - kMargin, 26));
            ImGui::InvisibleButton("##x", ImVec2(18, 18));
            const bool hot = ImGui::IsItemHovered();
            const ImVec2 p = ImGui::GetItemRectMin();
            const ImVec2 q = ImGui::GetItemRectMax();
            const ImU32 c = Brand::U32(hot ? Brand::Cream : Brand::CreamDim);
            dl->AddLine(p, q, c, 1.5f);
            dl->AddLine(ImVec2(q.x, p.y), ImVec2(p.x, q.y), c, 1.5f);
            if (ImGui::IsItemClicked()) m_running = false;
        }

        ImGui::End();
    }

    void LoaderWindow::DrawOutdated(float a)
    {
        ImGuiIO& io = ImGui::GetIO();
        const float W = io.DisplaySize.x;
        const float H = io.DisplaySize.y;
        auto* dl = ImGui::GetWindowDrawList();

        if (m_logo && a > 0.0f)
        {
            const float hs = 42.0f;
            dl->AddImage((ImTextureID)m_logo, ImVec2(kMargin + 6, 30),
                ImVec2(kMargin + 6 + hs * m_logoAspect, 30 + hs),
                ImVec2(0, 0), ImVec2(1, 1), Brand::U32(Brand::Cream));
        }

        dl->AddText(m_fBig, 30.0f, ImVec2(kMargin, 96), Brand::U32(Brand::Cream), "client outdated");

        const float fw = W - kMargin * 2.0f;
        const float fx = kMargin;

        if (m_state == VersionState::NeedsDowngrade)
        {
            dl->AddText(m_fText, 15.0f, ImVec2(fx, 146), Brand::U32(Brand::CreamDim),
                "your client is on a version with no offsets.");
            dl->AddText(m_fText, 15.0f, ImVec2(fx, 170), Brand::U32(Brand::CreamDim),
                "cosmic can downgrade to a supported build and continue.");

            {
                const float y = 210.0f;
                dl->AddRectFilled(ImVec2(fx, y), ImVec2(fx + fw, y + 62), Brand::U32(Brand::Card), 10.0f);
                dl->AddRect(ImVec2(fx + 0.5f, y + 0.5f), ImVec2(fx + fw - 0.5f, y + 61.5f),
                    Brand::U32(Brand::CardEdge), 10.0f, 0, 1.0f);

                dl->AddText(m_fText, 13.0f, ImVec2(fx + 16, y + 12), Brand::U32(Brand::CreamDim), "downgrade target");
                dl->AddText(m_fMid, 17.0f, ImVec2(fx + 16, y + 32), Brand::U32(Brand::Cream), m_tag.c_str());
            }

            dl->AddText(m_fText, 13.0f, ImVec2(fx, 288), Brand::U32(Brand::CreamDim),
                "roblox will be closed and the older build launched.");

            {
                const float y = 322.0f;
                ImGui::SetCursorScreenPos(ImVec2(fx, y));
                const bool yes = ImGui::InvisibleButton("##yes", ImVec2(236.0f, 54.0f));
                const bool yesHot = ImGui::IsItemHovered();
                const ImVec2 p = ImGui::GetItemRectMin();
                const ImVec2 q = ImGui::GetItemRectMax();
                dl->AddRectFilled(p, q, Brand::U32(yesHot ? ImVec4(1, 1, 1, 1) : Brand::Cream), 27.0f);

                const char* lbl = "Downgrade and continue";
                const ImVec2 ts = m_fText->CalcTextSizeA(15.0f, FLT_MAX, 0.0f, lbl);
                dl->AddText(m_fText, 15.0f, ImVec2(p.x + (q.x - p.x - ts.x) * 0.5f, p.y + 18.0f),
                    Brand::U32(Brand::Bg), lbl);

                if (yesHot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (yes) { m_wantsDowngrade = true; m_loaded = true; }

                ImGui::SetCursorScreenPos(ImVec2(fx + 252, y));
                const bool no = ImGui::InvisibleButton("##no", ImVec2(168.0f, 54.0f));
                const bool noHot = ImGui::IsItemHovered();
                const ImVec2 np = ImGui::GetItemRectMin();
                const ImVec2 nq = ImGui::GetItemRectMax();

                if (noHot) dl->AddRectFilled(np, nq, Brand::U32(Brand::Cream, 0.08f), 27.0f);
                dl->AddRect(np, nq, Brand::U32(noHot ? Brand::LineHot : Brand::Line), 27.0f, 0, 1.0f);

                const char* nl = "Exit";
                const ImVec2 nts = m_fText->CalcTextSizeA(15.0f, FLT_MAX, 0.0f, nl);
                dl->AddText(m_fText, 15.0f, ImVec2(np.x + (nq.x - np.x - nts.x) * 0.5f, np.y + 18.0f),
                    Brand::U32(Brand::Cream), nl);

                if (noHot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (no) m_running = false;
            }
        }
        else
        {
            dl->AddText(m_fText, 15.0f, ImVec2(fx, 146), Brand::U32(Brand::CreamDim),
                "no offsets are available for your client.");

            if (!m_reason.empty())
            {
                float y = 178.0f;
                dl->AddText(m_fText, 13.0f, ImVec2(fx, y), Brand::U32(Brand::Danger), m_reason.c_str());
                y += 24.0f;

                if (!m_cfg.autoDowngrade)
                    dl->AddText(m_fText, 13.0f, ImVec2(fx, y), Brand::U32(Brand::CreamDim),
                        "auto downgrade is off - enable it in settings.");
            }

            ImGui::SetCursorScreenPos(ImVec2(fx, 322));
            const bool exit = ImGui::InvisibleButton("##exit", ImVec2(168.0f, 54.0f));
            const bool hot = ImGui::IsItemHovered();
            const ImVec2 p = ImGui::GetItemRectMin();
            const ImVec2 q = ImGui::GetItemRectMax();

            if (hot) dl->AddRectFilled(p, q, Brand::U32(Brand::Cream, 0.08f), 27.0f);
            dl->AddRect(p, q, Brand::U32(hot ? Brand::LineHot : Brand::Line), 27.0f, 0, 1.0f);

            const char* lbl = "Exit";
            const ImVec2 ts = m_fText->CalcTextSizeA(15.0f, FLT_MAX, 0.0f, lbl);
            dl->AddText(m_fText, 15.0f, ImVec2(p.x + (q.x - p.x - ts.x) * 0.5f, p.y + 18.0f),
                Brand::U32(Brand::Cream), lbl);

            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (exit) m_running = false;
        }

        dl->AddText(m_fText, 13.0f, ImVec2(kMargin, H - 28), Brand::U32(Brand::CreamDim), "1.5.0");
    }

    void LoaderWindow::DrawLogin(float a)
    {
        ImGuiIO& io = ImGui::GetIO();
        const float W = io.DisplaySize.x;
        const float H = io.DisplaySize.y;
        auto* dl = ImGui::GetWindowDrawList();

        if (m_logo && a > 0.0f)
        {
            const float hs = 50.0f;
            dl->AddImage((ImTextureID)m_logo, ImVec2(kMargin + 6, 34),
                ImVec2(kMargin + 6 + hs * m_logoAspect, 34 + hs),
                ImVec2(0, 0), ImVec2(1, 1), Brand::U32(Brand::Cream));
        }

        {
            const char* word = "cosmic";
            const ImVec2 ts = m_fHead->CalcTextSizeA(40.0f, FLT_MAX, 0.0f, word);
            dl->AddText(m_fHead, 40.0f, ImVec2((W - ts.x) * 0.5f, 40.0f), Brand::U32(Brand::Cream), word);
        }

        const float fx = (W - 420.0f) * 0.5f;
        const float fw = 420.0f;

        auto field = [&](const char* id, const char* hint, char* buf, size_t cap, bool secret, float y)
            {
                ImGui::SetCursorScreenPos(ImVec2(fx, y));
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(20, 16));
                ImGui::PushStyleColor(ImGuiCol_FrameBg, Brand::Fill);
                ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, Brand::Fill);
                ImGui::PushStyleColor(ImGuiCol_FrameBgActive, Brand::Fill);
                ImGui::PushStyleColor(ImGuiCol_Text, Brand::Cream);
                ImGui::PushStyleColor(ImGuiCol_TextDisabled, Brand::CreamDim);
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
                ImGui::PushFont(m_fText);

                ImGui::SetNextItemWidth(fw);
                ImGui::InputTextWithHint(id, hint, buf, cap,
                    secret ? ImGuiInputTextFlags_Password : ImGuiInputTextFlags_None);

                const bool act = ImGui::IsItemActive();
                ImGui::PopFont();
                ImGui::PopStyleColor(6);
                ImGui::PopStyleVar();

                const ImVec2 p = ImGui::GetItemRectMin();
                const ImVec2 q = ImGui::GetItemRectMax();
                dl->AddRect(ImVec2(p.x - 1, p.y - 1), ImVec2(q.x + 1, q.y + 1),
                    Brand::U32(act ? Brand::LineHot : Brand::Line), 28.0f, 0, 1.0f);

                if (ImGui::IsItemHovered() || act) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
                if (act && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) Submit();
            };

        field("##u", "Username", m_user, sizeof(m_user), false, 148);
        field("##k", "Password", m_key, sizeof(m_key), true, 214);

        {
            const bool dis = m_pending.load();
            ImGui::SetCursorScreenPos(ImVec2(fx, 280));
            const bool clicked = ImGui::InvisibleButton("##go", ImVec2(236.0f, 54.0f));
            const bool hot = ImGui::IsItemHovered();

            const ImVec2 p = ImGui::GetItemRectMin();
            const ImVec2 q = ImGui::GetItemRectMax();

            dl->AddRectFilled(p, q, Brand::U32(dis ? Brand::Line : hot ? ImVec4(1, 1, 1, 1) : Brand::Cream), 27.0f);

            const char* lbl = dis ? "logging in" : "Login";
            const ImVec2 ts = m_fText->CalcTextSizeA(16.0f, FLT_MAX, 0.0f, lbl);
            dl->AddText(m_fText, 16.0f, ImVec2(p.x + (q.x - p.x - ts.x) * 0.5f, p.y + 17.0f),
                Brand::U32(dis ? Brand::CreamDim : Brand::Bg), lbl);

            if (clicked && !dis) Submit();
            if (hot && !dis) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }

        {
            ImGui::SetCursorScreenPos(ImVec2(fx + 252, 280));
            const bool clicked = ImGui::InvisibleButton("##exit", ImVec2(168.0f, 54.0f));
            const bool hot = ImGui::IsItemHovered();

            const ImVec2 p = ImGui::GetItemRectMin();
            const ImVec2 q = ImGui::GetItemRectMax();

            if (hot) dl->AddRectFilled(p, q, Brand::U32(Brand::Cream, 0.08f), 27.0f);
            dl->AddRect(p, q, Brand::U32(hot ? Brand::LineHot : Brand::Line), 27.0f, 0, 1.0f);

            const char* lbl = "Exit";
            const ImVec2 ts = m_fText->CalcTextSizeA(16.0f, FLT_MAX, 0.0f, lbl);
            dl->AddText(m_fText, 16.0f, ImVec2(p.x + (q.x - p.x - ts.x) * 0.5f, p.y + 17.0f),
                Brand::U32(Brand::Cream), lbl);

            if (clicked) m_running = false;
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }

        {
            const int r = m_result.load();
            const ImVec4 c = r == 2 ? Brand::Danger : r == 1 ? Brand::Good : Brand::CreamDim;
            const char* msg = !m_err.empty() ? m_err.c_str() : r == 1 ? "authenticated" : "";
            if (msg[0])
            {
                const ImVec2 ts = m_fText->CalcTextSizeA(15.0f, FLT_MAX, 0.0f, msg);
                dl->AddText(m_fText, 15.0f, ImVec2((W - ts.x) * 0.5f, 354.0f), Brand::U32(c), msg);
            }
        }

        dl->AddText(m_fText, 13.0f, ImVec2(kMargin, H - 28), Brand::U32(Brand::CreamDim), "1.5.0");
    }

    void LoaderWindow::DrawTopBar(float a)
    {
        ImGuiIO& io = ImGui::GetIO();
        const float W = io.DisplaySize.x;
        auto* dl = ImGui::GetWindowDrawList();

        dl->AddLine(ImVec2(0, 71.5f), ImVec2(W, 71.5f), Brand::U32(Brand::Cream, 0.10f), 1.0f);

        if (m_logo)
        {
            const float hs = 26.0f;
            dl->AddImage((ImTextureID)m_logo, ImVec2(kMargin, 23),
                ImVec2(kMargin + hs * m_logoAspect, 23 + hs),
                ImVec2(0, 0), ImVec2(1, 1), Brand::U32(Brand::Cream));
        }

        dl->AddText(m_fMid, 18.0f, ImVec2(kMargin + 36, 27), Brand::U32(Brand::Cream), "cosmic");

        const float signX = W - kMargin - 116.0f;
        const float setX = signX - 30.0f - 74.0f;
        const float homeX = setX - 22.0f - 56.0f;

        auto tab = [&](const char* label, Page target, float x, float w)
            {
                ImGui::SetCursorScreenPos(ImVec2(x, 26));
                ImGui::InvisibleButton(label, ImVec2(w, 22));
                const bool hot = ImGui::IsItemHovered();
                const bool on = m_page == target;
                const ImVec2 ts = m_fText->CalcTextSizeA(16.0f, FLT_MAX, 0.0f, label);

                dl->AddText(m_fText, 16.0f, ImVec2(x + (w - ts.x) * 0.5f, 28),
                    Brand::U32(on || hot ? Brand::Cream : Brand::CreamDim), label);
                if (on) dl->AddLine(ImVec2(x, 50), ImVec2(x + w, 50), Brand::U32(Brand::Cream), 1.5f);

                if (ImGui::IsItemClicked()) m_page = target;
                if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            };

        tab("Home", Page::Home, homeX, 56.0f);
        tab("Settings", Page::Settings, setX, 74.0f);

        {
            ImGui::SetCursorScreenPos(ImVec2(signX, 20));
            const bool clicked = ImGui::InvisibleButton("##signout", ImVec2(92, 34));
            const bool hot = ImGui::IsItemHovered();

            const ImVec2 p = ImGui::GetItemRectMin();
            const ImVec2 q = ImGui::GetItemRectMax();

            if (hot) dl->AddRectFilled(p, q, Brand::U32(Brand::Cream, 0.08f), 17.0f);
            dl->AddRect(p, q, Brand::U32(hot ? Brand::LineHot : Brand::CardEdge), 17.0f, 0, 1.0f);

            const char* lbl = "Sign out";
            const ImVec2 ts = m_fText->CalcTextSizeA(15.0f, FLT_MAX, 0.0f, lbl);
            dl->AddText(m_fText, 15.0f, ImVec2(p.x + (q.x - p.x - ts.x) * 0.5f, p.y + 8),
                Brand::U32(Brand::Cream), lbl);

            if (clicked)
            {
                Config::Save(m_cfg);
                m_auto = false;
                m_page = Page::Login;
                m_result = 0;
                m_err.clear();
                m_pendingW = 700;
                m_pendingH = 420;
            }
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
    }

    void LoaderWindow::DrawHome(float a)
    {
        ImGuiIO& io = ImGui::GetIO();
        const float W = io.DisplaySize.x;
        const float H = io.DisplaySize.y;
        auto* dl = ImGui::GetWindowDrawList();

        dl->AddText(m_fBig, 30.0f, ImVec2(kMargin, 104), Brand::U32(Brand::Cream), "Choose a profile");
        dl->AddText(m_fText, 15.0f, ImVec2(kMargin, 144),
            Brand::U32(Brand::CreamDim), "pick the game you're playing to load its profile");

        const float listX = kMargin;
        const float listW = 400.0f;
        const float rowH = 56.0f;
        const float topY = 190.0f;

        const float paneX = listX + listW + 32.0f;
        const float paneW = W - paneX - kMargin;
        const float paneH = rowH * Profiles::Count;

        for (int i = 0; i < Profiles::Count; ++i)
        {
            const Profiles::GameProfile* p = Profiles::At(i);
            const float y = topY + i * rowH;
            const bool on = m_selected == i;

            ImGui::PushID(i);
            ImGui::SetCursorScreenPos(ImVec2(listX, y));
            const bool clicked = ImGui::InvisibleButton("##row", ImVec2(listW, rowH));
            const bool hot = ImGui::IsItemHovered();

            if (on) dl->AddRectFilled(ImVec2(listX, y), ImVec2(listX + listW, y + rowH),
                Brand::U32(Brand::Cream, 0.05f), 8.0f);
            else if (hot) dl->AddRectFilled(ImVec2(listX, y), ImVec2(listX + listW, y + rowH),
                Brand::U32(Brand::Cream, 0.025f), 8.0f);

            if (on) dl->AddRectFilled(ImVec2(listX, y + 10), ImVec2(listX + 3, y + rowH - 10),
                Brand::U32(Brand::Cream), 2.0f);

            dl->AddText(m_fMid, 17.0f, ImVec2(listX + 20, y + 12),
                Brand::U32(Brand::Cream, on || hot ? 1.0f : 0.85f), p->name);
            dl->AddText(m_fText, 13.0f, ImVec2(listX + 20, y + 34), Brand::U32(Brand::CreamDim), p->note);

            dl->AddCircleFilled(ImVec2(listX + listW - 26, y + rowH * 0.5f), 3.5f,
                Brand::U32(p->supported ? Brand::Dot : Brand::CreamDim, p->supported ? 1.0f : 0.5f));

            if (clicked)
            {
                m_selected = i;
                m_cfg.profile = p->id;
                Config::Save(m_cfg);
            }
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::PopID();
        }

        dl->AddRectFilled(ImVec2(paneX, topY), ImVec2(paneX + paneW, topY + paneH),
            Brand::U32(Brand::Card), 12.0f);
        dl->AddRect(ImVec2(paneX + 0.5f, topY + 0.5f), ImVec2(paneX + paneW - 0.5f, topY + paneH - 0.5f),
            Brand::U32(Brand::CardEdge), 12.0f, 0, 1.0f);

        if (m_selected < 0)
        {
            const char* msg = "select a profile to begin";
            const ImVec2 ts = m_fText->CalcTextSizeA(15.0f, FLT_MAX, 0.0f, msg);
            dl->AddText(m_fText, 15.0f, ImVec2(paneX + (paneW - ts.x) * 0.5f, topY + 120),
                Brand::U32(Brand::CreamDim), msg);
        }
        else
        {
            const Profiles::GameProfile* g = Profiles::At(m_selected);

            dl->AddText(m_fMid, 22.0f, ImVec2(paneX + 26, topY + 28), Brand::U32(Brand::Cream), g->name);
            dl->AddText(m_fText, 13.0f, ImVec2(paneX + 26, topY + 58), Brand::U32(Brand::CreamDim), g->note);

            dl->AddLine(ImVec2(paneX + 26, topY + 88), ImVec2(paneX + paneW - 26, topY + 88),
                Brand::U32(Brand::Cream, 0.10f), 1.0f);

            dl->AddText(m_fText, 14.0f, ImVec2(paneX + 26, topY + 104), Brand::U32(Brand::CreamDim), g->desc);

            {
                float y = topY + 148.0f;
                float x = paneX + 26.0f;
                bool any = false;

                for (const FeatLabel& f : kFeatLabels)
                {
                    if (!(g->features & f.bit)) continue;
                    const ImVec2 ts = m_fText->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, f.label);
                    if (x + ts.x > paneX + paneW - 26) { x = paneX + 26; y += 18.0f; }
                    dl->AddText(m_fText, 13.0f, ImVec2(x, y), Brand::U32(Brand::Cream), f.label);
                    x += ts.x + 12.0f;
                    any = true;
                }

                if (!any)
                    dl->AddText(m_fText, 13.0f, ImVec2(paneX + 26, y),
                        Brand::U32(Brand::CreamDim), "no features yet");
            }

            dl->AddCircleFilled(ImVec2(paneX + 29, topY + paneH - 108), 3.5f,
                Brand::U32(g->supported ? Brand::Dot : Brand::CreamDim));
            dl->AddText(m_fText, 13.0f, ImVec2(paneX + 40, topY + paneH - 116), Brand::U32(Brand::CreamDim),
                g->supported ? "available" : "not wired up");

            const bool dis = !g->supported;
            ImGui::SetCursorScreenPos(ImVec2(paneX + 26, topY + paneH - 74));
            const bool clicked = ImGui::InvisibleButton("##launch", ImVec2(paneW - 52, 48));
            const bool hot = ImGui::IsItemHovered();

            const ImVec2 p = ImGui::GetItemRectMin();
            const ImVec2 q = ImGui::GetItemRectMax();

            dl->AddRectFilled(p, q, Brand::U32(dis ? Brand::Line : hot ? ImVec4(1, 1, 1, 1) : Brand::Cream), 24.0f);

            const char* lbl = "Launch";
            const ImVec2 ts = m_fText->CalcTextSizeA(16.0f, FLT_MAX, 0.0f, lbl);
            dl->AddText(m_fText, 16.0f, ImVec2(p.x + (q.x - p.x - ts.x) * 0.5f, p.y + 14.0f),
                Brand::U32(dis ? Brand::CreamDim : Brand::Bg), lbl);

            if (clicked && !dis) m_loaded = true;
            if (hot && !dis) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }

        dl->AddText(m_fText, 13.0f, ImVec2(kMargin, H - 28), Brand::U32(Brand::CreamDim), "1.5.0");
    }

    void LoaderWindow::DrawSettings(float a)
    {
        ImGuiIO& io = ImGui::GetIO();
        const float W = io.DisplaySize.x;
        const float H = io.DisplaySize.y;
        auto* dl = ImGui::GetWindowDrawList();

        dl->AddText(m_fBig, 30.0f, ImVec2(kMargin, 104), Brand::U32(Brand::Cream), "Settings");
        dl->AddText(m_fText, 15.0f, ImVec2(kMargin, 144),
            Brand::U32(Brand::CreamDim), "how the loader behaves");

        const float rowW = W - kMargin * 2;
        const float swX = W - kMargin - 46.0f;

        auto toggle = [&](const char* label, const char* note, bool& value, float y)
            {
                ImGui::SetCursorScreenPos(ImVec2(kMargin, y - 10));
                const bool clicked = ImGui::InvisibleButton(label, ImVec2(rowW, 48));
                const bool hot = ImGui::IsItemHovered();

                dl->AddText(m_fText, 16.0f, ImVec2(kMargin, y), Brand::U32(Brand::Cream), label);
                dl->AddText(m_fText, 13.0f, ImVec2(kMargin, y + 22), Brand::U32(Brand::CreamDim), note);

                const float py = y + 4.0f;
                dl->AddRectFilled(ImVec2(swX, py), ImVec2(swX + 46, py + 26),
                    Brand::U32(Brand::Cream, value ? 1.0f : 0.12f), 13.0f);
                dl->AddCircleFilled(ImVec2(value ? swX + 33 : swX + 13, py + 13), 9.5f,
                    Brand::U32(value ? Brand::Bg : Brand::Cream, value ? 1.0f : 0.55f));

                if (clicked) { value = !value; Config::Save(m_cfg); }
                if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            };

        dl->AddLine(ImVec2(kMargin, 182), ImVec2(W - kMargin, 182), Brand::U32(Brand::Cream, 0.10f), 1.0f);

        toggle("Attach on launch", "connect to roblox as soon as you press launch", m_cfg.attachOnLaunch, 206);
        toggle("Stream proof", "hide the menu from OBS and Discord capture", m_cfg.streamProof, 278);
        toggle("Keep console open", "leave the debug log visible behind the overlay", m_cfg.consoleOpen, 350);
        toggle("Close on launch", "shut the loader once the overlay starts", m_cfg.closeOnLaunch, 422);
        toggle("Auto downgrade", "offer an older client when yours has no offsets", m_cfg.autoDowngrade, 494);

        dl->AddText(m_fText, 13.0f, ImVec2(kMargin, H - 28), Brand::U32(Brand::CreamDim), "1.5.0");
    }

    void LoaderWindow::Submit()
    {
        if (m_pending.load()) return;

        m_err.clear();
        m_result = 0;

        if (!m_user[0] || !m_key[0])
        {
            m_err = "both fields required";
            m_result = 2;
            return;
        }

        m_pending = true;

        const std::string u = m_user;
        const std::string k = m_key;
        Verifier v = m_verify;
        Resolver r = m_resolve;

        std::thread([this, u, k, v, r]()
            {
                std::string err;
                const bool ok = v ? v(u, k, err) : true;

                m_threadErr = err;
                if (ok)
                {
                    m_userStr = u;
                    m_cfg.user = u;
                    m_cfg.pass = Config::Protect(k);
                    Config::Save(m_cfg);

                    std::string tag, why;
                    const VersionState st = r ? r(tag, why) : VersionState::Ok;

                    m_tag = tag;
                    m_reason = why;
                    m_state = st;

                    m_result = 1;
                    m_pendingW = 700;
                    m_pendingH = 420;

                    if (st == VersionState::Ok) { m_page = Page::Home; m_pendingW = 880; m_pendingH = 620; }
                    else m_page = Page::Outdated;
                }
                else
                {
                    m_result = 2;
                }
                m_pending = false;
            }).detach();
    }

    void LoaderWindow::Cleanup()
    {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();

        if (m_logo) { m_logo->Release(); m_logo = nullptr; }
        if (m_rtv) { m_rtv->Release(); m_rtv = nullptr; }
        if (m_swap) { m_swap->Release(); m_swap = nullptr; }
        if (m_ctx) { m_ctx->Release(); m_ctx = nullptr; }
        if (m_dev) { m_dev->Release(); m_dev = nullptr; }

        if (m_hwnd) { DestroyWindow(m_hwnd); m_hwnd = nullptr; }
        UnregisterClassW(Brand::WindowClass, GetModuleHandleW(nullptr));
    }

    bool LoaderWindow::RunBlocking()
    {
        MSG msg = {};

        while (m_running)
        {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&msg);
                DispatchMessage(&msg);
                if (msg.message == WM_QUIT) m_running = false;
            }

            if (!m_running) break;
            if (m_loaded && m_time > 0.90f) break;

            const float dt = ImGui::GetIO().DeltaTime;
            m_time += dt > 0.0f ? dt : 0.016f;

            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();

            Frame();

            ImGui::Render();

            const float clear[4] = { 0.035f, 0.035f, 0.031f, 1.00f };
            m_ctx->OMSetRenderTargets(1, &m_rtv, nullptr);
            m_ctx->ClearRenderTargetView(m_rtv, clear);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            ImGui::EndFrame();
            m_swap->Present(1, 0);
        }

        Config::Save(m_cfg);
        Cleanup();
        return m_loaded;
    }
}