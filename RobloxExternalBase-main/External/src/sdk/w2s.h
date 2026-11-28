#pragma once
#include "sdk.h"
#include "window.h"
#include "../core/globals/globals.h"
#include <cmath>

namespace W2S {

    namespace Debug {
        inline RBX::Vec3 lastCamPos{};
        inline RBX::Vec3 lastWorldPos{};
        inline float lastDepth = 0.0f;
        inline float lastCamX = 0.0f;
        inline float lastCamY = 0.0f;
        inline float lastFov = 0.0f;
        inline RBX::Vec2 lastScreen{};
        inline bool lastOk = false;
        inline const char* lastReason = "none";
        inline unsigned long long calls = 0;
        inline unsigned long long rejects = 0;
    }

    inline bool WorldToScreen(const RBX::Vec3& worldPos, const RBX::Mat4& viewMatrix,
        const RBX::Vec2& dimensions, RBX::Vec2& screen) {
        (void)viewMatrix;

        ++Debug::calls;

        const float screenW = dimensions.X;
        const float screenH = dimensions.Y;
        if (screenW <= 0.0f || screenH <= 0.0f) { Debug::lastReason = "dims"; ++Debug::rejects; return false; }
        if (Globals::camera.Addr == 0) { Debug::lastReason = "camera-null"; ++Debug::rejects; return false; }

        const auto camPos = memory->read<RBX::Vec3>(Globals::camera.Addr + Offsets::Camera::Position);

        float rot[9]{};
        for (int i = 0; i < 9; ++i)
            rot[i] = memory->read<float>(Globals::camera.Addr + Offsets::Camera::Rotation + i * 4);

        float fov = memory->read<float>(Globals::camera.Addr + Offsets::Camera::FieldOfView);

        if (!std::isfinite(camPos.X) || !std::isfinite(camPos.Y) || !std::isfinite(camPos.Z)) { Debug::lastReason = "campos-nan"; ++Debug::rejects; return false; }
        if (!std::isfinite(fov) || fov <= 0.0f) { Debug::lastReason = "fov-nan"; ++Debug::rejects; return false; }

        // Roblox stores FieldOfView in degrees; accept either unit.
        float fovRad = fov;
        if (fovRad > 3.2f) fovRad = fovRad * 3.14159265f / 180.0f;
        if (!std::isfinite(fovRad) || fovRad <= 0.01f || fovRad >= 3.1f) { Debug::lastReason = "fov-range"; ++Debug::rejects; return false; }

        // Columns, not rows: R[0][0]=rot[0], R[1][0]=rot[3], R[2][0]=rot[6]
        const RBX::Vec3 right{ rot[0], rot[3], rot[6] };
        const RBX::Vec3 up{ rot[1], rot[4], rot[7] };
        const RBX::Vec3 back{ rot[2], rot[5], rot[8] };

        const float rightLen = sqrtf(right.X * right.X + right.Y * right.Y + right.Z * right.Z);
        if (!std::isfinite(rightLen) || rightLen < 0.5f || rightLen > 1.5f) { Debug::lastReason = "rot-invalid"; ++Debug::rejects; return false; }

        const RBX::Vec3 rel{ worldPos.X - camPos.X, worldPos.Y - camPos.Y, worldPos.Z - camPos.Z };

        const float camX = rel.X * right.X + rel.Y * right.Y + rel.Z * right.Z;
        const float camY = rel.X * up.X + rel.Y * up.Y + rel.Z * up.Z;
        const float depth = -(rel.X * back.X + rel.Y * back.Y + rel.Z * back.Z);

        Debug::lastCamPos = camPos;
        Debug::lastWorldPos = worldPos;
        Debug::lastDepth = depth;
        Debug::lastCamX = camX;
        Debug::lastCamY = camY;
        Debug::lastFov = fov;

        if (depth <= 0.5f) { Debug::lastReason = "behind"; ++Debug::rejects; return false; }

        const float tanHalf = tanf(fovRad * 0.5f);
        if (tanHalf <= 0.0f) { Debug::lastReason = "tan"; ++Debug::rejects; return false; }

        const float aspect = screenW / screenH;

        screen.X = (screenW * 0.5f) + (camX / (depth * tanHalf * aspect)) * (screenW * 0.5f);
        screen.Y = (screenH * 0.5f) - (camY / (depth * tanHalf)) * (screenH * 0.5f);

        if (!std::isfinite(screen.X) || !std::isfinite(screen.Y)) { Debug::lastReason = "screen-nan"; ++Debug::rejects; return false; }

        Debug::lastScreen = screen;
        Debug::lastOk = true;
        Debug::lastReason = "ok";
        return true;
    }

    inline bool WorldToScreen(const RBX::Vec3& worldPos, const RBX::Mat4& viewMatrix, RBX::Vec2& screen) {
        HWND robloxWindow = WindowUtil::FindForProcess(memory->get_process_id());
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