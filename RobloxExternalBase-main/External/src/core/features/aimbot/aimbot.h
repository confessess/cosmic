#pragma once
#include "../../../sdk/w2s.h"
#include "../../../Core/Cache/Cache.h"
#include "../../../Core/variables/variables.h"
#include "../../../Core/features/visuals/visuals.h"
#include "../../../Core/globals/globals.h"
#include "../../../Core/config/whitelist.h"
#include "../../../sdk/sdk.h"
#include <windows.h>
#include <cmath>
#include <algorithm>
#include <atomic>
#include <thread>

#pragma comment(lib, "winmm.lib")

namespace Aimbot {

    inline uintptr_t lockedPlayerAddr = 0;
    inline uintptr_t lockedCharAddr = 0;
    inline uintptr_t lockedRootAddr = 0;

    inline bool smoothingOn = true;
    inline bool stickyAim = false;
    inline bool unlockOnKill = false;
    inline bool deadCheck = true;

    // 0 cursor, 1 distance, 2 screen centre
    inline int targetMethod = 0;

    inline bool prediction = false;
    inline float predictionMs = 0.0f;
    inline int predictionCurve = 0;

    // debug
    inline int   dbgState = 0;
    inline float dbgDx = 0.0f;
    inline float dbgDy = 0.0f;
    inline float dbgDist = 0.0f;
    inline int   dbgCandidates = 0;
    inline int   dbgSteps = 0;

    inline float accX = 0.0f;
    inline float accY = 0.0f;

    inline bool accelOff = false;
    inline bool haveOrigAccel = false;
    inline int origAccel[3] = { 1, 6, 10 };

    inline std::atomic<bool> g_run{ false };

    struct Track {
        RBX::Vec3 pos{};
        ULONGLONG t = 0;
        bool valid = false;
    };

    inline Track g_track;
    inline RBX::Vec3 g_vel{};

    inline bool Instant() { return !smoothingOn || variables::Aimbot::smoothing <= 0.0f; }

    inline const char* CurveName(int i)
    {
        static const char* n[] = { "Linear", "Exponential", "Quadratic", "Logarithmic", "Ease out", "Smooth", "Constant" };
        return (i >= 0 && i < 7) ? n[i] : n[0];
    }

    inline float CurveFactor(int curve, float d)
    {
        d = std::clamp(d, 0.0f, 1.0f);
        switch (curve) {
        case 1: return d * d;
        case 2: return d * d * d;
        case 3: return sqrtf(d);
        case 4: return 1.0f - (1.0f - d) * (1.0f - d);
        case 5: return d * d * (3.0f - 2.0f * d);
        case 6: return 1.0f;
        default: return d;
        }
    }

    inline void DisableAccel()
    {
        if (accelOff) return;
        if (!haveOrigAccel) {
            SystemParametersInfoA(SPI_GETMOUSE, 0, origAccel, 0);
            haveOrigAccel = true;
        }
        int off[3] = { 0, 0, 0 };
        SystemParametersInfoA(SPI_SETMOUSE, 0, off, SPIF_SENDCHANGE);
        accelOff = true;
    }

    inline void RestoreAccel()
    {
        if (!accelOff) return;
        SystemParametersInfoA(SPI_SETMOUSE, 0, origAccel, SPIF_SENDCHANGE);
        accelOff = false;
    }

    inline void MoveMouse(float x, float y)
    {
        accX += x;
        accY += y;

        const LONG mx = static_cast<LONG>(accX);
        const LONG my = static_cast<LONG>(accY);
        if (mx == 0 && my == 0) return;

        accX -= static_cast<float>(mx);
        accY -= static_cast<float>(my);

        INPUT input = { 0 };
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = MOUSEEVENTF_MOVE;
        input.mi.dx = mx;
        input.mi.dy = my;
        SendInput(1, &input, sizeof(INPUT));
    }

    inline void Click()
    {
        INPUT in[2] = {};
        in[0].type = INPUT_MOUSE;
        in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        in[1].type = INPUT_MOUSE;
        in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        SendInput(2, in, sizeof(INPUT));
    }

