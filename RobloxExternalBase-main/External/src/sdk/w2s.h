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

    // The camera cframe is one contiguous block: rotation at 0xd8, position at
    // 0xfc, which is 0xd8 + 36. One 48 byte read replaces the eleven separate
    // reads this used to do per projected point. It is captured once per frame and
    // every projection in that frame shares it.
    struct Snapshot
    {
        RBX::CFrame cf{};
        float fov = 0.0f;
        bool valid = false;
    };

    inline Snapshot g_cam;

    // EnumWindows per projection was the other half of the read cost. The window
    // only has to be found again when it goes away or a second has passed.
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

    inline bool Capture()
    {
        g_cam.valid = false;

        if (Globals::camera.Addr == 0) return false;

        const RBX::CFrame cf = memory->read<RBX::CFrame>(
            Globals::camera.Addr + Offsets::Camera::Rotation);
        const float fov = memory->read<float>(Globals::camera.Addr + Offsets::Camera::FieldOfView);

        const RBX::Vec3 pos = cf.GetPosition();
        const RBX::Vec3 right = cf.GetRightVector();

        if (!std::isfinite(pos.X) || !std::isfinite(pos.Y) || !std::isfinite(pos.Z)) return false;
        if (!std::isfinite(fov) || fov <= 0.0f) return false;

        const float rl = sqrtf(right.X * right.X + right.Y * right.Y + right.Z * right.Z);
        if (!std::isfinite(rl) || rl < 0.5f || rl > 1.5f) return false;

        g_cam.cf = cf;
        g_cam.fov = fov;
        g_cam.valid = true;
        return true;
    }

    inline bool WorldToScreen(const RBX::Vec3& worldPos, const RBX::Mat4& viewMatrix,
        const RBX::Vec2& dimensions, RBX::Vec2& screen) {
        (void)viewMatrix;

        // falls back to capturing inline, so a caller outside the frame order
        // still gets a correct projection instead of nothing
        if (!g_cam.valid && !Capture()) return false;

        const float screenW = dimensions.X;
        const float screenH = dimensions.Y;
        if (screenW <= 0.0f || screenH <= 0.0f) return false;

        // Roblox stores FieldOfView in degrees; accept either unit.
        float fovRad = g_cam.fov;
        if (fovRad > 3.2f) fovRad = fovRad * 3.14159265f / 180.0f;
        if (!std::isfinite(fovRad) || fovRad <= 0.01f || fovRad >= 3.1f) return false;

        // Columns, not rows: R[0][0]=rot[0], R[1][0]=rot[3], R[2][0]=rot[6]
        const RBX::Vec3 right = g_cam.cf.GetRightVector();
        const RBX::Vec3 up = g_cam.cf.GetUpVector();
        const RBX::Vec3 back = g_cam.cf.GetLookVector();
        const RBX::Vec3 camPos = g_cam.cf.GetPosition();

        const RBX::Vec3 rel{ worldPos.X - camPos.X, worldPos.Y - camPos.Y, worldPos.Z - camPos.Z };

        const float camX = rel.X * right.X + rel.Y * right.Y + rel.Z * right.Z;
        const float camY = rel.X * up.X + rel.Y * up.Y + rel.Z * up.Z;
        const float depth = -(rel.X * back.X + rel.Y * back.Y + rel.Z * back.Z);

        if (depth <= 0.5f) return false;

        const float tanHalf = tanf(fovRad * 0.5f);
        if (tanHalf <= 0.0f) return false;

        const float aspect = screenW / screenH;

        screen.X = (screenW * 0.5f) + (camX / (depth * tanHalf * aspect)) * (screenW * 0.5f);
        screen.Y = (screenH * 0.5f) - (camY / (depth * tanHalf)) * (screenH * 0.5f);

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