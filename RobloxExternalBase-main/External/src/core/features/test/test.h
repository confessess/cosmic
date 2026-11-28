#pragma once
// Hitbox expander. Sizes are stored on first touch and restored on uncheck.
// Remove: delete this file, the include + Test::Run call in main.cpp, the
// include in render.h.

#include "../../../sdk/sdk.h"
#include "../../globals/globals.h"
#include "../../cache/cache.h"
#include <vector>
#include <utility>
#include <algorithm>

namespace Test {

    struct Config {
        bool hitbox = false;
        float hitboxScale = 1.6f;
    };

    inline Config cfg;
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
                if (!known) hitboxOrig.emplace_back(prim, cur);
                else for (auto& e : hitboxOrig) if (e.first == prim) { base = e.second; break; }

                memory->write<rbx::vector3_t>(prim + Offsets::Primitive::Size,
                    rbx::vector3_t(base.x * s, base.y * s, base.z * s));
            }
        }
    }

    inline void Run(const RBX::Mat4&) { ApplyHitbox(); }
}