    // ---- camera output ---------------------------------------------------
    // the camera path owns its own rotation. it is seeded once from the real
    // camera on press and then converged with a time-based exponential, so the
    // game's controller cannot pull it backwards and the speed is frame rate
    // independent. writing from the live matrix every frame is what made the
    // first attempt feel mushy.
    struct Quat { float w, x, y, z; };

    struct CamState {
        bool active = false;
        Quat cur{ 1.0f, 0.0f, 0.0f, 0.0f };
        LONGLONG last = 0;
    };

    inline CamState cam;
    inline int savedCamType = -1;

    inline void ReleaseCam()
    {
        cam.active = false;
        cam.last = 0;
    }

    inline Quat QNorm(Quat q)
    {
        const float m = sqrtf(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
        if (m <= 1e-6f) return Quat{ 1.0f, 0.0f, 0.0f, 0.0f };
        const float k = 1.0f / m;
        return Quat{ q.w * k, q.x * k, q.y * k, q.z * k };
    }

    // column-major in: m[0..2] right, m[3..5] up, m[6..8] back
    inline Quat QFromMat(const float* m)
    {
        const float m00 = m[0], m01 = m[3], m02 = m[6];
        const float m10 = m[1], m11 = m[4], m12 = m[7];
        const float m20 = m[2], m21 = m[5], m22 = m[8];
        const float tr = m00 + m11 + m22;
        Quat q{};
        if (tr > 0.0f) {
            const float s = sqrtf(tr + 1.0f) * 2.0f;
            q.w = 0.25f * s;
            q.x = (m21 - m12) / s;
            q.y = (m02 - m20) / s;
            q.z = (m10 - m01) / s;
        }
        else if (m00 > m11 && m00 > m22) {
            const float s = sqrtf(1.0f + m00 - m11 - m22) * 2.0f;
            q.w = (m21 - m12) / s;
            q.x = 0.25f * s;
            q.y = (m01 + m10) / s;
            q.z = (m02 + m20) / s;
        }
        else if (m11 > m22) {
            const float s = sqrtf(1.0f + m11 - m00 - m22) * 2.0f;
            q.w = (m02 - m20) / s;
            q.x = (m01 + m10) / s;
            q.y = 0.25f * s;
            q.z = (m12 + m21) / s;
        }
        else {
            const float s = sqrtf(1.0f + m22 - m00 - m11) * 2.0f;
            q.w = (m10 - m01) / s;
            q.x = (m02 + m20) / s;
            q.y = (m12 + m21) / s;
            q.z = 0.25f * s;
        }
        return QNorm(q);
    }

    inline void QToMat(const Quat& q, float* m)
    {
        const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
        m[0] = 1.0f - 2.0f * (yy + zz); m[1] = 2.0f * (xy + wz);       m[2] = 2.0f * (xz - wy);
        m[3] = 2.0f * (xy - wz);        m[4] = 1.0f - 2.0f * (xx + zz); m[5] = 2.0f * (yz + wx);
        m[6] = 2.0f * (xz + wy);        m[7] = 2.0f * (yz - wx);       m[8] = 1.0f - 2.0f * (xx + yy);
    }

    inline Quat QSlerp(Quat a, Quat b, float t)
    {
        if (t >= 1.0f) return QNorm(b);

        float d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
        if (d < 0.0f) {
            b.w = -b.w; b.x = -b.x; b.y = -b.y; b.z = -b.z;
            d = -d;
        }
        if (d > 0.9995f) {
            return QNorm(Quat{
                a.w + (b.w - a.w) * t, a.x + (b.x - a.x) * t,
                a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t });
        }
        const float th = acosf(std::clamp(d, -1.0f, 1.0f));
        const float sn = sinf(th);
        if (fabsf(sn) < 1e-6f) return b;
        const float ka = sinf((1.0f - t) * th) / sn;
        const float kb = sinf(t * th) / sn;
        return QNorm(Quat{
            a.w * ka + b.w * kb, a.x * ka + b.x * kb,
            a.y * ka + b.y * kb, a.z * ka + b.z * kb });
    }

    // back = -dir, right = up_world x back, up = back x right
    inline bool QBasis(const RBX::Vec3& dir, Quat& out)
    {
        const RBX::Vec3 back{ -dir.X, -dir.Y, -dir.Z };
        const RBX::Vec3 upWorld{ 0.0f, 1.0f, 0.0f };

        RBX::Vec3 right{
            upWorld.Y * back.Z - upWorld.Z * back.Y,
            upWorld.Z * back.X - upWorld.X * back.Z,
            upWorld.X * back.Y - upWorld.Y * back.X };

        const float rl = sqrtf(right.X * right.X + right.Y * right.Y + right.Z * right.Z);
        if (rl < 1e-4f) {
            right = RBX::Vec3{ 1.0f, 0.0f, 0.0f };
        }
        else {
            right.X /= rl; right.Y /= rl; right.Z /= rl;
        }

        const RBX::Vec3 up{
            back.Y * right.Z - back.Z * right.Y,
            back.Z * right.X - back.X * right.Z,
            back.X * right.Y - back.Y * right.X };

        float m[9] = {
            right.X, right.Y, right.Z,
            up.X,    up.Y,    up.Z,
            back.X,  back.Y,  back.Z };
        out = QFromMat(m);
        return true;
    }

    // 6 = Scriptable. stops the camera controller overwriting our rotation.
    // re-asserted every frame because plenty of games set CameraType back to
    // Custom on their own schedule.
    inline void HoldCameraType(bool on)
    {
        if (Globals::camera.Addr == 0) return;
        const uintptr_t a = Globals::camera.Addr + Offsets::Camera::CameraType;

        if (on) {
            if (savedCamType < 0) savedCamType = memory->read<int>(a);
            if (memory->read<int>(a) != 6) memory->write<int>(a, 6);
        }
        else if (savedCamType >= 0) {
            if (memory->read<int>(a) == 6) memory->write<int>(a, savedCamType);
            savedCamType = -1;
        }
    }

    inline RBX::RbxInstance PickPart(RBX::RbxInstance character, uintptr_t rootAddr);
    inline void UpdateTrack(RBX::Vec3 pos);
    inline float LeadTime(RBX::Vec3 pos);

    inline bool TargetWorldPos(uintptr_t charAddr, uintptr_t rootAddr, RBX::Vec3& out)
    {
        RBX::RbxInstance part = PickPart(RBX::RbxInstance(charAddr), rootAddr);
        if (part.Addr == 0) return false;

        RBX::Vec3 pos = part.GetPos();
        UpdateTrack(pos);

        const float lead = (std::min)(LeadTime(pos), 0.06f);
        if (lead > 0.0f) {
            pos.X += g_vel.X * lead;
            pos.Y += g_vel.Y * lead;
            pos.Z += g_vel.Z * lead;
        }

        out = pos;
        return true;
    }

    inline void RunCameraAim()
    {
        if (Globals::camera.Addr == 0) { ReleaseCam(); return; }

        LARGE_INTEGER now{}, freq{};
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&freq);

        // seed once from the real camera, then own the rotation
        if (!cam.active) {
            const rbx::matrix3_t cur = memory->read<rbx::matrix3_t>(Globals::camera.Addr + Offsets::Camera::Rotation);
            cam.cur = QFromMat(cur.data);
            cam.active = true;
            cam.last = now.QuadPart;
            dbgState = 5;
            return;
        }

        float dt = static_cast<float>(now.QuadPart - cam.last) / static_cast<float>(freq.QuadPart);
        cam.last = now.QuadPart;
        dt = std::clamp(dt, 0.0005f, 0.1f);

        // our own writes are what should be in memory. if it reads back far from
        // where we put it, something else moved the camera, so follow it
        {
            const rbx::matrix3_t live = memory->read<rbx::matrix3_t>(Globals::camera.Addr + Offsets::Camera::Rotation);

            const Quat seen = QFromMat(live.data);
            const float dot = fabsf(seen.w * cam.cur.w + seen.x * cam.cur.x +
                seen.y * cam.cur.y + seen.z * cam.cur.z);

            if (dot < 0.6f) {
                cam.cur = seen;
                cam.last = now.QuadPart;
                dbgState = 9;
                return;
            }
        }

        RBX::Vec3 target{};
        if (!TargetWorldPos(lockedCharAddr, lockedRootAddr, target)) { dbgState = 6; return; }

        const RBX::Vec3 camPos = memory->read<RBX::Vec3>(Globals::camera.Addr + Offsets::Camera::Position);
        RBX::Vec3 dir{ target.X - camPos.X, target.Y - camPos.Y, target.Z - camPos.Z };

        const float len = sqrtf(dir.X * dir.X + dir.Y * dir.Y + dir.Z * dir.Z);
        if (len < 0.05f) { dbgState = 3; return; }
        dir.X /= len; dir.Y /= len; dir.Z /= len;

        Quat want{};
        QBasis(dir, want);

        // smoothing slider 0..20 maps to a 0..0.2s time constant. 0 is a hard snap.
        float alpha = 1.0f;
        if (smoothingOn && variables::Aimbot::smoothing > 0.0f) {
            const float tau = std::clamp(variables::Aimbot::smoothing / 20.0f, 0.0f, 1.0f) * 0.20f;
            alpha = tau <= 0.0001f ? 1.0f : 1.0f - expf(-dt / tau);
        }
        cam.cur = QSlerp(cam.cur, want, alpha);

        // one 36 byte write, not nine 4 byte writes. a matrix caught halfway
        // through by the game thread is not orthonormal and sends the camera
        // somewhere random.
        rbx::matrix3_t out{};
        QToMat(cam.cur, out.data);
        memory->write<rbx::matrix3_t>(Globals::camera.Addr + Offsets::Camera::Rotation, out);

        dbgState = 8;
    }

