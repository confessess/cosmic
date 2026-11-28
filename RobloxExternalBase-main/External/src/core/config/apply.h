#pragma once
#include "../profiles/profiles.h"
#include "../variables/variables.h"
#include "config.h"

namespace Config
{
    inline uint32_t MaskFromVariables()
    {
        uint32_t m = 0;
        if (variables::ESP::boxes)           m |= Profiles::F_Boxes;
        if (variables::ESP::names)           m |= Profiles::F_Names;
        if (variables::ESP::distance)        m |= Profiles::F_Distance;
        if (variables::ESP::healthBar)       m |= Profiles::F_Health;
        if (variables::ESP::snaplines)       m |= Profiles::F_Snapline;
        if (variables::ESP::skeleton)        m |= Profiles::F_Skeleton;
        if (variables::Local::speedEnabled)  m |= Profiles::F_Speed;
        if (variables::Local::jumpEnabled)   m |= Profiles::F_Jump;
        if (variables::Local::desyncEnabled) m |= Profiles::F_Desync;
        return m;
    }

    inline void ApplyMask(uint32_t m)
    {
        variables::ESP::boxes = (m & Profiles::F_Boxes) != 0;
        variables::ESP::names = (m & Profiles::F_Names) != 0;
        variables::ESP::distance = (m & Profiles::F_Distance) != 0;
        variables::ESP::healthBar = (m & Profiles::F_Health) != 0;
        variables::ESP::snaplines = (m & Profiles::F_Snapline) != 0;
        variables::ESP::skeleton = (m & Profiles::F_Skeleton) != 0;

        variables::Local::speedEnabled = (m & Profiles::F_Speed) != 0;
        variables::Local::jumpEnabled = (m & Profiles::F_Jump) != 0;
        variables::Local::desyncEnabled = (m & Profiles::F_Desync) != 0;

        variables::ESP::enabled = (m & Profiles::F_EspAll) != 0;
    }

    inline void Apply(const Data& d)
    {
        variables::Misc::streamProof = d.streamProof;
        ApplyMask(d.features);

        if (d.fov > 0.0f) variables::Aimbot::fovRadius = d.fov;
    }

    inline void SyncMask()
    {
        if (!g_live) return;
        g_live->features = MaskFromVariables();
        Save(*g_live);
    }

    inline void SelectProfile(int index)
    {
        const Profiles::GameProfile* p = Profiles::At(index);
        if (!p) return;

        if (g_live) {
            g_live->profile = p->id;
            g_live->features = p->features;
            g_live->fov = p->fov;
            g_live->maxDistance = p->maxDistance;
        }

        ApplyMask(p->features);
        variables::Aimbot::fovRadius = p->fov;

        if (g_live) Save(*g_live);
    }
}