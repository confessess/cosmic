#pragma once
// ---------------------------------------------------------------------------
// Test tab. Features lifted from calex, isolated here so they can be judged in
// game without touching the existing Aim / ESP / Movement code paths.
//
// Everything defaults off. To remove the whole experiment later:
//   1. delete this file and the test/ folder
//   2. drop the include + the Test::Run call in main.cpp
//   3. drop the include + the Test tab block in render.h
// The base is then byte-identical to what you pushed.
//
// The camera path writes Camera::Rotation directly and never calls SendInput,
// so it is unaffected by the 0.5 gain. Turn the normal aimbot OFF while
// testing it or the two will fight each other.
// ---------------------------------------------------------------------------

#include <windows.h>
#include <cmath>
#include <algorithm>
#include <cstdint>
#include <vector>
#include <utility>

#include "../../../sdk/sdk.h"
#include "../../../sdk/w2s.h"
#include "../../globals/globals.h"
#include "../../cache/cache.h"
#include "../../config/whitelist.h"
#include "../aimbot/aimbot.h"

namespace Test {

    // ---------------------------------------------------------------- state
    struct Config {
        bool camAim = false;
        int  camKey = 2;              // VK_RBUTTON
        float camSnap = 100.0f;       // 1..100, 100 = instant per frame
        int  camPart = 0;             // 0 head, 1 root, 2 closest
        float camFov = 220.0f;
        int  camMethod = 0;           // 0 cursor, 1 distance, 2 centre

        bool predict = false;
        float predictMs = 0.0f;
        bool airBone = false;

        bool trigOn = false;
        int  trigPart = 0;            // 0 head, 1 root, 2 torso
        float trigFov = 26.0f;
        float trigDelay = 90.0f;
        int  trigKey = 0;             // 0 = always, else VK
        bool trigTeam = true;

        bool hitbox = false;
        float hitboxScale = 1.6f;

        bool move = false;
        float speed = 16.0f;
        float jump = 50.0f;
    };

    inline Config cfg;
    inline int dbg = 0;
    inline ULONGLONG lastTrig = 0;

    // ----------------------------------------------------------- vec3 helpers
    // RBX::Vec3 is a bare aggregate with no methods, so these are local.
    inline float Len3(const RBX::Vec3& v) {
        return sqrtf(v.X * v.X + v.Y * v.Y + v.Z * v.Z);
    }

    inline float Dist3(const RBX::Vec3& a, const RBX::Vec3& b) {
        const float dx = a.X - b.X;
        const float dy = a.Y - b.Y;
        const float dz = a.Z - b.Z;
        return sqrtf(dx * dx + dy * dy + dz * dz);
    }

    // ------------------------------------------------------------- quaternions
    struct Quat { float w, x, y, z; };