    inline void ClearLock()
    {
        lockedPlayerAddr = 0;
        lockedCharAddr = 0;
        lockedRootAddr = 0;
        accX = 0.0f;
        accY = 0.0f;
        g_track.valid = false;
        g_vel = RBX::Vec3{};
    }

    inline void Release()
    {
        ClearLock();
        RestoreAccel();
        ReleaseCam();
    }

    inline float GetDistance2D(RBX::Vec2 a, RBX::Vec2 b) {
        float dx = a.X - b.X;
        float dy = a.Y - b.Y;
        return sqrtf(dx * dx + dy * dy);
    }

    inline bool KeyDown()
    {
        const int k = variables::Aimbot::aimbotKey;
        if (k <= 0) return false;
        return (GetAsyncKeyState(k) & 0x8000) != 0;
    }

    inline bool StillCached(uintptr_t playerAddr)
    {
        if (playerAddr == 0) return false;
        for (auto& plr : PlayerCache::players) {
            if (!plr.isValid) continue;
            if (plr.playerAddr == playerAddr) return true;
        }
        return false;
    }

    // render thread only: validates the lock against the cache and re-points it at
    // the current character, so a respawn or a streamed-in model can't leave the
    // worker projecting a dead address
    inline bool RefreshLock()
    {
        if (lockedPlayerAddr == 0) return false;

        for (auto& plr : PlayerCache::players) {
            if (!plr.isValid) continue;
            if (plr.playerAddr != lockedPlayerAddr) continue;

            if (variables::teamCheck && plr.teamAddr != 0 && plr.teamAddr == PlayerCache::localPlayerTeam) return false;
            if (Whitelist::ignore && Whitelist::Contains(plr.name)) return false;

            if (plr.characterAddr != lockedCharAddr) {
                lockedCharAddr = plr.characterAddr;
                lockedRootAddr = plr.rootPartAddr;
                g_track.valid = false;
                g_vel = RBX::Vec3{};
            }
            else if (plr.rootPartAddr != lockedRootAddr) {
                lockedRootAddr = plr.rootPartAddr;
            }

            return lockedCharAddr != 0;
        }

        return false;
    }

