#pragma once
#include "../../../src/sdk/sdk.h"
#include "../globals/Globals.h"
#include "../variables/variables.h"

#include <vector>
#include <string>
#include <utility>
#include <unordered_map>
#include <cmath>

namespace PlayerCache {

    inline RBX::RbxInstance ResolveCharacter(RBX::RbxInstance player) {
        if (!memory_t::is_valid(player.Addr))
            return RBX::RbxInstance(0);

        const auto raw = memory->read<uintptr_t>(
            player.Addr + Offsets::Player::ModelInstance
        );

        if (!memory_t::is_valid(raw))
            return RBX::RbxInstance(0);

        return RBX::RbxInstance(raw);
    }

    inline RBX::RbxInstance FindHumanoid(RBX::RbxInstance character) {
        auto humanoid = character.FindChild("Humanoid");
        if (humanoid.Addr == 0)
            humanoid = character.FindChildByClass("Humanoid");
        return humanoid;
    }

    inline RBX::RbxInstance FindRootPart(RBX::RbxInstance character, RBX::RbxInstance humanoid) {
        if (humanoid.Addr != 0) {
            auto root = humanoid.GetRootPart();
            if (root.Addr != 0) return root;
        }
        return character.FindChild("HumanoidRootPart");
    }

    struct CachedPlayer {
        uintptr_t playerAddr;
        uintptr_t characterAddr;
        uintptr_t humanoidAddr;
        uintptr_t rootPartAddr;
        uintptr_t teamAddr;

        std::string name;
        RBX::Vec3 position;

        float health;
        float maxHealth;
        float distance;

        bool isValid;
    };

    struct Stats {
        int total = 0;
        int noModel = 0;
        int noHumanoid = 0;
        int noRoot = 0;
        int dead = 0;
        int team = 0;
        int ok = 0;
    };

    inline std::vector<CachedPlayer> players;
    inline RBX::Vec3 localPlayerPos;
    inline bool hasLocalPos = false;
    inline const char* localSource = "none";
    inline uintptr_t localPlayerTeam = 0;
    inline Stats stats;

    // names change about once a match, so they are read once per address and then
    // reused. reading them every frame was a string syscall per player per frame
    // for no gain, and it was most of the frame time.
    inline std::unordered_map<uintptr_t, std::string> nameCache;

    // character / humanoid / root / team are pointer chain walks, and each walk
    // pulls the whole child list. They only change on respawn or team switch, so
    // they are resolved on a slow tick and only the position and health are read
    // live. A dead position forces an immediate re-resolve.
    struct Resolve {
        uintptr_t character = 0;
        uintptr_t humanoid = 0;
        uintptr_t root = 0;
        uintptr_t team = 0;
        uint64_t at = 0;
    };

    inline std::unordered_map<uintptr_t, Resolve> resolveCache;
    inline constexpr uint64_t kResolveMs = 250;

    inline std::string NameOf(RBX::RbxInstance plr) {
        auto it = nameCache.find(plr.Addr);
        if (it != nameCache.end()) return it->second;

        std::string n = memory->read_string(plr.Addr + Offsets::Player::DisplayName);
        if (n.empty()) n = plr.GetName();
        if (!n.empty()) nameCache.emplace(plr.Addr, n);
        return n;
    }

    inline void ResolveLocalPos() {
        localSource = "none";
        hasLocalPos = false;

        auto localChar = ResolveCharacter(Globals::localPlayer);
        if (localChar.Addr != 0) {
            auto localHumanoid = FindHumanoid(localChar);
            auto localRoot = FindRootPart(localChar, localHumanoid);
            if (localRoot.Addr != 0) {
                const auto lp = localRoot.GetPos();
                if (std::isfinite(lp.X) && std::isfinite(lp.Y) && std::isfinite(lp.Z)) {
                    localPlayerPos = lp;
                    hasLocalPos = true;
                    localSource = "hrp";
                    return;
                }
            }
        }

        // Fallback: the camera sits on the local player and is already proven live by the projection.
        if (Globals::camera.Addr != 0) {
            const auto cp = memory->read<RBX::Vec3>(Globals::camera.Addr + Offsets::Camera::Position);
            if (std::isfinite(cp.X) && std::isfinite(cp.Y) && std::isfinite(cp.Z)) {
                localPlayerPos = cp;
                hasLocalPos = true;
                localSource = "camera";
            }
        }
    }

