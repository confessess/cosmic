#pragma once
#include "../../../sdk/sdk.h"
#include "../../../core/globals/globals.h"
#include "../../../core/cache/cache.h"
#include "../../../core/variables/variables.h"
#include <cmath>
#include <atomic>
#include <thread>

// external movement. on engage the part is hopped four studs with one absolute
// write, which both proves the write channel and clears the floor in a single
// step. can-collide is cleared while flying and the state machine is off
namespace Fly {
    enum Mode : int {
        M_VELOCITY = 0,
        M_CFRAME,
        M_TWEEN,
        M_ANCHORED
    };

    inline constexpr int kStateFlying = 13;
    inline constexpr int kStateRunning = 5;
    inline constexpr float kHop = 4.0f;

    inline bool flying = false;
    inline uintptr_t prim = 0;
    inline uintptr_t humanoid = 0;

    inline RBX::Vec3 smooth{};
    inline float hoverY = 0.0f;
    inline double lastQpc = 0.0;
    inline int appliedMode = -1;

    inline bool anchored = false;
    inline float savedWalk = 0.0f;

    inline RBX::Vec3 dbgLook{};
    inline float dbgPitch = 0.0f;
    inline float dbgCurY = 0.0f;
    inline float dbgHoverY = 0.0f;
    inline const char* dbgSrc = "none";

    inline std::thread writer;
    inline std::atomic<bool> writerRun{ false };
    inline std::atomic<uintptr_t> wPrim{ 0 };
    inline std::atomic<uintptr_t> wHum{ 0 };
    inline std::atomic<int> wMode{ 0 };
    inline std::atomic<float> pX{ 0.0f }, pY{ 0.0f }, pZ{ 0.0f };
    inline std::atomic<float> vX{ 0.0f }, vY{ 0.0f }, vZ{ 0.0f };

    inline bool Held(int vk) { return vk != 0 && (GetAsyncKeyState(vk) & 0x8000) != 0; }

    inline void SetFlag(uintptr_t p, unsigned char bit, bool on) {
        if (p == 0) return;
        unsigned char f = memory->read<unsigned char>(p + Offsets::Primitive::Flags);
        f = on ? static_cast<unsigned char>(f | bit) : static_cast<unsigned char>(f & ~bit);
        memory->write<unsigned char>(p + Offsets::Primitive::Flags, f);
    }

    inline void SetState(uintptr_t h, int id) {
        if (h == 0) return;

        const uintptr_t sp = memory->read<uintptr_t>(h + Offsets::Humanoid::HumanoidState);
        if (!memory_t::is_valid(sp)) return;

        memory->write<int>(sp + Offsets::Humanoid::HumanoidStateID, id);
    }

    inline void Writer() {
        while (writerRun.load()) {
            const uintptr_t p = wPrim.load();
            const uintptr_t h = wHum.load();

            if (h) {
                memory->write<unsigned char>(h + Offsets::Humanoid::AutoRotate, 0);
                memory->write<unsigned char>(h + Offsets::Humanoid::EvaluateStateMachine, 0);
                memory->write<RBX::Vec3>(h + Offsets::Humanoid::MoveDirection, RBX::Vec3{});
                memory->write<float>(h + Offsets::Humanoid::Walkspeed, 0.0f);
            }

            if (p) {
                SetFlag(p, static_cast<unsigned char>(Offsets::PrimitiveFlags::CanCollide), false);

                if (wMode.load() == M_VELOCITY) {
                    memory->write<RBX::Vec3>(p + Offsets::Primitive::AssemblyLinearVelocity,
                        RBX::Vec3{ vX.load(), vY.load(), vZ.load() });
                }
                else {
                    memory->write<RBX::Vec3>(p + Offsets::Primitive::Position,
                        RBX::Vec3{ pX.load(), pY.load(), pZ.load() });
                    memory->write<RBX::Vec3>(p + Offsets::Primitive::AssemblyLinearVelocity, RBX::Vec3{});
                }
            }

            Sleep(1);
        }
    }

    inline void StartWriter() {
        if (writerRun.load()) return;

        writerRun.store(true);

        if (writer.joinable()) writer.join();
        writer = std::thread(Writer);
    }

