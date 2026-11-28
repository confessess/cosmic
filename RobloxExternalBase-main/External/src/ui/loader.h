#pragma once
#include <windows.h>
#include <d3d11.h>
#include <atomic>
#include <functional>
#include <string>

#include "../core/config/config.h"

struct ImFont;

namespace Loader
{
    using Verifier = std::function<bool(const std::string& user,
        const std::string& key,
        std::string& error)>;

    enum class Page { Login, Home, Settings };

    class LoaderWindow
    {
    public:
        void SetVerifier(Verifier v) { m_verify = std::move(v); }

        bool Initialize();
        bool RunBlocking();
        void Close() { m_running = false; }

        const std::string& Username() const { return m_userStr; }
        int SelectedGame() const { return m_selected; }

    private:
        static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
        LRESULT Handle(HWND, UINT, WPARAM, LPARAM);

        bool InitD3D(HWND);
        bool InitImGui(HWND);
        void Resize();
        void ResizeTo(int w, int h);
        void Cleanup();
        void Frame();
        void DrawLogin(float a);
        void DrawTopBar(float a);
        void DrawHome(float a);
        void DrawSettings(float a);
        void Submit();

        Verifier m_verify;
        HWND m_hwnd = nullptr;
        bool m_running = true;
        bool m_loaded = false;
        bool m_auto = false;

        ID3D11Device* m_dev = nullptr;
        ID3D11DeviceContext* m_ctx = nullptr;
        IDXGISwapChain* m_swap = nullptr;
        ID3D11RenderTargetView* m_rtv = nullptr;
        ID3D11ShaderResourceView* m_logo = nullptr;
        float m_logoAspect = 1.0f;

        ImFont* m_fText = nullptr;
        ImFont* m_fHead = nullptr;
        ImFont* m_fBig = nullptr;
        ImFont* m_fMid = nullptr;

        char m_user[64] = {};
        char m_key[128] = {};
        std::string m_userStr;
        std::string m_err;
        std::string m_threadErr;
        std::atomic<bool> m_pending{ false };
        std::atomic<int>  m_result{ 0 };
        float m_time = 0.0f;
        float m_lastW = 0.0f;
        float m_lastH = 0.0f;

        int m_pendingW = 0;
        int m_pendingH = 0;

        Config::Data m_cfg;
        Page m_page = Page::Login;
        int  m_selected = -1;
    };
}