    inline void updateplayers() {
        stats = Stats{};

        if (Globals::players.Addr == 0 || Globals::localPlayer.Addr == 0) {
            players.clear();
            nameCache.clear();
            resolveCache.clear();
            return;
        }

        auto playerList = Globals::players.GetChildList();
        stats.total = static_cast<int>(playerList.size());

        ResolveLocalPos();

        localPlayerTeam = memory->read<uintptr_t>(
            Globals::localPlayer.Addr + Offsets::Player::Team
        );

        const uint64_t now = GetTickCount64();

        std::vector<CachedPlayer> updatedPlayers;
        updatedPlayers.reserve(playerList.size());

        for (auto& plr : playerList) {
            if (plr.Addr == Globals::localPlayer.Addr)
                continue;

            Resolve& r = resolveCache[plr.Addr];

            if (r.character == 0 || now - r.at >= kResolveMs) {
                r.character = ResolveCharacter(plr).Addr;

                if (r.character != 0) {
                    RBX::RbxInstance character(r.character);
                    r.humanoid = FindHumanoid(character).Addr;
                    r.root = FindRootPart(character, RBX::RbxInstance(r.humanoid)).Addr;
                }
                else {
                    r.humanoid = 0;
                    r.root = 0;
                }

                r.team = memory->read<uintptr_t>(plr.Addr + Offsets::Player::Team);
                r.at = now;
            }

            if (r.character == 0) { ++stats.noModel; continue; }
            if (r.root == 0) { ++stats.noRoot; continue; }

            float health = 100.0f;
            float maxHealth = 100.0f;

            if (r.humanoid != 0) {
                health = memory->read<float>(r.humanoid + Offsets::Humanoid::Health);
                maxHealth = memory->read<float>(r.humanoid + Offsets::Humanoid::MaxHealth);
            }

            if (variables::ESP::deadCheck && health <= 0) { ++stats.dead; continue; }

            if (
                variables::teamCheck &&
                r.team != 0 &&
                r.team == localPlayerTeam
                ) {
                ++stats.team;
                continue;
            }

            const auto pos = RBX::RbxInstance(r.root).GetPos();
            if (!std::isfinite(pos.X) || !std::isfinite(pos.Y) || !std::isfinite(pos.Z)) {
                // stale part after a respawn. force the chain again next pass
                r.at = 0;
                ++stats.noRoot;
                continue;
            }

            CachedPlayer cachedPlayer{};

            cachedPlayer.playerAddr = plr.Addr;
            cachedPlayer.characterAddr = r.character;
            cachedPlayer.humanoidAddr = r.humanoid;
            cachedPlayer.rootPartAddr = r.root;
            cachedPlayer.teamAddr = r.team;

            cachedPlayer.name = NameOf(plr);
            cachedPlayer.position = pos;

            if (hasLocalPos) {
                const float dx = pos.X - localPlayerPos.X;
                const float dy = pos.Y - localPlayerPos.Y;
                const float dz = pos.Z - localPlayerPos.Z;
                cachedPlayer.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
            }
            else {
                cachedPlayer.distance = 0.0f;
            }

            cachedPlayer.health = health;
            cachedPlayer.maxHealth = maxHealth;

            cachedPlayer.isValid = true;
            ++stats.ok;

            updatedPlayers.push_back(std::move(cachedPlayer));
        }

        players = std::move(updatedPlayers);

        // drop names for anyone who left, so the map can't grow forever
        for (auto it = nameCache.begin(); it != nameCache.end();) {
            bool still = false;
            for (auto& u : players) {
                if (u.playerAddr == it->first) { still = true; break; }
            }
            if (!still) it = nameCache.erase(it);
            else ++it;
        }

        for (auto it = resolveCache.begin(); it != resolveCache.end();) {
            bool still = false;
            for (auto& u : players) {
                if (u.playerAddr == it->first) { still = true; break; }
            }
            if (!still) it = resolveCache.erase(it);
            else ++it;
        }
    }

}