    inline Quat QNorm(Quat q) {
        const float m = sqrtf(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
        if (m <= 1e-6f) return Quat{ 1.0f, 0.0f, 0.0f, 0.0f };
        const float k = 1.0f / m;
        return Quat{ q.w * k, q.x * k, q.y * k, q.z * k };
    }

    // column-major in: m[0..2] right, m[3..5] up, m[6..8] back
    inline Quat QFromMat(const float* m) {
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

    inline void QToMat(const Quat& q, float* m) {
        const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
        m[0] = 1.0f - 2.0f * (yy + zz); m[1] = 2.0f * (xy + wz);       m[2] = 2.0f * (xz - wy);
        m[3] = 2.0f * (xy - wz);        m[4] = 1.0f - 2.0f * (xx + zz); m[5] = 2.0f * (yz + wx);
        m[6] = 2.0f * (xz + wy);        m[7] = 2.0f * (yz - wx);       m[8] = 1.0f - 2.0f * (xx + yy);
    }

    inline Quat QSlerp(Quat a, Quat b, float t) {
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
    inline bool QBasis(const RBX::Vec3& dir, Quat& out) {
        const RBX::Vec3 back{ -dir.X, -dir.Y, -dir.Z };
        const RBX::Vec3 upWorld{ 0.0f, 1.0f, 0.0f };

        RBX::Vec3 right{
            upWorld.Y * back.Z - upWorld.Z * back.Y,
            upWorld.Z * back.X - upWorld.X * back.Z,
            upWorld.X * back.Y - upWorld.Y * back.X };

        const float rl = Len3(right);
        if (rl < 1e-4f) {
            // looking straight up or down: pick a stable right vector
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

    // ---------------------------------------------------------------- helpers
    inline bool KeyDown(int vk) {
        return vk > 0 && (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    inline bool TeamSkip(const PlayerCache::CachedPlayer& p) {
        if (variables::teamCheck && p.teamAddr != 0 && p.teamAddr == PlayerCache::localPlayerTeam) return true;
        if (Whitelist::ignore && Whitelist::Contains(p.name)) return true;
        return false;
    }

    inline bool Airborne(uintptr_t rootAddr) {
        if (rootAddr == 0) return false;
        const uintptr_t prim = memory->read<uintptr_t>(rootAddr + Offsets::BasePart::Primitive);
        if (prim == 0) return false;
        const RBX::Vec3 v = memory->read<RBX::Vec3>(prim + Offsets::Primitive::AssemblyLinearVelocity);
        return fabsf(v.Y) > 10.0f;
    }

    inline RBX::RbxInstance PickPart(RBX::RbxInstance ch, uintptr_t rootAddr, int mode) {
        if (mode == 1) return RBX::RbxInstance(rootAddr);

        if (mode == 2) {
            auto head = ch.FindChild("Head");
            RBX::Vec3 me{};
            if (head.Addr == 0 || rootAddr == 0 || !Aimbot::LocalPos(me)) return RBX::RbxInstance(rootAddr);
            const RBX::Vec3 hp = head.GetPos();
            const RBX::Vec3 rp = RBX::RbxInstance(rootAddr).GetPos();
            return Dist3(hp, me) <= Dist3(rp, me) ? head : RBX::RbxInstance(rootAddr);
        }

        auto head = ch.FindChild("Head");
        return head.Addr != 0 ? head : RBX::RbxInstance(rootAddr);
    }

    inline RBX::RbxInstance PartByName(RBX::RbxInstance ch, uintptr_t rootAddr, int idx) {
        switch (idx) {
        case 0: { auto h = ch.FindChild("Head"); return h.Addr != 0 ? h : RBX::RbxInstance(rootAddr); }
        case 2: {
            auto t = ch.FindChild("UpperTorso");
            if (t.Addr == 0) t = ch.FindChild("Torso");
            return t.Addr != 0 ? t : RBX::RbxInstance(rootAddr);
        }
        default: return RBX::RbxInstance(rootAddr);
        }
    }

    inline void AddLead(RBX::Vec3& pos, uintptr_t rootAddr) {
        if (!cfg.predict || cfg.predictMs <= 0.0f || rootAddr == 0) return;
        const uintptr_t prim = memory->read<uintptr_t>(rootAddr + Offsets::BasePart::Primitive);
        if (prim == 0) return;
        const RBX::Vec3 v = memory->read<RBX::Vec3>(prim + Offsets::Primitive::AssemblyLinearVelocity);
        const float lead = (std::min)(cfg.predictMs / 1000.0f, 0.12f);
        pos.X += v.X * lead;
        pos.Y += v.Y * lead;
        pos.Z += v.Z * lead;
    }

    // ------------------------------------------------------------- camera aim
    inline void CameraAim(const RBX::Mat4& viewMatrix, float screenW, float screenH) {
        if (!cfg.camAim || Globals::camera.Addr == 0) return;
        if (!KeyDown(cfg.camKey)) { dbg = 0; return; }

        HWND game = FindWindowW(nullptr, L"Roblox");
        if (!game || GetForegroundWindow() != game) { dbg = 1; return; }

        POINT m{};
        GetCursorPos(&m);
        ScreenToClient(game, &m);
        const RBX::Vec2 aimPoint{ static_cast<float>(m.x), static_cast<float>(m.y) };
        const RBX::Vec2 centre{ screenW * 0.5f, screenH * 0.5f };

        float best = 1e9f;
        RBX::Vec3 target{};
        bool found = false;

        RBX::Vec3 me{};
        const bool haveMe = Aimbot::LocalPos(me);

        for (auto& p : PlayerCache::players) {
            if (!p.isValid || TeamSkip(p)) continue;

            RBX::RbxInstance ch(p.characterAddr);
            if (Aimbot::Skip(p.playerAddr, ch)) continue;

            RBX::RbxInstance part = PickPart(ch, p.rootPartAddr, cfg.camPart);
            if (part.Addr == 0) continue;

            RBX::Vec3 wp = part.GetPos();
            RBX::Vec2 sp{};
            if (!W2S::WorldToScreen(wp, viewMatrix, RBX::Vec2{ screenW, screenH }, sp)) continue;
            if (sp.X < 0.0f || sp.Y < 0.0f || sp.X > screenW || sp.Y > screenH) continue;

            float score;
            if (cfg.camMethod == 1) {
                if (!haveMe) continue;
                score = Dist3(wp, me);
            }
            else if (cfg.camMethod == 2) score = Aimbot::GetDistance2D(centre, sp);
            else score = Aimbot::GetDistance2D(aimPoint, sp);

            if (score > cfg.camFov || score >= best) continue;

            if (cfg.airBone && Airborne(p.rootPartAddr)) {
                auto head = ch.FindChild("Head");
                if (head.Addr != 0) wp = head.GetPos();
            }

            best = score;
            target = wp;
            found = true;
        }

        if (!found) { dbg = 2; return; }

        AddLead(target, 0);

        const RBX::Vec3 cam = memory->read<RBX::Vec3>(Globals::camera.Addr + Offsets::Camera::Position);
        RBX::Vec3 dir{ target.X - cam.X, target.Y - cam.Y, target.Z - cam.Z };
        const float dl = Len3(dir);
        if (dl < 0.05f) { dbg = 3; return; }
        dir.X /= dl; dir.Y /= dl; dir.Z /= dl;

        Quat want{};
        QBasis(dir, want);

        float cur[9]{};
        for (int i = 0; i < 9; ++i)
            cur[i] = memory->read<float>(Globals::camera.Addr + Offsets::Camera::Rotation + i * 4);

        const float t = std::clamp(cfg.camSnap / 100.0f, 0.02f, 1.0f);
        const Quat from = QFromMat(cur);
        const Quat now = QSlerp(from, want, t);

        float out[9]{};
        QToMat(now, out);
        for (int i = 0; i < 9; ++i)
            memory->write<float>(Globals::camera.Addr + Offsets::Camera::Rotation + i * 4, out[i]);

        dbg = 4;
    }

    // ---------------------------------------------------------------- trigger
    inline void Trigger(const RBX::Mat4& viewMatrix, float screenW, float screenH) {
        if (!cfg.trigOn) return;

        HWND game = FindWindowW(nullptr, L"Roblox");
        if (!game || GetForegroundWindow() != game) return;

        if (cfg.trigKey != 0 && !KeyDown(cfg.trigKey)) return;

        const ULONGLONG now = GetTickCount64();
        if (now - lastTrig < static_cast<ULONGLONG>((std::max)(cfg.trigDelay, 0.0f))) return;

        POINT m{};
        GetCursorPos(&m);
        ScreenToClient(game, &m);
        const RBX::Vec2 aimPoint{ static_cast<float>(m.x), static_cast<float>(m.y) };

        for (auto& p : PlayerCache::players) {
            if (!p.isValid) continue;
            if (cfg.trigTeam && p.teamAddr != 0 && p.teamAddr == PlayerCache::localPlayerTeam) continue;
            if (Whitelist::ignore && Whitelist::Contains(p.name)) continue;

            RBX::RbxInstance ch(p.characterAddr);
            if (Aimbot::Skip(p.playerAddr, ch)) continue;

            RBX::RbxInstance part = PartByName(ch, p.rootPartAddr, cfg.trigPart);
            if (part.Addr == 0) continue;

            RBX::Vec2 sp{};
            if (!W2S::WorldToScreen(part.GetPos(), viewMatrix, RBX::Vec2{ screenW, screenH }, sp)) continue;
            if (Aimbot::GetDistance2D(aimPoint, sp) > cfg.trigFov) continue;

            Aimbot::Click();
            lastTrig = now;
            return;
        }
    }

    // ----------------------------------------------------------------- hitbox
    inline std::vector<std::pair<uintptr_t, rbx::vector3_t>> hitboxOrig;

    inline void ApplyHitbox() {
        if (!cfg.hitbox) {
            if (hitboxOrig.empty()) return;
            for (auto& e : hitboxOrig) {
                if (memory_t::is_valid(e.first))
                    memory->write<rbx::vector3_t>(e.first + Offsets::Primitive::Size, e.second);
            }
            hitboxOrig.clear();
            return;
        }

        const float s = std::clamp(cfg.hitboxScale, 1.0f, 6.0f);

        for (auto& p : PlayerCache::players) {
            if (!p.isValid) continue;
            RBX::RbxInstance ch(p.characterAddr);

            for (const char* nm : { "Head", "HumanoidRootPart" }) {
                auto part = ch.FindChild(nm);
                if (part.Addr == 0) continue;
                const uintptr_t prim = memory->read<uintptr_t>(part.Addr + Offsets::BasePart::Primitive);
                if (prim == 0) continue;

                bool known = false;
                for (auto& e : hitboxOrig) if (e.first == prim) { known = true; break; }

                const rbx::vector3_t cur = memory->read<rbx::vector3_t>(prim + Offsets::Primitive::Size);
                rbx::vector3_t base = cur;
                if (!known) {
                    hitboxOrig.emplace_back(prim, cur);
                }
                else {
                    for (auto& e : hitboxOrig) if (e.first == prim) { base = e.second; break; }
                }

                memory->write<rbx::vector3_t>(prim + Offsets::Primitive::Size,
                    rbx::vector3_t(base.x * s, base.y * s, base.z * s));
            }
        }
    }

    // --------------------------------------------------------------- movement
    inline void Movement() {
        if (!cfg.move) return;
        auto ch = Globals::localPlayer.GetModelRef();
        if (ch.Addr == 0) return;
        auto hum = ch.FindChildByClass("Humanoid");
        if (hum.Addr == 0) return;

        memory->write<float>(hum.Addr + Offsets::Humanoid::Walkspeed, cfg.speed);
        memory->write<float>(hum.Addr + Offsets::Humanoid::WalkspeedCheck, cfg.speed);
        memory->write<float>(hum.Addr + Offsets::Humanoid::JumpPower, cfg.jump);
        memory->write<float>(hum.Addr + 0x1AC, cfg.jump);
    }

    // ------------------------------------------------------------------ entry
    inline void Run(const RBX::Mat4& viewMatrix) {
        const float w = static_cast<float>(GetSystemMetrics(SM_CXSCREEN));
        const float h = static_cast<float>(GetSystemMetrics(SM_CYSCREEN));

        if (cfg.camAim || cfg.trigOn) {
            CameraAim(viewMatrix, w, h);
            Trigger(viewMatrix, w, h);
        }
        ApplyHitbox();
        Movement();
    }
}