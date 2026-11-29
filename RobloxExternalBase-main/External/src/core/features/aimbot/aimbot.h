#pragma once
#include "../../../sdk/w2s.h"
#include "../../../Core/Cache/Cache.h"
#include "../../../Core/variables/variables.h"
#include "../../../Core/features/visuals/visuals.h"
#include "../../../Core/globals/globals.h"
#include "../../../Core/config/whitelist.h"
#include "../../../sdk/sdk.h"
#include <windows.h>
#include <tlhelp32.h>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <vector>

#pragma comment(lib, "winmm.lib")

// W2S rebuilds the projection from the camera and scales it by the Roblox client
// rect, so every projected point is in CLIENT space. GetCursorPos and SetCursorPos
// are SCREEN space. Everything below stays in client space and converts only at the
// OS boundary; mixing the two offsets the whole aim by the client origin.

namespace Aimbot {

    inline uintptr_t lockedPlayerAddr = 0;
    inline uintptr_t lockedCharAddr = 0;
    inline uintptr_t lockedRootAddr = 0;

    // survives release, so the esp highlight does not blink out the moment the
    // key comes up
    inline uintptr_t highlightChar = 0;

    inline bool smoothingOn = true;
    inline bool stickyAim = false;
    inline bool unlockOnKill = false;
    inline bool deadCheck = true;

    // 0 cursor, 1 distance, 2 screen centre
    inline int targetMethod = 0;

    // mouse path only. the camera derives its own lead from the filter instead
    inline bool prediction = true;
    inline float predictionMs = 16.0f;
    inline int predictionCurve = 0;

    // camera lead. the filter trails by dt/alpha, so the lead has to be that or
    // the aim sits behind. bounded hard, because the lead is only as good as the
    // velocity estimate and a bad estimate throws the camera off the target
    inline bool camPrediction = true;
    inline float camLeadScale = 1.0f;
    inline const float kMaxLead = 0.02f;
    inline const float kMaxVel = 40.0f;
    inline const float kSnap = 0.0005f;

    // seed for the learned count gain only. the real value is measured
    inline float gameSensitivity = 0.7f;

    inline bool useScriptable = true;
    inline bool zeroDamp = true;
    inline bool suspendOnWrite = false;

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
    inline int   dbgThreads = 0;

    inline float g_frameDt = 1.0f / 60.0f;

    inline std::atomic<float> accX{ 0.0f };
    inline std::atomic<float> accY{ 0.0f };

    inline bool accelOff = false;
    inline bool haveOrigAccel = false;
    inline int origAccel[3] = { 1, 6, 10 };

    inline std::atomic<bool> g_started{ false };

    inline std::vector<DWORD> g_threads;
    inline ULONGLONG g_threadsAt = 0;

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

    // camera rate. 1.0 is a true step at 0, not a curve that asymptotes to it
    inline float TickGain(float dt)
    {
        if (Instant()) return 1.0f;
        const float s = std::clamp(variables::Aimbot::smoothing, 1.0f, 20.0f) / 20.0f;
        const float base = std::clamp(0.94f * powf(1.0f - s, 2.0f) + 0.06f, 0.06f, 1.0f);
        return (base >= 0.999f) ? 1.0f : std::clamp(1.0f - powf(1.0f - base, dt * 60.0f), 0.02f, 1.0f);
    }

    // mouse fraction of the remaining error per frame. squared, so the middle of
    // the slider is genuinely slower instead of sitting just under instant
    inline float MouseGain(float dt)
    {
        if (Instant()) return 1.0f;
        const float s = std::clamp(variables::Aimbot::smoothing, 1.0f, 20.0f) / 20.0f;
        const float base = std::clamp(powf(1.0f - s, 2.0f), 0.05f, 1.0f);
        return (base >= 0.999f) ? 1.0f : std::clamp(1.0f - powf(1.0f - base, dt * 60.0f), 0.03f, 1.0f);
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

    inline void RefreshThreads()
    {
        g_threads.clear();

        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) return;

        const DWORD pid = memory->get_process_id();
        THREADENTRY32 te{};
        te.dwSize = sizeof(te);

        if (Thread32First(snap, &te)) {
            do {
                if (te.th32OwnerProcessID == pid)
                    g_threads.push_back(te.th32ThreadID);
            } while (Thread32Next(snap, &te));
        }

        CloseHandle(snap);
        g_threadsAt = GetTickCount64();
    }