    inline bool LocalPos(RBX::Vec3& out)
    {
        auto ch = Globals::localPlayer.GetModelRef();
        if (ch.Addr == 0) return false;
        auto root = ch.FindChild("HumanoidRootPart");
        if (root.Addr == 0) return false;
        out = root.GetPos();
        return true;
    }

    inline bool Dead(RBX::RbxInstance character)
    {
        auto hum = character.FindChildByClass("Humanoid");
        if (hum.Addr == 0) return true;
        return memory->read<float>(hum.Addr + Offsets::Humanoid::Health) <= 0.0f;
    }

    inline bool Skip(uintptr_t playerAddr, RBX::RbxInstance character)
    {
        if (deadCheck && Dead(character)) return true;
        return false;
    }

    // 0 head, 1 root, 2 whichever is closer to us
    inline RBX::RbxInstance PickPart(RBX::RbxInstance character, uintptr_t rootAddr)
    {
        if (variables::Aimbot::aimTarget == 0) return character.FindChild("Head");

        if (variables::Aimbot::aimTarget == 2) {
            auto head = character.FindChild("Head");
            RBX::Vec3 me{};
            if (head.Addr == 0 || rootAddr == 0 || !LocalPos(me)) return RBX::RbxInstance(rootAddr);

            const RBX::Vec3 hp = head.GetPos();
            const RBX::Vec3 rp = RBX::RbxInstance(rootAddr).GetPos();

            const float dh = sqrtf((hp.X - me.X) * (hp.X - me.X) + (hp.Y - me.Y) * (hp.Y - me.Y) + (hp.Z - me.Z) * (hp.Z - me.Z));
            const float dr = sqrtf((rp.X - me.X) * (rp.X - me.X) + (rp.Y - me.Y) * (rp.Y - me.Y) + (rp.Z - me.Z) * (rp.Z - me.Z));

            return dh <= dr ? head : RBX::RbxInstance(rootAddr);
        }

        return RBX::RbxInstance(rootAddr);
    }

