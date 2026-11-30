#pragma once
#include "../../../sdk/sdk.h"
#include "../../../core/globals/globals.h"
#include "../../../core/cache/cache.h"
#include "../../../core/variables/variables.h"
#include <cmath>

// external movement. direction is taken from the view matrix and sanity checked,
// falling back to the camera CFrame if the matrix is not in the expected layout.
// position is written from the live value every frame with velocity held at zero
namespace Fly {
    enum Mode : int {
        M_VELOCITY = 0,
        M_CFRAME,
        M_TWEEN,
        M_ANCHORED
    };

    inline constexpr int kStateFlying = 13;
    inline constexpr int kStateRunning = 5;

    inline bool flying = false;
    inline uintptr_t prim = 0;
    inline uintptr_t humanoid = 0;

    inline RBX::Vec3 smooth{};
    inline float hoverY = 0.0f;
    inline double lastQpc = 0.0;
    inline int appliedMode = -1;

    inline bool anchored = false;
    inline float savedWalk = 0.0f;

    // surfaced in the misc tab
    inline RBX::Vec3 dbgLook{};
    inline const char* dbgSrc = "none";

    inline bool Held(int vk) { return vk != 0 && (GetAsyncKeyState(vk) & 0x8000) != 0; }

    inline void SetState(uintptr_t h, int id) {
        if (h == 0) return;

        const uintptr_t sp = memory->read<uintptr_t>(h + Offsets::Humanoid::HumanoidState);
        if (!memory_t::is_valid(sp)) return;

        memory->write<int>(sp + Offsets::Humanoid::HumanoidStateID, id);
    }

    inline void HoldHumanoid(uintptr_t h) {
        if (h == 0) return;

        memory->write<unsigned char>(h + Offsets::Humanoid::AutoRotate, 0);
        memory->write<RBX::Vec3>(h + Offsets::Humanoid::MoveDirection, RBX::Vec3{});
        memory->write<float>(h + Offsets::Humanoid::Walkspeed, 0.0f);
    }

    inline void Release() {
        if (prim) {
            memory->write<RBX::Vec3>(prim + Offsets::Primitive::AssemblyLinearVelocity, RBX::Vec3{});
        }
        if (humanoid) {
            memory->write<unsigned char>(humanoid + Offsets::Humanoid::AutoRotate, 1);
            memory->write<RBX::Vec3>(humanoid + Offsets::Humanoid::MoveDirection, RBX::Vec3{});

            if (savedWalk > 0.0f && savedWalk < 1000.0f)
                memory->write<float>(humanoid + Offsets::Humanoid::Walkspeed, savedWalk);

            SetState(humanoid, kStateRunning);
        }
        flying = false;
        prim = 0;
        humanoid = 0;
        smooth = {};
        hoverY = 0.0f;
        lastQpc = 0.0;
        appliedMode = -1;
        anchored = false;
        savedWalk = 0.0f;
        dbgLook = {};
        dbgSrc = "none";
    }

    inline float Delta() {
        LARGE_INTEGER q{};
        QueryPerformanceCounter(&q);

        const double now = static_cast<double>(q.QuadPart);
        if (lastQpc <= 0.0) { lastQpc = now; return 0.0f; }

        static const double freq = [] {
            LARGE_INTEGER f{};
            QueryPerformanceFrequency(&f);
            return static_cast<double>(f.QuadPart);
            }();

        double dt = (now - lastQpc) / freq;
        lastQpc = now;

        if (!(dt > 0.0)) return 0.0f;
        if (dt > 0.1) dt = 0.1;
        return static_cast<float>(dt);
    }

    inline float Gravity() {
        static float cached = 0.0f;
        static uint64_t at = 0;

        const uint64_t now = GetTickCount64();
        if (cached != 0.0f && now - at < 5000) return cached;

        at = now;

        if (Globals::workspace.Addr != 0) {
            const RBX::Vec3 g = memory->read<RBX::Vec3>(
                Globals::workspace.Addr + Offsets::Workspace::ReadOnlyGravity);

            const float mag = std::fabs(g.Y);
            if (std::isfinite(mag) && mag > 1.0f && mag < 2000.0f) {
                cached = mag;
                return cached;
            }
        }

        cached = 196.2f;
        return cached;
    }

