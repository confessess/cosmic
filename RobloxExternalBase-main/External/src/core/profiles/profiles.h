#pragma once
#include <cstdint>
#include <cstring>

namespace Profiles
{
    enum Feature : uint32_t
    {
        F_None = 0u,
        F_Boxes = 1u << 0,
        F_Names = 1u << 1,
        F_Distance = 1u << 2,
        F_Health = 1u << 3,
        F_Snapline = 1u << 4,
        F_Skeleton = 1u << 5,
        F_Speed = 1u << 6,
        F_Jump = 1u << 7,
        F_Desync = 1u << 8,
    };

    inline constexpr uint32_t F_EspAll =
        F_Boxes | F_Names | F_Distance | F_Health | F_Snapline | F_Skeleton;

    inline constexpr uint32_t F_Movement = F_Speed | F_Jump | F_Desync;

    struct GameProfile
    {
        const char* id;
        const char* name;
        const char* note;
        const char* desc;
        uint32_t    features;
        float       maxDistance;
        float       fov;
        bool        supported;
    };

    // index 0 is the default and the only one wired up
    inline const GameProfile kProfiles[] =
    {
        {
            "universal", "Universal", "any  /  general",
            "generic player esp and movement, tuned for ordinary games",
            F_EspAll | F_Movement, 500.0f, 90.0f, true
        },
        {
            "bloxfruits", "Blox Fruits", "rpg  /  combat",
            "combat esp and aim assist tuned for the fruit rpg",
            F_None, 400.0f, 90.0f, false
        },
        {
            "arsenal", "Arsenal", "fps  /  aim",
            "flick aimbot and hitbox esp for the shooter",
            F_None, 300.0f, 45.0f, false
        },
        {
            "dahood", "Da Hood", "fps  /  combat",
            "esp and aim with gun aware smoothing",
            F_None, 400.0f, 60.0f, false
        },
        {
            "mm2", "Murder Mystery 2", "casual  /  esp",
            "player esp, role tags and silent aim",
            F_None, 500.0f, 90.0f, false
        },
        {
            "petsim", "Pet Simulator", "collect  /  farm",
            "coin and chest esp with auto collect",
            F_None, 300.0f, 90.0f, false
        },
        {
            "custom", "Custom", "your  /  own",
            "everything off, choose each feature yourself",
            F_None, 500.0f, 90.0f, true
        },
    };

    inline constexpr int Count = int(sizeof(kProfiles) / sizeof(kProfiles[0]));

    inline const GameProfile* At(int i)
    {
        return (i >= 0 && i < Count) ? &kProfiles[i] : &kProfiles[0];
    }

    inline int IndexOf(const char* id)
    {
        if (!id) return 0;
        for (int i = 0; i < Count; ++i)
            if (std::strcmp(kProfiles[i].id, id) == 0) return i;
        return 0;
    }

    inline const GameProfile* ById(const char* id)
    {
        return At(IndexOf(id));
    }
}