    inline void UpdateTrack(RBX::Vec3 pos)
    {
        const ULONGLONG now = GetTickCount64();

        if (!g_track.valid) {
            g_track.pos = pos;
            g_track.t = now;
            g_track.valid = true;
            return;
        }

        const float dt = static_cast<float>(now - g_track.t) / 1000.0f;
        if (dt < 0.0015f) return;

        if (dt > 0.2f) {
            g_track.pos = pos;
            g_track.t = now;
            return;
        }

        float vx = (pos.X - g_track.pos.X) / dt;
        float vy = (pos.Y - g_track.pos.Y) / dt;
        float vz = (pos.Z - g_track.pos.Z) / dt;

        const float speed = sqrtf(vx * vx + vy * vy + vz * vz);
        if (speed > 80.0f) {
            const float k = 80.0f / speed;
            vx *= k;
            vy *= k;
            vz *= k;
        }

        g_vel = RBX::Vec3{ vx, vy, vz };

        g_track.pos = pos;
        g_track.t = now;
    }

    // seconds of lead, shaped by the curve and scaled down up close
    inline float LeadTime(RBX::Vec3 pos)
    {
        if (!prediction || predictionMs <= 0.0f) return Instant() ? 0.0f : Visuals::espLeadMs / 1000.0f;

        float d = 0.5f;
        RBX::Vec3 me{};
        if (LocalPos(me)) {
            const float dist = sqrtf((pos.X - me.X) * (pos.X - me.X) + (pos.Y - me.Y) * (pos.Y - me.Y) + (pos.Z - me.Z) * (pos.Z - me.Z));
            d = dist / 150.0f;
        }

        return (predictionMs / 1000.0f) * CurveFactor(predictionCurve, d);
    }

    inline bool Project(RBX::Vec3 pos, const RBX::Mat4& viewMatrix, float screenW, float screenH, RBX::Vec2& out)
    {
        const RBX::Vec2 screen = W2S::WorldToScreen(pos, viewMatrix);

        if (screen.X == 0.0f && screen.Y == 0.0f) return false;
        if (screen.X < 0.0f || screen.Y < 0.0f || screen.X > screenW || screen.Y > screenH) return false;

        out = screen;
        return true;
    }

    inline bool ProjectTarget(RBX::RbxInstance character, uintptr_t rootAddr,
        const RBX::Mat4& viewMatrix, float screenW, float screenH, RBX::Vec2& out)
    {
        RBX::RbxInstance part = PickPart(character, rootAddr);
        if (part.Addr == 0) return false;
        return Project(part.GetPos(), viewMatrix, screenW, screenH, out);
    }

    // addresses are passed in rather than read from the globals, so the render
    // thread can clear or repoint the lock mid-tick without the worker noticing
    inline bool ProjectLocked(uintptr_t charAddr, uintptr_t rootAddr,
        const RBX::Mat4& viewMatrix, float screenW, float screenH, RBX::Vec2& out)
    {
        RBX::RbxInstance part = PickPart(RBX::RbxInstance(charAddr), rootAddr);
        if (part.Addr == 0) return false;

        RBX::Vec3 pos = part.GetPos();
        UpdateTrack(pos);

        const float lead = (std::min)(LeadTime(pos), 0.06f);
        if (lead > 0.0f) {
            pos.X += g_vel.X * lead;
            pos.Y += g_vel.Y * lead;
            pos.Z += g_vel.Z * lead;
        }

        return Project(pos, viewMatrix, screenW, screenH, out);
    }