    // view matrix first. if the upper left 3x3 does not look like a rotation the
    // matrix is in the other layout, so the camera CFrame is used instead
    inline void Basis(RBX::Vec3& look, RBX::Vec3& right) {
        look = { 0.0f, 0.0f, -1.0f };
        right = { 1.0f, 0.0f, 0.0f };

        const RBX::Mat4 vm = Globals::renderEngine.GetViewMat();
        RBX::Vec3 f{ -vm.data[2], -vm.data[6], -vm.data[10] };
        RBX::Vec3 r{ vm.data[0], vm.data[4], vm.data[8] };

        const float fl = std::sqrt(f.X * f.X + f.Y * f.Y + f.Z * f.Z);
        const float rl = std::sqrt(r.X * r.X + r.Z * r.Z);

        if (std::isfinite(fl) && fl > 0.7f && fl < 1.3f && std::isfinite(rl) && rl > 0.7f && rl < 1.3f) {
            look = { f.X / fl, f.Y / fl, f.Z / fl };
            right = { r.X / rl, 0.0f, r.Z / rl };
            dbgSrc = "matrix";
        }
        else if (Globals::camera.Addr != 0) {
            const auto cf = memory->read<RBX::CFrame>(Globals::camera.Addr + Offsets::Camera::Rotation);

            RBX::Vec3 cl{ -cf.data[2], -cf.data[5], -cf.data[8] };
            RBX::Vec3 cr{ cf.data[0], 0.0f, cf.data[6] };

            const float cll = std::sqrt(cl.X * cl.X + cl.Y * cl.Y + cl.Z * cl.Z);
            const float crl = std::sqrt(cr.X * cr.X + cr.Z * cr.Z);

            if (std::isfinite(cll) && cll > 0.7f && cll < 1.3f) {
                look = { cl.X / cll, cl.Y / cll, cl.Z / cll };
                if (std::isfinite(crl) && crl > 0.7f) right = { cr.X / crl, 0.0f, cr.Z / crl };
                dbgSrc = "cframe";
            }
            else {
                dbgSrc = "bad";
            }
        }

        if (variables::Local::flyFlip) {
            look.X = -look.X; look.Y = -look.Y; look.Z = -look.Z;
            right.X = -right.X; right.Z = -right.Z;
        }

        dbgLook = look;
    }

    inline void Update() {
        if (!variables::Local::flyEnabled) {
            if (flying) Release();
            return;
        }

        HWND game = FindWindowW(nullptr, L"Roblox");
        if (!game || GetForegroundWindow() != game) {
            if (flying) Release();
            return;
        }

        auto character = PlayerCache::ResolveCharacter(Globals::localPlayer);
        if (character.Addr == 0) { Release(); return; }

        auto hum = PlayerCache::FindHumanoid(character);
        auto root = PlayerCache::FindRootPart(character, hum);
        if (root.Addr == 0) { Release(); return; }

        const uintptr_t p = root.GetPrimitivePtr();
        if (p == 0) { Release(); return; }

        const bool respawned = (p != prim);

        prim = p;
        humanoid = hum.Addr;

        if (!flying || respawned) {
            if (!flying) {
                flying = true;
                smooth = {};
                lastQpc = 0.0;

                if (humanoid) {
                    const float w = memory->read<float>(humanoid + Offsets::Humanoid::Walkspeed);
                    if (std::isfinite(w) && w > 0.0f && w < 1000.0f) savedWalk = w;
                }
            }

            const RBX::Vec3 start = memory->read<RBX::Vec3>(prim + Offsets::Primitive::Position);
            hoverY = start.Y;
            appliedMode = variables::Local::flyMode;

            SetState(humanoid, kStateFlying);
        }

        HoldHumanoid(humanoid);

        const float dt = Delta();

        RBX::Vec3 look{}, right{};
        Basis(look, right);

        RBX::Vec3 dir{};

        if (Held('W')) { dir.X += look.X; dir.Y += look.Y; dir.Z += look.Z; }
        if (Held('S')) { dir.X -= look.X; dir.Y -= look.Y; dir.Z -= look.Z; }
        if (Held('D')) { dir.X += right.X; dir.Z += right.Z; }
        if (Held('A')) { dir.X -= right.X; dir.Z -= right.Z; }

        const bool up = Held(VK_SPACE);
        const bool down = Held(VK_LCONTROL);

        if (up) dir.Y += 1.0f;
        if (down) dir.Y -= 1.0f;

        const float m = std::sqrt(dir.X * dir.X + dir.Y * dir.Y + dir.Z * dir.Z);
        const float speed = (std::max)(variables::Local::flySpeed, 0.5f);

        RBX::Vec3 target{};
        if (m > 0.001f) {
            const float s = speed / m;
            target = { dir.X * s, dir.Y * s, dir.Z * s };
        }

        if (variables::Local::flyMode == M_VELOCITY) {
            RBX::Vec3 vel = target;
            if (std::fabs(vel.Y) < 0.5f) vel.Y += Gravity() / 60.0f;

            memory->write<RBX::Vec3>(prim + Offsets::Primitive::AssemblyLinearVelocity, vel);
            return;
        }

        if (dt <= 0.0f) return;

        RBX::Vec3 cur = memory->read<RBX::Vec3>(prim + Offsets::Primitive::Position);
        if (!std::isfinite(cur.X) || !std::isfinite(cur.Y) || !std::isfinite(cur.Z)) return;

        RBX::Vec3 step = target;

        if (variables::Local::flyMode == M_TWEEN) {
            const float k = std::clamp(dt * 8.0f, 0.0f, 1.0f);
            smooth.X += (target.X - smooth.X) * k;
            smooth.Y += (target.Y - smooth.Y) * k;
            smooth.Z += (target.Z - smooth.Z) * k;
            step = smooth;
        }
        else {
            smooth = target;
        }

        RBX::Vec3 next{ cur.X + step.X * dt, cur.Y, cur.Z + step.Z * dt };

        if (std::fabs(step.Y) > 0.5f) {
            next.Y = cur.Y + step.Y * dt;
            hoverY = next.Y;
        }
        else {
            next.Y = hoverY;
        }

        if (!std::isfinite(next.X) || !std::isfinite(next.Y) || !std::isfinite(next.Z)) return;

        memory->write<RBX::Vec3>(prim + Offsets::Primitive::Position, next);
        memory->write<RBX::Vec3>(prim + Offsets::Primitive::AssemblyLinearVelocity, RBX::Vec3{});
    }
}