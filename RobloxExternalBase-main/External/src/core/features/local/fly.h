#pragma once
#include "../../../sdk/sdk.h"
#include "../../../core/globals/globals.h"
#include "../../../core/cache/cache.h"
#include "../../../core/variables/variables.h"
#include <cmath>
#include <atomic>
#include <thread>
#include <vector>

// external movement. can-collide is cleared on every part in the character, not
// just the root: the root already has it off, the legs are what hold you on the
// floor. the hop happens on every engage and proves the write channel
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
    inline constexpr int kMaxMisses = 10;
    inline constexpr int kReassert = 10;
    inline constexpr int kStateTick = 4;

    inline bool flying = false;
    inline uintptr_t prim = 0;
    inline uintptr_t humanoid = 0;
    inline uintptr_t charAddr = 0;

    inline RBX::Vec3 smooth{};
    inline float hoverY = 0.0f;
    inline double lastQpc = 0.0;
    inline int appliedMode = -1;
    inline int misses = 0;
    inline int reassertTick = 0;
    inline int stateTick = 0;

    inline std::vector<uintptr_t> cleared;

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
        if (p == 0 || !memory_t::is_valid(p)) return;
        unsigned char f = memory->read<unsigned char>(p + Offsets::Primitive::Flags);
        f = on ? static_cast<unsigned char>(f | bit) : static_cast<unsigned char>(f & ~bit);
        memory->write<unsigned char>(p + Offsets::Primitive::Flags, f);
    }

    inline void SetState(uintptr_t h, int id) {
        if (h == 0 || !memory_t::is_valid(h)) return;

        const uintptr_t sp = memory->read<uintptr_t>(h + Offsets::Humanoid::HumanoidState);
        if (!memory_t::is_valid(sp)) return;

        memory->write<int>(sp + Offsets::Humanoid::HumanoidStateID, id);
    }

    inline void KillMotion(uintptr_t p) {
        if (p == 0 || !memory_t::is_valid(p)) return;
        memory->write<RBX::Vec3>(p + Offsets::Primitive::AssemblyLinearVelocity, RBX::Vec3{});
        memory->write<RBX::Vec3>(p + Offsets::Primitive::AssemblyAngularVelocity, RBX::Vec3{});
    }

    inline void RestoreCleared() {
        for (uintptr_t p : cleared) {
            if (!memory_t::is_valid(p)) continue;
            SetFlag(p, static_cast<unsigned char>(Offsets::PrimitiveFlags::CanCollide), true);
            KillMotion(p);
        }
        cleared.clear();
    }

    // every part, not just the root. the root is already non-colliding in R15,
    // so clearing only that left the legs welded to the floor
    inline void ClearCollisions(RBX::RbxInstance character) {
        for (auto& part : character.GetChildList()) {
            const uintptr_t pr = part.GetPrimitivePtr();
            if (pr == 0) continue;

            SetFlag(pr, static_cast<unsigned char>(Offsets::PrimitiveFlags::CanCollide), false);
            KillMotion(pr);

            bool known = false;
            for (uintptr_t e : cleared) if (e == pr) { known = true; break; }
            if (!known) cleared.push_back(pr);
        }
    }

    inline void Writer() {
        while (writerRun.load()) {
            const uintptr_t p = wPrim.load();
            const uintptr_t h = wHum.load();

            if (h && memory_t::is_valid(h)) {
                memory->write<unsigned char>(h + Offsets::Humanoid::AutoRotate, 0);
                memory->write<unsigned char>(h + Offsets::Humanoid::EvaluateStateMachine, 0);
                memory->write<RBX::Vec3>(h + Offsets::Humanoid::MoveDirection, RBX::Vec3{});
                memory->write<float>(h + Offsets::Humanoid::Walkspeed, 0.0f);
            }

            if (p && memory_t::is_valid(p)) {
                if (wMode.load() == M_VELOCITY) {
                    memory->write<RBX::Vec3>(p + Offsets::Primitive::AssemblyLinearVelocity,
                        RBX::Vec3{ vX.load(), vY.load(), vZ.load() });
                }
                else {
                    // velocity first, then the transform, so the solver reads the
                    // new position with no leftover momentum behind it
                    KillMotion(p);
                    memory->write<RBX::Vec3>(p + Offsets::Primitive::Position,
                        RBX::Vec3{ pX.load(), pY.load(), pZ.load() });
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

        // only put collisions back if these pointers still belong to the live
        // character. after a respawn they are freed, and the read-modify-write
        // into freed primitives is what crashed the client
        const auto cur = PlayerCache::ResolveCharacter(Globals::localPlayer);
        if (cur.Addr != 0 && cur.Addr == charAddr) RestoreCleared();
        else cleared.clear();

        if (humanoid && memory_t::is_valid(humanoid)) {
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
        charAddr = 0;
        misses = 0;
        reassertTick = 0;
        stateTick = 0;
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

    // the camera cframe offsets moved on this build, so the basis comes off the
    // view matrix instead. row 2 is the camera's -forward, row 0 is its right,
    // and both are flattened to the horizontal plane
    inline void Basis(RBX::Vec3& look, RBX::Vec3& right) {
        look = { 0.0f, 0.0f, -1.0f };
        right = { 1.0f, 0.0f, 0.0f };
        dbgPitch = 0.0f;

        if (Globals::renderEngine.Addr != 0) {
            const RBX::Mat4 vm = Globals::renderEngine.GetViewMat();

            const RBX::Vec3 fwd{ -vm.data[8], -vm.data[9], -vm.data[10] };
            const RBX::Vec3 rt{ vm.data[0], vm.data[1], vm.data[2] };

            const float fLen = std::sqrt(fwd.X * fwd.X + fwd.Y * fwd.Y + fwd.Z * fwd.Z);
            const float fFlat = std::sqrt(fwd.X * fwd.X + fwd.Z * fwd.Z);

            if (std::isfinite(fLen) && fLen > 0.5f && std::isfinite(fFlat) && fFlat > 0.02f) {
                look = { fwd.X / fFlat, 0.0f, fwd.Z / fFlat };
                dbgPitch = fwd.Y / fLen;
                dbgSrc = "viewmatrix";
            }

            const float rFlat = std::sqrt(rt.X * rt.X + rt.Z * rt.Z);
            if (std::isfinite(rFlat) && rFlat > 0.5f) right = { rt.X / rFlat, 0.0f, rt.Z / rFlat };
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
        if (!game) {
            if (flying) Release();
            return;
        }

        // losing focus stops INPUT, not the flight. releasing on focus loss let
        // the character fall out of the world while alt-tabbed
        const bool focused = (GetForegroundWindow() == game) || variables::menuOpen;

        auto character = PlayerCache::ResolveCharacter(Globals::localPlayer);
        auto hum = character.Addr ? PlayerCache::FindHumanoid(character) : RBX::RbxInstance(0);
        auto root = hum.Addr ? PlayerCache::FindRootPart(character, hum) : RBX::RbxInstance(0);
        const uintptr_t p = root.Addr ? root.GetPrimitivePtr() : 0;

        // one bad frame must not tear the whole thing down: the writer keeps
        // holding the last position while the pointers come back
        if (character.Addr == 0 || hum.Addr == 0 || root.Addr == 0 || p == 0) {
            if (++misses > kMaxMisses) { misses = 0; Release(); }
            return;
        }
        misses = 0;

        // a respawn is a new character, not a new primitive pointer. keying the
        // hop off the pointer made it fire on any transient read
        const bool newChar = (character.Addr != charAddr);
        const bool respawned = newChar || (p != prim);

        if (newChar) charAddr = character.Addr;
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

            // a new character means the old list is freed memory, so it is
            // dropped rather than restored. every engage re-clears, otherwise a
            // toggle off/on left collisions restored and nothing holding you up
            if (newChar) cleared.clear();
            ClearCollisions(character);

            reassertTick = 0;
            stateTick = 0;

            RBX::Vec3 start = memory->read<RBX::Vec3>(prim + Offsets::Primitive::Position);
            if (std::isfinite(start.X) && std::isfinite(start.Y) && std::isfinite(start.Z)) {
                // always hop, so a re-engage from under the floor gets out again
                start.Y += kHop;
                memory->write<RBX::Vec3>(prim + Offsets::Primitive::Position, start);
            }

            hoverY = start.Y;

            // seed the writer immediately, otherwise it starts by slamming the
            // previous engage's position back over the hop
            pX.store(start.X);
            pY.store(start.Y);
            pZ.store(start.Z);
            vX.store(0.0f);
            vY.store(0.0f);
            vZ.store(0.0f);

            appliedMode = variables::Local::flyMode;

            wPrim.store(prim);
            wHum.store(humanoid);
            wMode.store(variables::Local::flyMode);

            StartWriter();
        }

        wMode.store(variables::Local::flyMode);

        // the game restores can-collide on respawn and on some state changes, so
        // it is re-asserted on a slow tick against the live character
        if (++reassertTick >= kReassert) {
            reassertTick = 0;
            ClearCollisions(character);
        }

        // the state pointer read is not free, and the state does not need
        // refreshing every frame
        if (++stateTick >= kStateTick) {
            stateTick = 0;
            if (humanoid) SetState(humanoid, kStateFlying);
        }

        const float dt = Delta();

        RBX::Vec3 look{}, right{};
        Basis(look, right);

        RBX::Vec3 dir{};

        if (focused) {
            if (Held('W')) { dir.X += look.X; dir.Z += look.Z; }
            if (Held('S')) { dir.X -= look.X; dir.Z -= look.Z; }
            if (Held('D')) { dir.X += right.X; dir.Z += right.Z; }
            if (Held('A')) { dir.X -= right.X; dir.Z -= right.Z; }

            if (Held(VK_SPACE)) dir.Y += 1.0f;
            if (Held(VK_LCONTROL)) dir.Y -= 1.0f;
        }

        const float m = std::sqrt(dir.X * dir.X + dir.Y * dir.Y + dir.Z * dir.Z);
        const float speed = (std::max)(variables::Local::flySpeed, 0.5f);

        RBX::Vec3 target{};
        if (m > 0.001f) {
            const float s = speed / m;
            target = { dir.X * s, dir.Y * s, dir.Z * s };
        }

        if (variables::Local::flyMode == M_VELOCITY) {
            // velocity is rewritten every millisecond, so gravity never gets to
            // accumulate. a small bias covers the residue between solver ticks
            vX.store(target.X);
            vY.store(target.Y + Gravity() / 240.0f);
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