    inline void Worker()
    {
        const float screenW = static_cast<float>(GetSystemMetrics(SM_CXSCREEN));
        const float screenH = static_cast<float>(GetSystemMetrics(SM_CYSCREEN));
        const float packetLimit = (std::max)(screenW, screenH) * 0.95f;
        const float chunk = 120.0f;

        // share of the remaining distance spent per packet. the camera only
        // applies a delta on its next frame, so spending the whole distance
        // every millisecond outruns it and the surplus comes straight back as
        // shake. the cursor accumulates the sends, so half per packet still
        // closes the whole distance inside a single frame.
        const float gain = 0.5f;

        LARGE_INTEGER freq{};
        QueryPerformanceFrequency(&freq);
        const LONGLONG interval = freq.QuadPart / 1000;
        LONGLONG last = 0;

        float virtX = 0.0f;
        float virtY = 0.0f;
        bool virtValid = false;
        POINT lastReal{ -32768, -32768 };
        ULONGLONG lastChange = 0;
        uintptr_t lastChar = 0;

        while (g_run.load()) {
            if (!variables::Aimbot::enabled || !Instant()) { virtValid = false; Sleep(2); continue; }

            // camera mode is driven from the render thread, not here
            if (variables::Aimbot::aimMethod != 0) { virtValid = false; Sleep(2); continue; }

            // the cache belongs to the render thread, so the lock addresses are
            // read here but never validated against the vector
            const uintptr_t chAddr = lockedCharAddr;
            const uintptr_t rtAddr = lockedRootAddr;

            if (chAddr == 0) { virtValid = false; lastChar = 0; Sleep(1); continue; }

            // a fresh lock fires straight away instead of waiting out the gate
            if (chAddr != lastChar) { virtValid = false; lastChar = chAddr; last = 0; }

            if (!KeyDown()) { virtValid = false; Sleep(1); continue; }

            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            if (now.QuadPart - last < interval) { Sleep(0); continue; }

            HWND game = FindWindowW(nullptr, L"Roblox");
            if (!game) { virtValid = false; Sleep(1); continue; }

            // roblox only takes the input while it is the focused window
            if (GetForegroundWindow() != game) { virtValid = false; Sleep(2); continue; }

            const RBX::Mat4 vm = Globals::renderEngine.GetViewMat();

            POINT cur;
            GetCursorPos(&cur);
            ScreenToClient(game, &cur);

            const ULONGLONG tick = GetTickCount64();

            // the cursor lags our own SendInput, but it is also the only proof the
            // game accepted the movement. follow it whenever it actually changes;
            // only fall back to the last known spot once it has stalled.
            if (cur.x != lastReal.x || cur.y != lastReal.y) {
                lastReal = cur;
                lastChange = tick;
                virtX = static_cast<float>(cur.x);
                virtY = static_cast<float>(cur.y);
                virtValid = true;
            }
            else if (!virtValid || tick - lastChange > 6) {
                virtX = static_cast<float>(cur.x);
                virtY = static_cast<float>(cur.y);
                virtValid = true;
                lastChange = tick;
            }

            RBX::Vec2 sp{};
            if (!ProjectLocked(chAddr, rtAddr, vm, screenW, screenH, sp)) { Sleep(0); continue; }

            float sx = sp.X - virtX;
            float sy = sp.Y - virtY;

            dbgDx = sx;
            dbgDy = sy;

            last = now.QuadPart;

            if (fabsf(sx) < 1.0f && fabsf(sy) < 1.0f) { dbgState = 7; Sleep(0); continue; }

            const float mag = sqrtf(sx * sx + sy * sy);
            if (mag > packetLimit) {
                const float k = packetLimit / mag;
                sx *= k;
                sy *= k;
            }

            sx *= gain;
            sy *= gain;

            // spend the whole remaining distance this tick. the game applies what
            // it will take and the next tick only cleans up whatever it clamped,
            // instead of the remainder waiting for a following frame.
            float leftX = sx;
            float leftY = sy;

            for (int i = 0; i < 32; ++i) {
                if (fabsf(leftX) < 1.0f && fabsf(leftY) < 1.0f) break;

                float cx = leftX;
                float cy = leftY;
                const float m = sqrtf(cx * cx + cy * cy);
                if (m > chunk) {
                    const float k = chunk / m;
                    cx *= k;
                    cy *= k;
                }

                MoveMouse(cx, cy);
                leftX -= cx;
                leftY -= cy;
            }

            virtX = sp.X - leftX;
            virtY = sp.Y - leftY;

            ++dbgSteps;
            dbgState = 8;

            Sleep(0);
        }
    }

