#pragma once
#include "../../src/sdk/offsets.h"
#include "../../src/sdk/math.h"
#include "../../src/memory/memory.h"
#include <string>
#include <vector>
#include <cmath>
namespace RBX {

    inline bool IsPlausibleClassName(const std::string& name) {
        if (name.empty() || name.size() > 64) return false;
        for (unsigned char c : name) {
            if (c < 0x20 || c > 0x7E) return false;
        }
        return true;
    }

    inline void WriteString(std::uint64_t address, const std::string& value) {
        const auto currentCapacity = memory->read<uint64_t>(address + 0x18);

        if (value.size() > currentCapacity) {
            void* newMemory = VirtualAllocEx(memory->get_process_handle(), nullptr, value.size() + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (newMemory) {
                uint64_t newAddress = (uint64_t)newMemory;
                for (size_t i = 0; i < value.size(); i++) {
                    memory->write<char>(newAddress + i, value[i]);
                }
                memory->write<char>(newAddress + value.size(), '\0');

                memory->write<uint64_t>(address, newAddress);
                memory->write<uint64_t>(address + Offsets::Misc::StringLength, value.size());
                memory->write<uint64_t>(address + 0x18, value.size());
            }
        }
        else {
            std::uint64_t stringAddress = currentCapacity >= 16u ? memory->read<std::uint64_t>(address) : address;

            for (size_t i = 0; i < value.size(); i++) {
                memory->write<char>(stringAddress + i, value[i]);
            }
            memory->write<char>(stringAddress + value.size(), '\0');
            memory->write<uint64_t>(address + Offsets::Misc::StringLength, value.size());
        }
    }

    struct Vec2 {
        float X{ 0 };
        float Y{ 0 };
    };

    struct Vec3 {
        float X{ 0 };
        float Y{ 0 };

        float Z{ 0 };
    };

    struct Vec4 {
        float X{ 0 };
        float Y{ 0 };
        float Z{ 0 };
        float W{ 0 };
    };


    struct Mat4 {
        float data[16];
    };

    struct CFrame {
        float data[12];

        Vec3 GetRightVector() const {
            return { data[0], data[3], data[6] };
        }

        Vec3 GetUpVector() const {
            return { data[1], data[4], data[7] };
        }

        Vec3 GetLookVector() const {
            return { data[2], data[5], data[8] };
        }

        Vec3 GetPosition() const {
            return { data[9], data[10], data[11] };
        }
    };

    class RbxInstance {
    public:
        uintptr_t Addr;

        RbxInstance(uintptr_t addr) : Addr(addr) {}

        std::string GetName() {
            if (!memory_t::is_valid(Addr)) return {};

            const auto nameContainer = memory->read<uintptr_t>(Addr + Offsets::Instance::NameContainer);
            if (!memory_t::is_valid(nameContainer)) return {};

            auto name = memory->read_string(nameContainer + Offsets::Instance::Name);
            if (name.empty()) name = memory->read_string(nameContainer);
            return name;
        }

        std::string GetClass() {
            if (!memory_t::is_valid(Addr)) return {};

            const uintptr_t classDesc = memory->read<uintptr_t>(Addr + Offsets::Instance::ClassDescriptor);
            if (!memory_t::is_valid(classDesc)) return {};

            const uintptr_t namePtr = memory->read<uintptr_t>(classDesc + Offsets::Instance::ClassName);
            if (!memory_t::is_valid(namePtr)) return {};

            // Descriptor names are usually a direct char*.
            std::string name = memory->read_string(namePtr);
            if (IsPlausibleClassName(name)) return name;

            // Some builds hang the name off a container instead.
            name = memory->read_string(namePtr + Offsets::Instance::Name);
            if (IsPlausibleClassName(name)) return name;

            name = memory->read_string(namePtr);
            if (IsPlausibleClassName(name)) return name;

            return {};
        }

        RbxInstance GetParent() {
            return RbxInstance(memory->read<uintptr_t>(Addr + Offsets::Instance::Parent));
        }


        std::vector<RbxInstance> GetChildList() {
            std::vector<RbxInstance> childList;

            if (Addr == 0) return childList;

            uintptr_t childStart = memory->read<uintptr_t>(Addr + Offsets::Instance::ChildrenStart);
            if (childStart == 0) return childList;

            uintptr_t childEnd = memory->read<uintptr_t>(childStart + Offsets::Instance::ChildrenEnd);
            uintptr_t current = memory->read<uintptr_t>(childStart);

            if (childEnd == 0 || current == 0 || childEnd < current) return childList;

            constexpr size_t maxChildren = 4096;
            size_t childCount = 0;

            for (uintptr_t ptr = current; ptr < childEnd && childCount < maxChildren; ptr += 0x10, ++childCount) {
                uintptr_t childAddr = memory->read<uintptr_t>(ptr);
                if (childAddr == 0) continue;
                childList.emplace_back(childAddr);
            }

            return childList;
        }
        RbxInstance FindChild(const std::string& targetName) {
            auto children = GetChildList();

            for (auto& child : children) {
                if (child.GetName() == targetName) {
                    return child;
                }
            }

            return RbxInstance(0);
        }

        RbxInstance FindFirstChild(const std::string& targetName) {
            return FindChild(targetName);
        }

        RbxInstance FindChildByClass(const std::string& targetClass) {
            auto children = GetChildList();

            for (auto& child : children) {
                const auto cls = child.GetClass();
                if (!cls.empty() && cls == targetClass) {
                    return child;
                }
            }

            return RbxInstance(0);
        }

        // Root part straight off the Humanoid - no name lookup needed.
        RbxInstance GetRootPart() {
            if (!memory_t::is_valid(Addr)) return RbxInstance(0);
            const auto part = memory->read<uintptr_t>(Addr + Offsets::Humanoid::HumanoidRootPart);
            if (!memory_t::is_valid(part)) return RbxInstance(0);
            return RbxInstance(part);
        }

        RbxInstance WaitChild(const std::string& targetName) {
            while (true) {
                auto children = GetChildList();


                for (auto& child : children) {
                    if (child.GetName() == targetName) {
                        return child;
                    }
                }
            }
        }

        uintptr_t GetPrimitivePtr() {
            return memory->read<uintptr_t>(Addr + Offsets::BasePart::Primitive);
        }


        Vec3 GetPos() {
            uintptr_t prim = GetPrimitivePtr();
            if (prim == 0) return {};
            return memory->read<Vec3>(prim + Offsets::Primitive::Position);

        }

        CFrame GetCFrame() {
            uintptr_t prim = GetPrimitivePtr();
            if (prim == 0) return {};
            return memory->read<CFrame>(prim + Offsets::Primitive::Rotation);
        }

        RbxInstance GetModelRef() {
            return RbxInstance(memory->read<uintptr_t>(Addr + Offsets::Player::ModelInstance));
        }

        RbxInstance GetLocalPlayer() const {
            return RbxInstance(memory->read<uintptr_t>(Addr + Offsets::Player::LocalPlayer));
        }

        RbxInstance GetModelInstance() const {
            return RbxInstance(memory->read<uintptr_t>(Addr + Offsets::Player::ModelInstance));
        }

        std::uintptr_t GetPart() const {
            return memory->read<std::uintptr_t>(Addr + Offsets::BasePart::Primitive);
        }

        void SetSize(const rbx::vector3_t& size) {
            const std::uintptr_t part = this->GetPart();
            if (!part) return;
            memory->write<rbx::vector3_t>(part + Offsets::Primitive::Size, size);
        }

        void SetAnimationId(const std::string& animationId) {
            if (Addr == 0) return;
            WriteString(Addr + Offsets::Misc::AnimationId, animationId);
        }


        float CalcDistance(const Vec3& targetPos) {
            Vec3 currentPos = GetPos();


            float dx = currentPos.X - targetPos.X;
            float dy = currentPos.Y - targetPos.Y;
            float dz = currentPos.Z - targetPos.Z;

            return sqrtf(dx * dx + dy * dy + dz * dz);
        }
    };


    class RenderEngine : public RbxInstance {
    public:
        RenderEngine(uintptr_t addr) : RbxInstance(addr) {}

        Mat4 GetViewMat() {
            return memory->read<Mat4>(Addr + Offsets::VisualEngine::ViewMatrix);
        }

        Vec2 GetDimensions() {
            return memory->read<Vec2>(Addr + Offsets::VisualEngine::Dimensions);
        }

        Vec2 WorldToViewport(const Vec3& worldPos) {
            Vec4 quat;

            Vec2 screenDims{ static_cast<float>(GetSystemMetrics(SM_CXSCREEN)),
                            static_cast<float>(GetSystemMetrics(SM_CYSCREEN)) };

            Mat4 viewMat = GetViewMat();

            quat.X = (worldPos.X * viewMat.data[0]) + (worldPos.Y * viewMat.data[1]) + (worldPos.Z * viewMat.data[2]) + viewMat.data[3];
            quat.Y = (worldPos.X * viewMat.data[4]) + (worldPos.Y * viewMat.data[5]) + (worldPos.Z * viewMat.data[6]) + viewMat.data[7];

            quat.Z = (worldPos.X * viewMat.data[8]) + (worldPos.Y * viewMat.data[9]) + (worldPos.Z * viewMat.data[10]) + viewMat.data[11];
            quat.W = (worldPos.X * viewMat.data[12]) + (worldPos.Y * viewMat.data[13]) + (worldPos.Z * viewMat.data[14]) + viewMat.data[15];

            Vec2 screenPos;

            if (quat.W < 0.1f) {

                return screenPos;
            }


            Vec3 ndc;
            ndc.X = quat.X / quat.W;
            ndc.Y = quat.Y / quat.W;
            ndc.Z = quat.Z / quat.W;

            screenPos.X = (screenDims.X / 2.0f * ndc.X) + (screenDims.X / 2.0f);
            screenPos.Y = -(screenDims.Y / 2.0f * ndc.Y) + (screenDims.Y / 2.0f);


            return screenPos;
        }
    };

    inline void ModifyWalkSpeed(RbxInstance humanoid, float newSpeed) {
        memory->write(humanoid.Addr + Offsets::Humanoid::Walkspeed, newSpeed);
        memory->write(humanoid.Addr + Offsets::Humanoid::WalkspeedCheck, newSpeed);

    }

    inline void ModifyJumpPower(RbxInstance humanoid, float newPower) {
        memory->write(humanoid.Addr + Offsets::Humanoid::JumpPower, newPower);
        memory->write(humanoid.Addr + 0x1AC, newPower);
    }
}