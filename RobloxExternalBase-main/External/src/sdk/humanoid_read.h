#pragma once
#include "offsets.h"
#include "sdk.h"
#include "../memory/memory.h"

namespace RBX {
    inline float GetWalkSpeed(RBX::RbxInstance humanoid) {
        if (humanoid.Addr == 0) return 0.0f;
        return memory->read<float>(humanoid.Addr + Offsets::Humanoid::Walkspeed);
    }

    inline float GetJumpPower(RBX::RbxInstance humanoid) {
        if (humanoid.Addr == 0) return 0.0f;
        return memory->read<float>(humanoid.Addr + Offsets::Humanoid::JumpPower);
    }
}