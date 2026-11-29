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
#include <cstring>
#include <algorithm>
#include <atomic>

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

    // the game's MouseSensitivity, used to derive the relative gain in first
    // person. wire this to a slider, or to the real float in MouseService once
    // you have the offset. 0.7 is Roblox's default.
    inline float gameSensitivity = 0.7f;

    // keep the engine out of the camera. on: no jitter, because nothing is
    // applying rotation underneath the write
    inline bool useScriptable = true;

    // 0x138 behaves like a damping term on some builds and not others. if the
    // camera misbehaves with scriptable on, try this off
    inline bool zeroDamp = true;

    // pixels. positive y aims lower. the per-stud term covers an offset that grows
    // with range, which is an angular error, not a fixed one
    inline float mouseYBias = 0.0f;
    inline float mouseYBiasPerStud = 0.0f;

    // debug
    inline int   dbgState = 0;
    inline float dbgDx = 0.0f;
    inline float dbgDy = 0.0f;
    inline float dbgDist = 0.0f;
    inline int   dbgCandidates = 0;
    inline int   dbgSteps = 0;
    inline float dbgGain = 1.0f;
    inline bool  dbgLocked = false;

    inline float g_frameDt = 1.0f / 60.0f;

    inline std::atomic<float> accX{ 0.0f };
    inline std::atomic<float> accY{ 0.0f };

    inline bool accelOff = false;
    inline bool haveOrigAccel = false;
    inline int origAccel[3] = { 1, 6, 10 };

    inline std::atomic<bool> g_started{ false };

    inline float FovRadius() { return (std::max)(variables::Aimbot::fovRadius, 1.0f); }

    struct Track {
        RBX::Vec3 pos{};
        LONGLONG t = 0;
        bool valid = false;
    };

    inline Track g_track;
    inline RBX::Vec3 g_vel{};

    inline LONGLONG QpcNow()
    {
        LARGE_INTEGER c{};
        QueryPerformanceCounter(&c);
        return c.QuadPart;
    }

    inline double QpcFreq()
    {
        static const double f = [] {
            LARGE_INTEGER q{};
            QueryPerformanceFrequency(&q);
            return static_cast<double>(q.QuadPart);
            }();
        return f;
    }

    inline bool Instant() { return !smoothingOn || variables::Aimbot::smoothing <= 0.0f; }

    // 0.96 at zero smoothness. never 1.0: snapping to a lookAt every frame puts the
    // head bob and camera position noise back on screen as motion, which is what the
    // last few percent of alpha absorbs
    inline float CamAlpha()
    {
        if (!smoothingOn) return 1.0f;
        const float s = std::clamp(variables::Aimbot::smoothing, 0.0f, 20.0f) / 20.0f;
        return std::clamp(0.94f * powf(1.0f - s, 2.0f) + 0.02f, 0.02f, 1.0f);
    }

    inline float TickGain(float dt)
    {
        if (Instant()) return 1.0f;
        const float s = std::clamp(variables::Aimbot::smoothing, 1.0f, 20.0f) / 20.0f;
        const float base = std::clamp(0.94f * powf(1.0f - s, 2.0f) + 0.02f, 0.02f, 1.0f);
        return (base >= 0.999f) ? 1.0f : std::clamp(1.0f - powf(1.0f - base, dt * 60.0f), 0.02f, 1.0f);
    }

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

    // relative, for a locked cursor. the game recentres the cursor every frame so
    // an absolute position is overwritten
    inline void MoveMouse(float x, float y)
    {
        const float ax = accX.load(std::memory_order_relaxed) + x;
        const float ay = accY.load(std::memory_order_relaxed) + y;

        const LONG mx = static_cast<LONG>(ax);
        const LONG my = static_cast<LONG>(ay);

        if (mx == 0 && my == 0) {
            accX.store(ax, std::memory_order_relaxed);
            accY.store(ay, std::memory_order_relaxed);
            return;
        }

        accX.store(ax - static_cast<float>(mx), std::memory_order_relaxed);
        accY.store(ay - static_cast<float>(my), std::memory_order_relaxed);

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
    struct Quat { float w, x, y, z; };

    struct CamState {
        bool active = false;
        Quat cur{ 1.0f, 0.0f, 0.0f, 0.0f };
        LONGLONG last = 0;
        LONGLONG lastWrite = 0;
        RBX::Mat4 lastVm{};
        rbx::matrix3_t lastOut{};
        bool haveVm = false;
    };

    inline CamState cam;
    inline int savedCamType = -1;
    inline float savedCamDamp = 0.0f;

    inline void ReleaseCam()
    {
        cam.active = false;
        cam.last = 0;
        cam.lastWrite = 0;
        cam.haveVm = false;
        memset(&cam.lastOut, 0, sizeof(cam.lastOut));
    }

    inline Quat QNorm(Quat q)
    {
        const float m = sqrtf(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
        if (m <= 1e-6f) return Quat{ 1.0f, 0.0f, 0.0f, 0.0f };
        const float k = 1.0f / m;
        return Quat{ q.w * k, q.x * k, q.y * k, q.z * k };
    }

    // array in: m[0..2] right, m[3..5] up, m[6..8] back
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

    inline bool MatOk(const rbx::matrix3_t& m)
    {
        for (int i = 0; i < 3; ++i) {
            const float* r = m.data + i * 3;
            const float l = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
            if (!(l > 0.9f && l < 1.1f)) return false;
        }
        return true;
    }

    inline void HoldCameraType(bool on)
    {
        if (Globals::camera.Addr == 0) return;

        const uintptr_t typeAddr = Globals::camera.Addr + Offsets::Camera::CameraType;
        const uintptr_t dampAddr = Globals::camera.Addr + 0x138;

        if (on) {
            const int cur = memory->read<int>(typeAddr);
            if (cur < 0 || cur > 15) return;

            if (savedCamType < 0) {
                savedCamType = cur;
                savedCamDamp = memory->read<float>(dampAddr);
            }

            if (cur != 6) memory->write<int>(typeAddr, 6);
            if (zeroDamp && savedCamDamp != 0.0f) memory->write<float>(dampAddr, 0.0f);
        }
        else if (savedCamType >= 0) {
            if (memory->read<int>(typeAddr) == 6) memory->write<int>(typeAddr, savedCamType);
            memory->write<float>(dampAddr, savedCamDamp);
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

        const float lead = (std::min)(LeadTime(pos), 0.08f);
        if (lead > 0.0f) {
            pos.X += g_vel.X * lead;
            pos.Y += g_vel.Y * lead;
            pos.Z += g_vel.Z * lead;
        }

        out = pos;
        return true;
    }

    // rotation only, always slerped from our own last written orientation. reading
    // it back means resolving a transposed matrix every frame, and the two candidate
    // conventions are ~90 degrees apart, so once the engine has moved the camera the
    // pick becomes a coin flip and the slerp travels the wrong way round.
    inline void RunCameraAim()
    {
        if (Globals::camera.Addr == 0) { ReleaseCam(); return; }

        LARGE_INTEGER now{}, freq{};
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&freq);

        if (!cam.active) { dbgState = 5; return; }

        if (cam.last == 0) { cam.last = now.QuadPart; dbgState = 5; return; }

        // one write per rendered frame. a 36 byte write is not atomic, so a frame
        // that reads it half applied gets a non-orthonormal matrix and the renderer
        // draws a sliver. writing several times a frame multiplies the odds.
        const RBX::Mat4 vm = Globals::renderEngine.GetViewMat();
        if (now.QuadPart - cam.lastWrite < freq.QuadPart / 200) { dbgState = 10; return; }
        if (cam.haveVm &&
            memcmp(&vm, &cam.lastVm, sizeof(RBX::Mat4)) == 0 &&
            now.QuadPart - cam.lastWrite < freq.QuadPart / 30) {
            dbgState = 10;
            return;
        }
        cam.lastVm = vm;
        cam.haveVm = true;

        float dt = static_cast<float>(now.QuadPart - cam.last) / static_cast<float>(freq.QuadPart);
        cam.last = now.QuadPart;
        dt = std::clamp(dt, 0.0005f, 0.1f);
        g_frameDt = dt;

        RBX::Vec3 target{};
        if (!TargetWorldPos(lockedCharAddr, lockedRootAddr, target)) { dbgState = 6; return; }

        const RBX::Vec3 camPos = memory->read<RBX::Vec3>(Globals::camera.Addr + Offsets::Camera::Position);
        RBX::Vec3 dir{ target.X - camPos.X, target.Y - camPos.Y, target.Z - camPos.Z };

        const float len = sqrtf(dir.X * dir.X + dir.Y * dir.Y + dir.Z * dir.Z);
        if (len < 0.05f) { dbgState = 3; return; }
        dir.X /= len; dir.Y /= len; dir.Z /= len;

        Quat want{};
        QBasis(dir, want);

        const float base = CamAlpha();
        const float alpha = (base >= 0.999f) ? 1.0f : std::clamp(1.0f - powf(1.0f - base, dt * 60.0f), 0.02f, 1.0f);
        cam.cur = QSlerp(cam.cur, want, alpha);

        rbx::matrix3_t out{};
        QToMat(cam.cur, out.data);

        // the stored matrix is the transpose of the basis
        {
            rbx::matrix3_t t{};
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c)
                    t.data[r * 3 + c] = out.data[c * 3 + r];
            out = t;
        }

        if (!MatOk(out)) { dbgState = 13; return; }

        // nothing moved, so writing again is pure tearing risk for no gain
        if (memcmp(&out, &cam.lastOut, sizeof(out)) == 0) { dbgState = 7; return; }
        cam.lastOut = out;

        memory->write<rbx::matrix3_t>(Globals::camera.Addr + Offsets::Camera::Rotation, out);
        cam.lastWrite = now.QuadPart;
        dbgState = 8;
    }

    inline void ClearLock()
    {
        lockedPlayerAddr = 0;
        lockedCharAddr = 0;
        lockedRootAddr = 0;
        accX.store(0.0f, std::memory_order_relaxed);
        accY.store(0.0f, std::memory_order_relaxed);
        g_track.valid = false;
        g_vel = RBX::Vec3{};
    }

    inline void Release()
    {
        ClearLock();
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
        const LONGLONG now = QpcNow();

        if (!g_track.valid) {
            g_track.pos = pos;
            g_track.t = now;
            g_track.valid = true;
            return;
        }

        const float dt = static_cast<float>(static_cast<double>(now - g_track.t) / QpcFreq());
        if (dt < 0.0005f) return;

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

        const float a = 0.4f;
        g_vel.X += (vx - g_vel.X) * a;
        g_vel.Y += (vy - g_vel.Y) * a;
        g_vel.Z += (vz - g_vel.Z) * a;

        g_track.pos = pos;
        g_track.t = now;
    }

    // zero unless prediction is on, so a static target gets no permanent offset
    inline float LeadTime(RBX::Vec3 pos)
    {
        if (!prediction || predictionMs <= 0.0f) return 0.0f;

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

    inline bool ProjectLocked(uintptr_t charAddr, uintptr_t rootAddr,
        const RBX::Mat4& viewMatrix, float screenW, float screenH, RBX::Vec2& out, float* distOut = nullptr)
    {
        RBX::RbxInstance part = PickPart(RBX::RbxInstance(charAddr), rootAddr);
        if (part.Addr == 0) return false;

        RBX::Vec3 pos = part.GetPos();
        UpdateTrack(pos);

        if (distOut) {
            RBX::Vec3 me{};
            *distOut = LocalPos(me)
                ? sqrtf((pos.X - me.X) * (pos.X - me.X) + (pos.Y - me.Y) * (pos.Y - me.Y) + (pos.Z - me.Z) * (pos.Z - me.Z))
                : 0.0f;
        }

        const float lead = (std::min)(LeadTime(pos), 0.08f);
        if (lead > 0.0f) {
            pos.X += g_vel.X * lead;
            pos.Y += g_vel.Y * lead;
            pos.Z += g_vel.Z * lead;
        }

        return Project(pos, viewMatrix, screenW, screenH, out);
    }

    // a locked cursor sits at the viewport centre and is recentred by the game each
    // frame, so relative movement is the only thing that survives. a free cursor can
    // be placed absolutely, which is lossless
    inline bool CursorLocked(HWND game)
    {
        RECT rc{};
        if (!GetClientRect(game, &rc)) return false;

        const int w = rc.right - rc.left;
        const int h = rc.bottom - rc.top;
        if (w <= 0 || h <= 0) return false;

        POINT c;
        GetCursorPos(&c);
        ScreenToClient(game, &c);

        return c.x == w / 2 && std::abs(c.y - h / 2) <= 25;
    }

    // render thread, once per frame, from the frame's own view matrix
    inline void MouseAim(const RBX::Mat4& viewMatrix)
    {
        static RBX::Mat4 lastVm{};
        static LONGLONG lastT = 0;
        static uintptr_t lastChar = 0;
        static bool tracking = false;

        LARGE_INTEGER now{}, freq{};
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&freq);

        if (memcmp(&viewMatrix, &lastVm, sizeof(RBX::Mat4)) == 0 &&
            now.QuadPart - lastT < freq.QuadPart / 125) {
            return;
        }

        if (lockedCharAddr != lastChar) {
            lastChar = lockedCharAddr;
            tracking = false;
            lastT = 0;
            accX.store(0.0f, std::memory_order_relaxed);
            accY.store(0.0f, std::memory_order_relaxed);
        }

        float dt = (lastT != 0)
            ? static_cast<float>(now.QuadPart - lastT) / static_cast<float>(freq.QuadPart)
            : g_frameDt;
        dt = std::clamp(dt, 0.001f, 0.05f);
        g_frameDt = dt;

        lastVm = viewMatrix;
        lastT = now.QuadPart;

        HWND game = FindWindowW(nullptr, L"Roblox");
        if (!game) return;
        if (GetForegroundWindow() != game) return;

        const bool locked = CursorLocked(game);
        dbgLocked = locked;

        const float screenW = static_cast<float>(GetSystemMetrics(SM_CXSCREEN));
        const float screenH = static_cast<float>(GetSystemMetrics(SM_CYSCREEN));

        POINT cur;
        GetCursorPos(&cur);

        float dist = 0.0f;
        RBX::Vec2 sp{};
        if (!ProjectLocked(lockedCharAddr, lockedRootAddr, viewMatrix, screenW, screenH, sp, &dist)) { dbgState = 12; return; }
        if (!std::isfinite(sp.X) || !std::isfinite(sp.Y)) { dbgState = 11; return; }

        sp.Y += mouseYBias + mouseYBiasPerStud * dist;

        float sx = sp.X - static_cast<float>(cur.x);
        float sy = sp.Y - static_cast<float>(cur.y);

        dbgDx = sx;
        dbgDy = sy;

        float mag = sqrtf(sx * sx + sy * sy);

        const float dead = locked ? (tracking ? 1.5f : 2.5f) : (tracking ? 0.9f : 1.6f);
        if (mag < dead) { dbgState = 7; return; }
        tracking = true;

        const float packetLimit = (std::max)(screenW, screenH) * 0.95f;
        if (mag > packetLimit) {
            const float k = packetLimit / mag;
            sx *= k;
            sy *= k;
            mag = packetLimit;
        }

        if (locked) {
            // relative. one count is not one pixel, so the gain comes off the game's
            // sensitivity instead of being assumed
            const float gain = 0.5f / (std::clamp(gameSensitivity, 0.05f, 10.0f) + 0.2f);
            dbgGain = gain;

            if (Instant() && mag < 10.0f) {
                const float k = (std::max)(mag - 0.5f, 0.35f) / mag;
                sx *= k;
                sy *= k;
                mag *= k;
            }

            sx *= TickGain(dt) * gain;
            sy *= TickGain(dt) * gain;

            float leftX = sx, leftY = sy;
            const float chunk = 120.0f;

            for (int i = 0; i < 32; ++i) {
                float cx = leftX, cy = leftY;
                const float m = sqrtf(cx * cx + cy * cy);
                if (m > chunk) { const float k = chunk / m; cx *= k; cy *= k; }

                MoveMouse(cx, cy);
                leftX -= cx;
                leftY -= cy;

                if (fabsf(leftX) < 0.01f && fabsf(leftY) < 0.01f) break;
            }
        }
        else {
            // absolute. place the cursor exactly on the target, no accumulator and no
            // truncation drift, so the full residual is correct
            dbgGain = 1.0f;

            const float tx = std::clamp(static_cast<float>(cur.x) + sx * TickGain(dt), 0.0f, screenW - 1.0f);
            const float ty = std::clamp(static_cast<float>(cur.y) + sy * TickGain(dt), 0.0f, screenH - 1.0f);

            SetCursorPos(static_cast<int>(lroundf(tx)), static_cast<int>(lroundf(ty)));
        }

        ++dbgSteps;
        dbgState = 8;
    }

    inline void EnsureStarted()
    {
        if (g_started.exchange(true)) return;
        timeBeginPeriod(1);
        DisableAccel();
    }

    inline void Stop()
    {
        if (!g_started.exchange(false)) return;
        timeEndPeriod(1);
        Release();
        RestoreAccel();
    }

    inline void RunAimbot(const RBX::Mat4& viewMatrix) {
        EnsureStarted();

        if (!variables::Aimbot::enabled) { dbgState = 0; Release(); return; }
        if (variables::Aimbot::aimbotKey <= 0) { dbgState = 2; ClearLock(); ReleaseCam(); return; }

        const bool cameraMode = variables::Aimbot::aimMethod == 1;
        const bool holding = KeyDown();

        if (cameraMode && !cam.active && Globals::camera.Addr != 0) {
            const rbx::matrix3_t cur = memory->read<rbx::matrix3_t>(Globals::camera.Addr + Offsets::Camera::Rotation);

            RBX::Vec3 fwd{ -cur.data[6], -cur.data[7], -cur.data[8] };
            float fl = sqrtf(fwd.X * fwd.X + fwd.Y * fwd.Y + fwd.Z * fwd.Z);
            if (fl < 0.5f) {
                fwd = RBX::Vec3{ -cur.data[0], -cur.data[1], -cur.data[2] };
                fl = sqrtf(fwd.X * fwd.X + fwd.Y * fwd.Y + fwd.Z * fwd.Z);
            }
            if (fl > 0.5f) {
                fwd.X /= fl; fwd.Y /= fl; fwd.Z /= fl;
                QBasis(fwd, cam.cur);
            }

            cam.active = true;
        }

        if (useScriptable)
            HoldCameraType(cameraMode);

        if (!holding) { dbgState = 1; Release(); return; }

        if (lockedPlayerAddr != 0 && !RefreshLock())
            ClearLock();

        const float screenW = static_cast<float>(GetSystemMetrics(SM_CXSCREEN));
        const float screenH = static_cast<float>(GetSystemMetrics(SM_CYSCREEN));

        HWND game = FindWindowW(nullptr, L"Roblox");

        POINT mouseScreen;
        GetCursorPos(&mouseScreen);

        const RBX::Vec2 aimCenter = { static_cast<float>(mouseScreen.x), static_cast<float>(mouseScreen.y) };
        const RBX::Vec2 viewCentre = { screenW * 0.5f, screenH * 0.5f };

        if (lockedPlayerAddr == 0 || !stickyAim) {
            dbgState = 3;
            dbgCandidates = 0;

            float best = 999999.0f;
            uintptr_t bestAddr = 0;
            uintptr_t bestChar = 0;
            uintptr_t bestRoot = 0;

            const float fov = FovRadius();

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
                else if (score < fov && score < best) {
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
                    accX.store(0.0f, std::memory_order_relaxed);
                    accY.store(0.0f, std::memory_order_relaxed);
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

        if (unlockOnKill && lockedCharAddr != 0 && Dead(RBX::RbxInstance(lockedCharAddr))) {
            ClearLock();
            ReleaseCam();
            return;
        }

        if (cameraMode) { RunCameraAim(); return; }

        MouseAim(viewMatrix);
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