    inline void EnsureStarted()
    {
        if (g_run.load()) return;
        timeBeginPeriod(1);
        g_run.store(true);
        std::thread(Worker).detach();
    }

    inline void Stop()
    {
        if (!g_run.exchange(false)) return;
        timeEndPeriod(1);
        Release();
    }

    inline void RunAimbot(const RBX::Mat4& viewMatrix) {
        EnsureStarted();

        if (!variables::Aimbot::enabled) { dbgState = 0; Release(); return; }
        if (variables::Aimbot::aimbotKey <= 0) { dbgState = 2; ClearLock(); RestoreAccel(); ReleaseCam(); return; }

        const bool cameraMode = variables::Aimbot::aimMethod == 1;
        const bool holding = KeyDown();

        // engaged for the whole time camera mode is selected, so the controller
        // is already out of the way before you press the key
        HoldCameraType(cameraMode && variables::Aimbot::cameraScriptable);

        if (!holding) { dbgState = 1; Release(); return; }

        if (lockedPlayerAddr != 0 && !RefreshLock())
            ClearLock();

        if (!cameraMode) DisableAccel();

        const bool instant = Instant();

        const float screenW = static_cast<float>(GetSystemMetrics(SM_CXSCREEN));
        const float screenH = static_cast<float>(GetSystemMetrics(SM_CYSCREEN));

        HWND game = FindWindowW(nullptr, L"Roblox");

        POINT mouseScreen;
        GetCursorPos(&mouseScreen);

        POINT mouseClient = mouseScreen;
        if (game) ScreenToClient(game, &mouseClient);

        const RBX::Vec2 aimCenter = { static_cast<float>(mouseClient.x), static_cast<float>(mouseClient.y) };
        const RBX::Vec2 viewCentre = { screenW * 0.5f, screenH * 0.5f };

        if (lockedPlayerAddr == 0 || !stickyAim) {
            dbgState = 3;
            dbgCandidates = 0;

            float best = 999999.0f;
            uintptr_t bestAddr = 0;
            uintptr_t bestChar = 0;
            uintptr_t bestRoot = 0;

            RBX::Vec3 me{};
            const bool haveMe = LocalPos(me);

            for (auto& plr : PlayerCache::players) {
                if (!plr.isValid) continue;
                if (variables::teamCheck && plr.teamAddr != 0 && plr.teamAddr == PlayerCache::localPlayerTeam) continue;
                if (Whitelist::ignore && Whitelist::Contains(plr.name)) continue;

                RBX::RbxInstance ch(plr.characterAddr);
                if (Skip(plr.playerAddr, ch)) continue;

                RBX::RbxInstance part = PickPart(ch, plr.rootPartAddr);
                if (part.Addr == 0) continue;

                const RBX::Vec3 wp = part.GetPos();
                RBX::Vec2 screen{};
                if (!Project(wp, viewMatrix, screenW, screenH, screen)) continue;

                ++dbgCandidates;

                float score = 0.0f;
                if (targetMethod == 1) {
                    if (!haveMe) continue;
                    score = sqrtf((wp.X - me.X) * (wp.X - me.X) + (wp.Y - me.Y) * (wp.Y - me.Y) + (wp.Z - me.Z) * (wp.Z - me.Z));
                }
                else if (targetMethod == 2) {
                    score = GetDistance2D(viewCentre, screen);
                }
                else {
                    score = GetDistance2D(aimCenter, screen);
                }

                if (targetMethod == 1) {
                    if (score < best) {
                        best = score;
                        bestAddr = plr.playerAddr;
                        bestChar = plr.characterAddr;
                        bestRoot = plr.rootPartAddr;
                    }
                }
                else if (score < variables::Aimbot::fovRadius && score < best) {
                    best = score;
                    bestAddr = plr.playerAddr;
                    bestChar = plr.characterAddr;
                    bestRoot = plr.rootPartAddr;
                }
            }

            if (bestAddr != 0) {
                if (bestAddr != lockedPlayerAddr) {
                    lockedPlayerAddr = bestAddr;
                    lockedCharAddr = bestChar;
                    lockedRootAddr = bestRoot;
                    accX = 0.0f;
                    accY = 0.0f;
                    g_track.valid = false;
                    g_vel = RBX::Vec3{};
                    ReleaseCam();
                }
                dbgDist = best;
            }
            else if (lockedPlayerAddr == 0) {
                dbgState = 4;
                return;
            }
            else if (!stickyAim) {
                Release();
                return;
            }
        }

        dbgState = 5;

        if (unlockOnKill && lockedCharAddr != 0 && Dead(RBX::RbxInstance(lockedCharAddr))) {
            ClearLock();
            ReleaseCam();
            return;
        }

        if (cameraMode) { RunCameraAim(); return; }

        if (instant) return;

        RBX::Vec2 targetScreenPos{};
        if (!ProjectLocked(lockedCharAddr, lockedRootAddr, viewMatrix, screenW, screenH, targetScreenPos)) {
            dbgState = 6;
            ClearLock();
            return;
        }

        float dx = targetScreenPos.X - static_cast<float>(mouseClient.x);
        float dy = targetScreenPos.Y - static_cast<float>(mouseClient.y);

        dbgDx = dx;
        dbgDy = dy;

        if (fabsf(dx) < 0.4f && fabsf(dy) < 0.4f) { dbgState = 7; return; }

        const float smooth = variables::Aimbot::smoothing;
        dx /= smooth;
        dy /= smooth;

        const float mag = sqrtf(dx * dx + dy * dy);
        if (mag > 160.0f) {
            const float k = 160.0f / mag;
            dx *= k;
            dy *= k;
        }

        dbgState = 8;
        MoveMouse(dx, dy);
    }