    inline void StopWriter() {
        writerRun.store(false);

        if (writer.joinable()) writer.join();
    }

    inline void Release() {
        wPrim.store(0);
        wHum.store(0);
        StopWriter();

        if (prim) {
            SetFlag(prim, static_cast<unsigned char>(Offsets::PrimitiveFlags::CanCollide), true);
            memory->write<RBX::Vec3>(prim + Offsets::Primitive::AssemblyLinearVelocity, RBX::Vec3{});
        }
        if (humanoid) {
            memory->write<unsigned char>(humanoid + Offsets::Humanoid::EvaluateStateMachine, 1);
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
        dbgPitch = 0.0f;
        dbgCurY = 0.0f;
        dbgHoverY = 0.0f;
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

    inline void Basis(RBX::Vec3& look, RBX::Vec3& right) {
        look = { 0.0f, 0.0f, -1.0f };
        right = { 1.0f, 0.0f, 0.0f };
        dbgPitch = 0.0f;

        if (Globals::camera.Addr != 0) {
            const auto cf = memory->read<RBX::CFrame>(Globals::camera.Addr + Offsets::Camera::Rotation);

            const RBX::Vec3 raw{ -cf.data[2], -cf.data[5], -cf.data[8] };
            RBX::Vec3 r{ cf.data[0], 0.0f, cf.data[6] };

            const float rawLen = std::sqrt(raw.X * raw.X + raw.Y * raw.Y + raw.Z * raw.Z);
            const float flat = std::sqrt(raw.X * raw.X + raw.Z * raw.Z);

            if (std::isfinite(rawLen) && rawLen > 0.5f && std::isfinite(flat) && flat > 0.02f) {
                look = { raw.X / flat, 0.0f, raw.Z / flat };
                dbgPitch = raw.Y / rawLen;
                dbgSrc = "cframe";
            }

            const float rl = std::sqrt(r.X * r.X + r.Z * r.Z);
            if (std::isfinite(rl) && rl > 0.5f) right = { r.X / rl, 0.0f, r.Z / rl };
        }

        if (variables::Local::flyFlip) {
            look.X = -look.X; look.Z = -look.Z;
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

                    memory->write<unsigned char>(humanoid + Offsets::Humanoid::EvaluateStateMachine, 0);
                    SetState(humanoid, kStateFlying);
                }
            }

            RBX::Vec3 start = memory->read<RBX::Vec3>(prim + Offsets::Primitive::Position);
            if (std::isfinite(start.X) && std::isfinite(start.Y) && std::isfinite(start.Z)) {
                // one big absolute write. clears the floor in a single step and
                // makes it obvious whether the channel works at all
                start.Y += kHop;
                memory->write<RBX::Vec3>(prim + Offsets::Primitive::Position, start);
            }

            hoverY = start.Y;
            appliedMode = variables::Local::flyMode;

            wPrim.store(prim);
            wHum.store(humanoid);
            wMode.store(variables::Local::flyMode);

            StartWriter();
        }

        wMode.store(variables::Local::flyMode);

        if (humanoid) SetState(humanoid, kStateFlying);

        const float dt = Delta();

        RBX::Vec3 look{}, right{};
        Basis(look, right);

        RBX::Vec3 dir{};

        if (Held('W')) { dir.X += look.X; dir.Z += look.Z; }
        if (Held('S')) { dir.X -= look.X; dir.Z -= look.Z; }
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
            vX.store(target.X);
            vY.store(target.Y + Gravity() / 60.0f + 2.0f);
            vZ.store(target.Z);
            return;
        }

        if (dt <= 0.0f) return;

        RBX::Vec3 cur = memory->read<RBX::Vec3>(prim + Offsets::Primitive::Position);
        if (!std::isfinite(cur.X) || !std::isfinite(cur.Y) || !std::isfinite(cur.Z)) return;

        dbgCurY = cur.Y;
        dbgHoverY = hoverY;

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

        pX.store(next.X);
        pY.store(next.Y);
        pZ.store(next.Z);
    }
}