#pragma once
#include "sdk.h"
#include "window.h"
#include "../core/globals/globals.h"
#include <atomic>
#include <cstdint>
#include <cmath>

namespace Perf {
    inline std::atomic<float> readMs{ 0.0f };
    inline std::atomic<float> frameMs{ 0.0f };
    inline std::atomic<uint64_t> frames{ 0 };
}

namespace W2S {

    struct Snapshot
    {
        RBX::CFrame cf{};
        float fov = 0.0f;
        bool valid = false;
    };

    inline Snapshot g_cam;

    inline HWND GameWindow()
    {
        static HWND hwnd = nullptr;
        static uint64_t next = 0;

        const uint64_t now = GetTickCount64();
        if (hwnd && IsWindow(hwnd) && now < next) return hwnd;

        next = now + 1000;
        hwnd = WindowUtil::FindForProcess(memory->get_process_id());
        return hwnd;
    }

    // kept for callers that want a camera snapshot, but projection below no
    // longer depends on it: the camera cframe offsets moved on this build
    inline bool Capture()
    {
        g_cam.valid = false;

        if (Globals::camera.Addr == 0) return false;

        const RBX::CFrame cf = memory->read<RBX::CFrame>(
            Globals::camera.Addr + Offsets::Camera::Rotation);
        const float fov = memory->read<float>(Globals::camera.Addr + Offsets::Camera::FieldOfView);

        const RBX::Vec3 pos = cf.GetPosition();
        if (!std::isfinite(pos.X) || !std::isfinite(pos.Y) || !std::isfinite(pos.Z)) return false;

        g_cam.cf = cf;
        g_cam.fov = fov;
        g_cam.valid = true;
        return true;
    }

    // row-major view-projection: translation sits in [3]/[7]/[11], the w row in
    // [12..15]. same convention RenderEngine::WorldToViewport already uses
    inline bool WorldToScreen(const RBX::Vec3& worldPos, const RBX::Mat4& m,
        const RBX::Vec2& dimensions, RBX::Vec2& screen) {

        const float screenW = dimensions.X;
        const float screenH = dimensions.Y;
        if (screenW <= 0.0f || screenH <= 0.0f) return false;

        const float x = worldPos.X * m.data[0] + worldPos.Y * m.data[1] + worldPos.Z * m.data[2] + m.data[3];
        const float y = worldPos.X * m.data[4] + worldPos.Y * m.data[5] + worldPos.Z * m.data[6] + m.data[7];
        const float w = worldPos.X * m.data[12] + worldPos.Y * m.data[13] + worldPos.Z * m.data[14] + m.data[15];

        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w)) return false;
        if (w < 0.1f) return false;

        const float ndcX = x / w;
        const float ndcY = y / w;

        screen.X = (screenW * 0.5f) * ndcX + (screenW * 0.5f);
        screen.Y = -(screenH * 0.5f) * ndcY + (screenH * 0.5f);

        return std::isfinite(screen.X) && std::isfinite(screen.Y);
    }

    inline bool WorldToScreen(const RBX::Vec3& worldPos, const RBX::Mat4& viewMatrix, RBX::Vec2& screen) {
        HWND robloxWindow = GameWindow();
        RECT clientRect{};
        if (!robloxWindow || !GetClientRect(robloxWindow, &clientRect))
            return false;

        const RBX::Vec2 dimensions{
            static_cast<float>(clientRect.right - clientRect.left),
            static_cast<float>(clientRect.bottom - clientRect.top)
        };
        return WorldToScreen(worldPos, viewMatrix, dimensions, screen);
    }

    inline RBX::Vec2 WorldToScreen(const RBX::Vec3& worldPos, const RBX::Mat4& viewMatrix) {
        RBX::Vec2 screen{};
        WorldToScreen(worldPos, viewMatrix, screen);
        return screen;
    }
}