    // ---- trigger bot ----

    inline bool  trigOn = false;
    inline int   trigMode = 0;      // 0 hold LMB, 1 always, 2 key
    inline int   trigKey = 'E';
    inline float trigDelay = 100.0f;
    inline float trigFov = 40.0f;
    inline bool  trigTeamCheck = true;
    inline ULONGLONG trigLast = 0;

    inline void RunTrigger(const RBX::Mat4& viewMatrix)
    {
        if (!trigOn) return;

        bool armed = false;
        if (trigMode == 0) armed = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        else if (trigMode == 1) armed = true;
        else armed = trigKey > 0 && (GetAsyncKeyState(trigKey) & 0x8000) != 0;
        if (!armed) return;

        const ULONGLONG now = GetTickCount64();
        if (now - trigLast < static_cast<ULONGLONG>((std::max)(trigDelay, 0.0f))) return;

        const float screenW = static_cast<float>(GetSystemMetrics(SM_CXSCREEN));
        const float screenH = static_cast<float>(GetSystemMetrics(SM_CYSCREEN));

        HWND game = FindWindowW(nullptr, L"Roblox");
        if (!game) return;

        POINT cur;
        GetCursorPos(&cur);
        ScreenToClient(game, &cur);

        const RBX::Vec2 centre = { static_cast<float>(cur.x), static_cast<float>(cur.y) };

        for (auto& plr : PlayerCache::players) {
            if (!plr.isValid) continue;
            if (trigTeamCheck && plr.teamAddr != 0 && plr.teamAddr == PlayerCache::localPlayerTeam) continue;
            if (Whitelist::ignore && Whitelist::Contains(plr.name)) continue;

            RBX::RbxInstance ch(plr.characterAddr);
            if (Skip(plr.playerAddr, ch)) continue;

            RBX::Vec2 screen{};
            if (!ProjectTarget(ch, plr.rootPartAddr, viewMatrix, screenW, screenH, screen)) continue;

            if (GetDistance2D(centre, screen) > trigFov) continue;

            Click();
            trigLast = now;
            return;
        }
    }
}