    inline void WriteCamRotation(const rbx::matrix3_t& m)
    {
        if (!suspendOnWrite) {
            dbgThreads = 0;
            memory->write<rbx::matrix3_t>(Globals::camera.Addr + Offsets::Camera::Rotation, m);
            return;
        }

        if (GetTickCount64() - g_threadsAt > 500) RefreshThreads();

        std::vector<HANDLE> held;
        held.reserve(g_threads.size());

        for (DWORD id : g_threads) {
            HANDLE t = OpenThread(THREAD_SUSPEND_RESUME, FALSE, id);
            if (!t) continue;
            SuspendThread(t);
            held.push_back(t);
        }

        dbgThreads = static_cast<int>(held.size());

        memory->write<rbx::matrix3_t>(Globals::camera.Addr + Offsets::Camera::Rotation, m);

        for (HANDLE t : held) {
            ResumeThread(t);
            CloseHandle(t);
        }
    }

    // ---- camera output ---------------------------------------------------
    struct Quat { float w, x, y, z; };

    struct CamState {
        bool active = false;
        bool settled = false;
        bool haveWroteVm = false;
        Quat cur{ 1.0f, 0.0f, 0.0f, 0.0f };
        LONGLONG last = 0;
        LONGLONG lastWrite = 0;
        RBX::Mat4 wroteVm{};
        rbx::matrix3_t lastOut{};
    };

    inline CamState cam;
    inline int savedCamType = -1;
    inline float savedCamDamp = 0.0f;

    inline void ReleaseCam()
    {
        cam.active = false;
        cam.settled = false;
        cam.haveWroteVm = false;
        cam.last = 0;
        cam.lastWrite = 0;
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

    // the stored block is component major, so the row major product is transposed
    inline void Transpose(rbx::matrix3_t& m)
    {
        rbx::matrix3_t t{};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                t.data[r * 3 + c] = m.data[c * 3 + r];
        m = t;
    }

    // shortest path, small angle fallback, renormalised. the fallback matters:
    // below ~3.5e-4 rad the sine underflows, and the old code returned a non unit
    // quat exactly where the filter should be settling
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
        if (fabsf(sn) < 1e-6f) return QNorm(b);
        const float ka = sinf((1.0f - t) * th) / sn;
        const float kb = sinf(t * th) / sn;
        return QNorm(Quat{
            a.w * ka + b.w * kb, a.x * ka + b.x * kb,
            a.y * ka + b.y * kb, a.z * ka + b.z * kb });
    }

    inline float QAngle(const Quat& a, const Quat& b)
    {
        const float d = fabsf(a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z);
        return 2.0f * acosf(std::clamp(d, 0.0f, 1.0f));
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

    inline bool TargetWorldPos(uintptr_t charAddr, uintptr_t rootAddr, RBX::Vec3& out)
    {
        RBX::RbxInstance part = PickPart(RBX::RbxInstance(charAddr), rootAddr);
        if (part.Addr == 0) return false;

        out = part.GetPos();
        UpdateTrack(out);
        return true;
    }

    inline void RunCameraAim()
    {
        if (Globals::camera.Addr == 0) { ReleaseCam(); return; }

        LARGE_INTEGER now{}, freq{};
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&freq);

        if (!cam.active) { dbgState = 5; return; }
        if (cam.last == 0) { cam.last = now.QuadPart; dbgState = 5; return; }

        const RBX::Mat4 vm = Globals::renderEngine.GetViewMat();

        // write on the first tick after the frame turns over, so the write lands
        // ahead of the renderer's read instead of under it. the timeout is what
        // keeps the gate from latching when the camera goes still
        if (cam.haveWroteVm && memcmp(&vm, &cam.wroteVm, sizeof(RBX::Mat4)) == 0 &&
            now.QuadPart - cam.lastWrite < freq.QuadPart / 40) {
            dbgState = 10; return;
        }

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

        const float alpha = TickGain(dt);

        // two targets. the settle test uses the true direction, so at rest the
        // camera sits exactly on the head and stops writing. the slerp uses the
        // lead direction, so while moving it cancels the lag instead of trailing
        Quat wantTrue{};
        QBasis(dir, wantTrue);

        Quat wantLead = wantTrue;

        if (camPrediction) {
            const float lagComp = (alpha > 1e-4f) ? (dt / alpha) : 0.0f;
            const float lead = std::clamp(lagComp * camLeadScale, 0.0f, kMaxLead);

            if (lead > 0.0f) {
                const float vs = sqrtf(g_vel.X * g_vel.X + g_vel.Y * g_vel.Y + g_vel.Z * g_vel.Z);
                const float vk = (vs > kMaxVel) ? (kMaxVel / vs) : 1.0f;

                RBX::Vec3 d2{
                    dir.X + g_vel.X * vk * lead,
                    dir.Y + g_vel.Y * vk * lead,
                    dir.Z + g_vel.Z * vk * lead };

                const float l2 = sqrtf(d2.X * d2.X + d2.Y * d2.Y + d2.Z * d2.Z);
                if (l2 > 1e-5f) {
                    d2.X /= l2; d2.Y /= l2; d2.Z /= l2;
                    QBasis(d2, wantLead);
                }
            }
        }

        const float err = QAngle(cam.cur, wantTrue);

        // sub pixel. snap to the true direction once, then write nothing at all
        // while inside it, so a held aim goes completely quiet
        if (err <= kSnap) {
            if (cam.settled) { dbgState = 7; return; }

            cam.cur = wantTrue;

            rbx::matrix3_t s{};
            QToMat(cam.cur, s.data);
            Transpose(s);
            if (!MatOk(s)) { dbgState = 13; return; }

            cam.lastOut = s;
            cam.settled = true;

            WriteCamRotation(s);
            cam.lastWrite = now.QuadPart;
            cam.wroteVm = vm;
            cam.haveWroteVm = true;
            dbgState = 8;
            return;
        }
        cam.settled = false;

        // slerp into a local, validate, and commit only after the write decision.
        // committing first let the state run ahead of the screen on every skipped
        // frame, and the next write then jumped
        const Quat next = QSlerp(cam.cur, wantLead, alpha);

        rbx::matrix3_t out{};
        QToMat(next, out.data);
        Transpose(out);

        if (!MatOk(out)) { dbgState = 13; return; }
        if (memcmp(&out, &cam.lastOut, sizeof(out)) == 0) { dbgState = 7; return; }

        cam.cur = next;
        cam.lastOut = out;

        WriteCamRotation(out);
        cam.lastWrite = now.QuadPart;
        cam.wroteVm = vm;
        cam.haveWroteVm = true;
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
                highlightChar = lockedCharAddr;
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
        (void)playerAddr;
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

    // the position only changes when the game ticks. sampling between ticks
    // differentiates zero and then spikes, and the spike multiplied by any lead is
    // the 60Hz buzz. hold the last velocity instead and let dt accumulate across
    // the gap so the delta is divided by real elapsed time
    inline void UpdateTrack(RBX::Vec3 pos)
    {
        const LONGLONG now = QpcNow();

        if (!g_track.valid) {
            g_track.pos = pos;
            g_track.t = now;
            g_track.valid = true;
            return;
        }

        const float dx = pos.X - g_track.pos.X;
        const float dy = pos.Y - g_track.pos.Y;
        const float dz = pos.Z - g_track.pos.Z;

        if ((dx * dx + dy * dy + dz * dz) < 1e-8f) return;   // unchanged, keep vel

        const float dt = static_cast<float>(static_cast<double>(now - g_track.t) / QpcFreq());
        if (dt < 0.0005f) return;

        if (dt > 0.2f) {
            g_track.pos = pos;
            g_track.t = now;
            return;
        }

        float vx = dx / dt;
        float vy = dy / dt;
        float vz = dz / dt;

        const float speed = sqrtf(vx * vx + vy * vy + vz * vz);
        if (speed > 80.0f) {
            const float k = 80.0f / speed;
            vx *= k; vy *= k; vz *= k;
        }

        // filter the velocity itself, not the position. 40ms, so a reversal is
        // caught in a few ticks but a single bad sample is not amplified
        const float a = std::clamp(1.0f - expf(-dt / 0.040f), 0.05f, 1.0f);
        g_vel.X += (vx - g_vel.X) * a;
        g_vel.Y += (vy - g_vel.Y) * a;
        g_vel.Z += (vz - g_vel.Z) * a;

        g_track.pos = pos;
        g_track.t = now;
    }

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

    inline void MouseAim(const RBX::Mat4& viewMatrix)
    {
        static RBX::Mat4 lastVm{};
        static LONGLONG lastT = 0;
        static uintptr_t lastChar = 0;
        static float gainCal = 0.0f;
        static float lastMag = 0.0f;
        static float lastGain = 0.0f;

        LARGE_INTEGER now{}, freq{};
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&freq);

        if (now.QuadPart - lastT < freq.QuadPart / 200) return;

        if (lockedCharAddr != lastChar) {
            lastChar = lockedCharAddr;
            lastT = 0;
            gainCal = 0.0f;
            lastMag = 0.0f;
            lastGain = 0.0f;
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

        RECT rc{};
        if (!GetClientRect(game, &rc)) return;
        const float cw = static_cast<float>(rc.right - rc.left);
        const float ch = static_cast<float>(rc.bottom - rc.top);
        if (cw <= 0.0f || ch <= 0.0f) return;

        const bool locked = CursorLocked(game);
        dbgLocked = locked;

        POINT curScreen;
        GetCursorPos(&curScreen);

        POINT cur = curScreen;
        ScreenToClient(game, &cur);

        float dist = 0.0f;
        RBX::Vec2 sp{};
        if (!ProjectLocked(lockedCharAddr, lockedRootAddr, viewMatrix, cw, ch, sp, &dist)) { dbgState = 12; return; }
        if (!std::isfinite(sp.X) || !std::isfinite(sp.Y)) { dbgState = 11; return; }

        sp.Y += mouseYBias + mouseYBiasPerStud * dist;

        float sx = sp.X - static_cast<float>(cur.x);
        float sy = sp.Y - static_cast<float>(cur.y);

        dbgDx = sx;
        dbgDy = sy;

        float mag = sqrtf(sx * sx + sy * sy);

        // the gain is needed before the deadzone, because the deadzone scales off it
        if (gainCal <= 0.0f)
            gainCal = std::clamp(0.5f / (std::clamp(gameSensitivity, 0.05f, 10.0f) + 0.2f), 0.15f, 0.9f);

        // sub-count motion arrives quantised, so only learn from steps large enough
        // that the quantisation is not the entire residual
        if (locked && lastGain > 0.0f && lastMag > 4.0f && lastMag < 150.0f &&
            mag < lastMag * 4.0f && (lastMag - mag) > 1.5f) {
            const float r = mag / lastMag;
            if (r < 0.97f) {
                float est = lastGain / (1.0f - r);
                est = std::clamp(est, gainCal * 0.6f, gainCal * 1.6f);
                gainCal = std::clamp(gainCal + (est - gainCal) * 0.20f, 0.15f, 0.9f);
            }
        }

        // scaled, so a learned gain cannot outrun a fixed band
        const float dead = locked ? std::clamp(0.35f * gainCal, 0.35f, 1.0f) : 0.6f;
        if (mag < dead) { lastGain = 0.0f; dbgState = 7; return; }

        const float packetLimit = (std::max)(cw, ch) * 0.95f;
        if (mag > packetLimit) {
            const float k = packetLimit / mag;
            sx *= k;
            sy *= k;
            mag = packetLimit;
        }

        if (locked) {
            dbgGain = gainCal;

            const float g = (std::min)(gainCal * MouseGain(dt), 3.0f);
            sx *= g;
            sy *= g;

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

            lastMag = mag;
            lastGain = g;
        }
        else {
            // absolute. place the cursor exactly on the target, no accumulator and
            // no truncation drift. target is client space, cursor is set in screen
            dbgGain = 1.0f;

            POINT t{};
            t.x = static_cast<LONG>(lroundf(static_cast<float>(cur.x) + sx * MouseGain(dt)));
            t.y = static_cast<LONG>(lroundf(static_cast<float>(cur.y) + sy * MouseGain(dt)));

            ClientToScreen(game, &t);
            SetCursorPos(t.x, t.y);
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

        if (!variables::Aimbot::enabled) {
            dbgState = 0;
            if (useScriptable) HoldCameraType(false);
            Release();
            return;
        }
        if (variables::Aimbot::aimbotKey <= 0) {
            dbgState = 2;
            if (useScriptable) HoldCameraType(false);
            ClearLock();
            ReleaseCam();
            return;
        }

        const bool cameraMode = variables::Aimbot::aimMethod == 1;
        const bool holding = KeyDown();

        if (cameraMode && !cam.active && Globals::camera.Addr != 0) {
            const rbx::matrix3_t cur = memory->read<rbx::matrix3_t>(Globals::camera.Addr + Offsets::Camera::Rotation);

            // the stored block is component major: [2],[5],[8] are the three
            // components of the back vector, so the look direction is their negate
            RBX::Vec3 fwd{ -cur.data[2], -cur.data[5], -cur.data[8] };
            float fl = sqrtf(fwd.X * fwd.X + fwd.Y * fwd.Y + fwd.Z * fwd.Z);
            if (fl < 0.5f) {
                fwd = RBX::Vec3{ -cur.data[0], -cur.data[3], -cur.data[6] };
                fl = sqrtf(fwd.X * fwd.X + fwd.Y * fwd.Y + fwd.Z * fwd.Z);
            }
            if (fl > 0.5f) {
                fwd.X /= fl; fwd.Y /= fl; fwd.Z /= fl;
                QBasis(fwd, cam.cur);
            }

            cam.active = true;
        }

        // only asserted while the key is held, and re-asserted every frame because
        // respawn and other events reset the type underneath us
        if (useScriptable)
            HoldCameraType(cameraMode && holding);

        if (!holding) { dbgState = 1; Release(); return; }

        if (lockedPlayerAddr != 0 && !RefreshLock())
            ClearLock();

        const float screenW = static_cast<float>(GetSystemMetrics(SM_CXSCREEN));
        const float screenH = static_cast<float>(GetSystemMetrics(SM_CYSCREEN));

        HWND game = FindWindowW(nullptr, L"Roblox");

        POINT mouseScreen;
        GetCursorPos(&mouseScreen);
        POINT mouseClient = mouseScreen;
        if (game) ScreenToClient(game, &mouseClient);

        float cw = screenW;
        float ch = screenH;
        RECT src{};
        if (game && GetClientRect(game, &src)) {
            cw = static_cast<float>(src.right - src.left);
            ch = static_cast<float>(src.bottom - src.top);
        }
        if (cw <= 0.0f) cw = screenW;
        if (ch <= 0.0f) ch = screenH;

        const RBX::Vec2 aimCenter = { static_cast<float>(mouseClient.x), static_cast<float>(mouseClient.y) };
        const RBX::Vec2 viewCentre = { cw * 0.5f, ch * 0.5f };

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

                RBX::RbxInstance ch2(plr.characterAddr);
                if (Skip(plr.playerAddr, ch2)) continue;

                RBX::RbxInstance part = PickPart(ch2, plr.rootPartAddr);
                if (part.Addr == 0) continue;

                const RBX::Vec3 wp = part.GetPos();
                RBX::Vec2 screen{};
                if (!Project(wp, viewMatrix, cw, ch, screen)) continue;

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
                    highlightChar = lockedCharAddr;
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
    inline int   trigMode = 0;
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

        HWND game = FindWindowW(nullptr, L"Roblox");
        if (!game) return;

        RECT rc{};
        if (!GetClientRect(game, &rc)) return;
        const float cw = static_cast<float>(rc.right - rc.left);
        const float ch = static_cast<float>(rc.bottom - rc.top);
        if (cw <= 0.0f || ch <= 0.0f) return;

        POINT cur;
        GetCursorPos(&cur);
        ScreenToClient(game, &cur);

        const RBX::Vec2 centre = { static_cast<float>(cur.x), static_cast<float>(cur.y) };

        for (auto& plr : PlayerCache::players) {
            if (!plr.isValid) continue;
            if (trigTeamCheck && plr.teamAddr != 0 && plr.teamAddr == PlayerCache::localPlayerTeam) continue;
            if (Whitelist::ignore && Whitelist::Contains(plr.name)) continue;

            RBX::RbxInstance ch2(plr.characterAddr);
            if (Skip(plr.playerAddr, ch2)) continue;

            RBX::Vec2 screen{};
            if (!ProjectTarget(ch2, plr.rootPartAddr, viewMatrix, cw, ch, screen)) continue;

            if (GetDistance2D(centre, screen) > trigFov) continue;

            Click();
            trigLast = now;
            return;
        }
    }
}