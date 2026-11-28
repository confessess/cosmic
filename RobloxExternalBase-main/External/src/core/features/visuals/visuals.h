#pragma once
#include "../../../../src/sdk/w2s.h"
#include "../../../../src/sdk/window.h"
#include "../../../../src/core/cache/cache.h"
#include "../../../../src/core/variables/variables.h"
#include "../../../../ext/imgui/imgui.h"
#include <string>
#include <string_view>
#include <algorithm>
#include <cmath>
#include <deque>
#include <cstdint>
#include <unordered_map>

namespace Visuals {
    // false = raw: pure lead, no easing, nothing added on top. true = eased.
    inline constexpr bool kSmooth = false;

    // forward projection applied to esp output, in milliseconds, to cover the
    // gap between when data is read and when the frame is actually shown.
    // converted to frames against the monitor refresh, so it behaves the same
    // on any display.
    inline float espLeadMs = 4.5f;

    inline std::unordered_map<uintptr_t, ImVec2> g_vel;
    inline constexpr size_t kVelWindow = 3;
    inline constexpr float  kVelAlphaUp = 0.80f;
    inline constexpr float  kVelAlphaDown = 0.95f;
    inline constexpr float  kVelDead = 0.15f;
    inline constexpr float  kVelDeadRaw = 0.05f;
    inline constexpr float  kVelMax = 90.0f;
    inline constexpr float  kOffsetMax = 120.0f;
    inline constexpr float  kOffsetDead = 0.5f;
    inline constexpr int    kSmoothLag = 1;

    inline int RefreshHz()
    {
        static const int hz = []
            {
                DEVMODEW dm{};
                dm.dmSize = sizeof(dm);
                if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
                    return int(dm.dmDisplayFrequency);
                return 60;
            }();
        return hz;
    }

    struct BoxSample
    {
        ImVec2 topLeft{};
        ImVec2 bottomRight{};
        ImVec2 head{};
        float  health = 0.0f;
        bool   valid = false;
    };

    inline std::unordered_map<uintptr_t, std::deque<BoxSample>> g_rings;
    inline std::unordered_map<uintptr_t, uint64_t> g_seen;
    inline uint64_t g_frame = 0;

    // thanks to (@whowould) on github
    inline auto is_r6_body(std::string_view name) -> bool
    {
        return name == "Head" || name == "Torso"
            || name == "Left Arm" || name == "Right Arm"
            || name == "Left Leg" || name == "Right Leg";
    }
    // thanks to (@whowould) on github
    inline auto is_r15_body(std::string_view name) -> bool
    {
        return name == "Head" || name == "UpperTorso" || name == "LowerTorso"
            || name == "LeftUpperArm" || name == "LeftLowerArm" || name == "LeftHand"
            || name == "RightUpperArm" || name == "RightLowerArm" || name == "RightHand"
            || name == "LeftUpperLeg" || name == "LeftLowerLeg" || name == "LeftFoot"
            || name == "RightUpperLeg" || name == "RightLowerLeg" || name == "RightFoot";
    }

    inline void DrawOutlinedText(ImDrawList* drawList, const ImVec2& pos, const std::string& text, ImU32 textColor) {
        drawList->AddText(ImVec2(pos.x - 1, pos.y), IM_COL32(0, 0, 0, 255), text.c_str());
        drawList->AddText(ImVec2(pos.x + 1, pos.y), IM_COL32(0, 0, 0, 255), text.c_str());
        drawList->AddText(ImVec2(pos.x, pos.y - 1), IM_COL32(0, 0, 0, 255), text.c_str());
        drawList->AddText(ImVec2(pos.x, pos.y + 1), IM_COL32(0, 0, 0, 255), text.c_str());
        drawList->AddText(pos, textColor, text.c_str());
    }

    inline void DrawLine(ImDrawList* drawList, const ImVec2& start, const ImVec2& end, ImU32 color, float thickness, bool outline) {
        if (outline) {
            drawList->AddLine(start, end, IM_COL32(0, 0, 0, 255), thickness + 2.0f);
        }
        drawList->AddLine(start, end, color, thickness);
    }

    inline void DrawSkeletonBone(ImDrawList* drawList, const RBX::Vec3& pos1, const RBX::Vec3& pos2,
        const RBX::Mat4& viewMatrix, const RBX::Vec2& dimensions,
        ImU32 color, float thickness, bool outline) {
        RBX::Vec2 screenPos1{}, screenPos2{};
        bool visible1 = W2S::WorldToScreen(pos1, viewMatrix, dimensions, screenPos1);
        bool visible2 = W2S::WorldToScreen(pos2, viewMatrix, dimensions, screenPos2);

        if (visible1 && visible2) {
            ImVec2 start(screenPos1.X, screenPos1.Y);
            ImVec2 end(screenPos2.X, screenPos2.Y);
            DrawLine(drawList, start, end, color, thickness, outline);
        }
    }

    inline void DrawSkeletonConnection(ImDrawList* drawList, RBX::RbxInstance character,
        std::string_view fromName, std::string_view toName, bool isR6,
        const RBX::Mat4& viewMatrix, const RBX::Vec2& dimensions,
        ImU32 color, float thickness, bool outline) {
        const auto isBodyPart = [isR6](std::string_view name) {
            return isR6 ? is_r6_body(name) : is_r15_body(name);
            };

        if (!isBodyPart(fromName) || !isBodyPart(toName)) return;

        auto from = character.FindChild(std::string(fromName));
        auto to = character.FindChild(std::string(toName));
        if (from.Addr == 0 || to.Addr == 0) return;

        const auto fromPos = from.GetPos();
        const auto toPos = to.GetPos();
        if (!std::isfinite(fromPos.X) || !std::isfinite(fromPos.Y) || !std::isfinite(fromPos.Z)
            || !std::isfinite(toPos.X) || !std::isfinite(toPos.Y) || !std::isfinite(toPos.Z)) return;

        DrawSkeletonBone(drawList, fromPos, toPos, viewMatrix, dimensions, color, thickness, outline);
    }

    inline void RenderSkeleton(ImDrawList* drawList, RBX::RbxInstance character,
        const RBX::Mat4& viewMatrix, const RBX::Vec2& dimensions, bool isR6) {
        const ImU32 boneColor = IM_COL32(255, 255, 255, 255);
        const float thickness = variables::ESP::skeletonThickness;
        const bool outline = variables::ESP::skeletonOutline;

        if (isR6) {
            DrawSkeletonConnection(drawList, character, "Head", "Torso", true, viewMatrix, dimensions, boneColor, thickness, outline);
            DrawSkeletonConnection(drawList, character, "Torso", "Left Arm", true, viewMatrix, dimensions, boneColor, thickness, outline);
            DrawSkeletonConnection(drawList, character, "Torso", "Right Arm", true, viewMatrix, dimensions, boneColor, thickness, outline);
            DrawSkeletonConnection(drawList, character, "Torso", "Left Leg", true, viewMatrix, dimensions, boneColor, thickness, outline);
            DrawSkeletonConnection(drawList, character, "Torso", "Right Leg", true, viewMatrix, dimensions, boneColor, thickness, outline);
            return;
        }

        DrawSkeletonConnection(drawList, character, "Head", "UpperTorso", false, viewMatrix, dimensions, boneColor, thickness, outline);
        DrawSkeletonConnection(drawList, character, "UpperTorso", "LowerTorso", false, viewMatrix, dimensions, boneColor, thickness, outline);

        DrawSkeletonConnection(drawList, character, "UpperTorso", "LeftUpperArm", false, viewMatrix, dimensions, boneColor, thickness, outline);
        DrawSkeletonConnection(drawList, character, "LeftUpperArm", "LeftLowerArm", false, viewMatrix, dimensions, boneColor, thickness, outline);
        DrawSkeletonConnection(drawList, character, "LeftLowerArm", "LeftHand", false, viewMatrix, dimensions, boneColor, thickness, outline);

        DrawSkeletonConnection(drawList, character, "UpperTorso", "RightUpperArm", false, viewMatrix, dimensions, boneColor, thickness, outline);
        DrawSkeletonConnection(drawList, character, "RightUpperArm", "RightLowerArm", false, viewMatrix, dimensions, boneColor, thickness, outline);
        DrawSkeletonConnection(drawList, character, "RightLowerArm", "RightHand", false, viewMatrix, dimensions, boneColor, thickness, outline);

        const auto legAnchor = character.FindChild("LowerTorso").Addr != 0 ? "LowerTorso" : "UpperTorso";
        DrawSkeletonConnection(drawList, character, legAnchor, "LeftUpperLeg", false, viewMatrix, dimensions, boneColor, thickness, outline);
        DrawSkeletonConnection(drawList, character, "LeftUpperLeg", "LeftLowerLeg", false, viewMatrix, dimensions, boneColor, thickness, outline);
        DrawSkeletonConnection(drawList, character, "LeftLowerLeg", "LeftFoot", false, viewMatrix, dimensions, boneColor, thickness, outline);

        DrawSkeletonConnection(drawList, character, legAnchor, "RightUpperLeg", false, viewMatrix, dimensions, boneColor, thickness, outline);
        DrawSkeletonConnection(drawList, character, "RightUpperLeg", "RightLowerLeg", false, viewMatrix, dimensions, boneColor, thickness, outline);
        DrawSkeletonConnection(drawList, character, "RightLowerLeg", "RightFoot", false, viewMatrix, dimensions, boneColor, thickness, outline);
    }

    inline bool GetViewportSize(RBX::Vec2& dimensions) {
        HWND game = WindowUtil::FindForProcess(memory->get_process_id());
        if (game) {
            RECT cr{};
            if (GetClientRect(game, &cr)) {
                const float w = static_cast<float>(cr.right - cr.left);
                const float h = static_cast<float>(cr.bottom - cr.top);
                if (w > 2.0f && h > 2.0f) {
                    dimensions = { w, h };
                    return true;
                }
            }
        }

        dimensions = Globals::renderEngine.GetDimensions();
        if (dimensions.X > 2.0f && dimensions.Y > 2.0f) return true;

        const auto display = ImGui::GetIO().DisplaySize;
        dimensions = { display.x, display.y };
        return dimensions.X > 2.0f && dimensions.Y > 2.0f;
    }

    inline void RenderESP(ImDrawList* drawList, const RBX::Mat4& viewMatrix)
    {
        if (!variables::ESP::enabled) return;

        RBX::Vec2 dimensions{};
        if (!GetViewportSize(dimensions)) return;

        ++g_frame;

        if (g_frame % 240 == 0) {
            for (auto it = g_seen.begin(); it != g_seen.end();) {
                if (g_frame - it->second > 240) {
                    g_rings.erase(it->first);
                    g_vel.erase(it->first);
                    it = g_seen.erase(it);
                }
                else ++it;
            }
        }

        const RBX::RbxInstance localCharacter = Globals::localPlayer.GetModelRef();
        const ImVec2 screenSize = ImGui::GetIO().DisplaySize;

        const float frameMs = 1000.0f / float(RefreshHz());

        // fractional, so the slider is continuous instead of snapping to whole
        // frames. the ring only needs whole frames of history.
        const float leadFrames = std::clamp(espLeadMs / frameMs, 0.0f, 16.0f);
        const float effLead = leadFrames + (kSmooth ? static_cast<float>(kSmoothLag) : 0.0f);
        const size_t keep = size_t(std::ceil(effLead)) + kVelWindow + 2;

        for (auto& plr : PlayerCache::players) {
            if (!plr.isValid) continue;
            if (localCharacter.Addr != 0 && plr.characterAddr == localCharacter.Addr) continue;

            auto character = RBX::RbxInstance(plr.characterAddr);
            auto head = character.FindChild("Head");
            auto torso = character.FindChild("Torso");
            bool isR6 = (torso.Addr != 0);

            RBX::RbxInstance hrp = character.FindChild("HumanoidRootPart");

            RBX::Vec3 hrpPos = plr.position;
            if (hrp.Addr != 0) {
                const auto liveRootPos = hrp.GetPos();
                if (std::isfinite(liveRootPos.X) && std::isfinite(liveRootPos.Y) && std::isfinite(liveRootPos.Z))
                    hrpPos = liveRootPos;
            }

            RBX::Vec3 headPos = { hrpPos.X, hrpPos.Y + 2.5f, hrpPos.Z };
            if (head.Addr != 0) {
                const auto liveHeadPos = head.GetPos();
                if (std::isfinite(liveHeadPos.X) && std::isfinite(liveHeadPos.Y) && std::isfinite(liveHeadPos.Z))
                    headPos = liveHeadPos;
            }

            RBX::Vec2 headScreen{}, hrpScreen{};
            bool headVisible = W2S::WorldToScreen(headPos, viewMatrix, dimensions, headScreen);
            bool hrpVisible = W2S::WorldToScreen(hrpPos, viewMatrix, dimensions, hrpScreen);

            if (!headVisible || !hrpVisible) continue;

            if (variables::ESP::skeleton) {
                RenderSkeleton(drawList, character, viewMatrix, dimensions, isR6);
            }

            const float headYOffset = 0.5f;
            const float feetYOffset = isR6 ? 3.0f : 2.5f;

            RBX::Vec3 topPos = { headPos.X, headPos.Y + headYOffset, headPos.Z };
            RBX::Vec3 bottomPos = { hrpPos.X, hrpPos.Y - feetYOffset, hrpPos.Z };

            RBX::Vec2 topScreen{}, bottomScreen{};
            bool topVisible = W2S::WorldToScreen(topPos, viewMatrix, dimensions, topScreen);
            bool bottomVisible = W2S::WorldToScreen(bottomPos, viewMatrix, dimensions, bottomScreen);

            if (!topVisible || !bottomVisible) continue;

            float height = bottomScreen.Y - topScreen.Y;
            if (!std::isfinite(height) || height <= 1.0f) continue;

            float width = height * 0.55f;
            if (width > height) width = height;

            float minX = topScreen.X - width / 2.0f;
            float minY = topScreen.Y;
            float maxX = topScreen.X + width / 2.0f;
            float maxY = bottomScreen.Y;

            if (minX < -500 || minY < -500 || maxX > screenSize.x + 500 || maxY > screenSize.y + 500) continue;

            float hp = 0.0f;
            if (plr.maxHealth > 0) {
                hp = static_cast<float>(plr.health) / static_cast<float>(plr.maxHealth);
                hp = std::clamp(hp, 0.0f, 1.0f);
            }

            BoxSample fresh{};
            fresh.topLeft = ImVec2(minX, minY);
            fresh.bottomRight = ImVec2(maxX, maxY);
            fresh.head = ImVec2(headScreen.X, headScreen.Y);
            fresh.health = hp;
            fresh.valid = true;

            auto& ring = g_rings[plr.characterAddr];
            ring.push_back(fresh);
            while (ring.size() > keep) ring.pop_front();
            g_seen[plr.characterAddr] = g_frame;

            // project the newest sample forward along its own motion, using a
            // short averaged and eased delta instead of the last one alone
            const size_t n = ring.size();
            const BoxSample& newest = ring.back();
            BoxSample box = newest;

            ImVec2 rawVel(0.0f, 0.0f);
            if (n > 1) {
                const size_t back = (n - 1 < kVelWindow) ? n - 1 : kVelWindow;
                const BoxSample& older = ring[n - 1 - back];
                const float inv = 1.0f / static_cast<float>(back);
                rawVel.x = (newest.topLeft.x - older.topLeft.x) * inv;
                rawVel.y = (newest.topLeft.y - older.topLeft.y) * inv;
            }

            // snap on first sighting and on any direction change, so a strafe
            // reversal or a camera turn does not ease through zero
            ImVec2& vel = g_vel[plr.characterAddr];
            const float dot = vel.x * rawVel.x + vel.y * rawVel.y;
            const float rawSpeed = std::sqrt(rawVel.x * rawVel.x + rawVel.y * rawVel.y);
            float speed = std::sqrt(vel.x * vel.x + vel.y * vel.y);

            if (!kSmooth) {
                vel = rawVel;
            }
            else if (n <= 2 || !std::isfinite(vel.x) || !std::isfinite(vel.y) || dot <= 0.0f) {
                vel = rawVel;
            }
            else {
                // slowing down is eased harder than speeding up, so the box
                // does not hang out ahead of a player who has already stopped
                const float a = (rawSpeed < speed) ? kVelAlphaDown : kVelAlphaUp;
                vel.x += (rawVel.x - vel.x) * a;
                vel.y += (rawVel.y - vel.y) * a;
            }

            speed = std::sqrt(vel.x * vel.x + vel.y * vel.y);
            if (!std::isfinite(speed)) {
                vel = ImVec2(0.0f, 0.0f);
            }
            else if (speed > kVelMax) {
                const float s = kVelMax / speed;
                vel.x *= s;
                vel.y *= s;
            }
            else if (speed < (kSmooth ? kVelDead : kVelDeadRaw)) {
                vel.x = 0.0f;
                vel.y = 0.0f;
            }

            if (effLead > 0.0f) {
                float offX = vel.x * effLead;
                float offY = vel.y * effLead;

                const float offLen = std::sqrt(offX * offX + offY * offY);
                if (kSmooth && offLen < kOffsetDead) {
                    offX = 0.0f;
                    offY = 0.0f;
                }
                else if (offLen > kOffsetMax) {
                    const float s = kOffsetMax / offLen;
                    offX *= s;
                    offY *= s;
                }

                // identical offset on both corners, so the box cannot breathe
                box.topLeft.x += offX;
                box.topLeft.y += offY;
                box.bottomRight.x += offX;
                box.bottomRight.y += offY;
                box.head.x += offX;
                box.head.y += offY;
            }

            if (!box.valid) continue;

            const float dMinX = box.topLeft.x;
            const float dMinY = box.topLeft.y;
            const float dMaxX = box.bottomRight.x;
            const float dMaxY = box.bottomRight.y;

            if (variables::ESP::boxes) {
                drawList->AddRect(
                    ImVec2(dMinX, dMinY),
                    ImVec2(dMaxX, dMaxY),
                    IM_COL32(0, 0, 0, 255),
                    0.0f, 0, 3.0f
                );

                drawList->AddRect(
                    ImVec2(dMinX, dMinY),
                    ImVec2(dMaxX, dMaxY),
                    IM_COL32(255, 255, 255, 255),
                    0.0f, 0, 1.0f
                );

                drawList->AddRect(
                    ImVec2(dMinX + 1, dMinY + 1),
                    ImVec2(dMaxX - 1, dMaxY - 1),
                    IM_COL32(0, 0, 0, 255),
                    0.0f, 0, 1.0f
                );
            }

            if (variables::ESP::healthBar && box.health > 0.0f) {
                const ImU32 healthColor = IM_COL32(
                    static_cast<int>(255 * (1.0f - box.health)),
                    static_cast<int>(255 * box.health),
                    0, 255);

                const float barHeight = (dMaxY - dMinY) * box.health;

                drawList->AddRectFilled(
                    ImVec2(dMinX - 9, dMinY),
                    ImVec2(dMinX - 2, dMaxY),
                    IM_COL32(0, 0, 0, 200)
                );

                drawList->AddRectFilled(
                    ImVec2(dMinX - 8, dMaxY - barHeight),
                    ImVec2(dMinX - 3, dMaxY),
                    healthColor
                );
            }

            if (variables::ESP::names) {
                ImVec2 textSize = ImGui::CalcTextSize(plr.name.c_str());
                float textX = (dMinX + dMaxX) / 2.0f - textSize.x / 2.0f;
                float textY = dMinY - textSize.y - 2;
                DrawOutlinedText(drawList, ImVec2(textX, textY), plr.name, IM_COL32(255, 255, 255, 255));
            }

            if (variables::ESP::distance) {
                std::string distText = std::to_string(static_cast<int>(plr.distance)) + "m";
                ImVec2 textSize = ImGui::CalcTextSize(distText.c_str());
                float textX = (dMinX + dMaxX) / 2.0f - textSize.x / 2.0f;
                float textY = dMaxY + 2;
                DrawOutlinedText(drawList, ImVec2(textX, textY), distText, IM_COL32(255, 255, 255, 255));
            }

            if (variables::ESP::snaplines) {
                ImU32 color = IM_COL32(255, 255, 255, 255);
                ImVec2 origin_pos, destination_pos;

                switch (variables::ESP::snaplinesOrigin) {
                case 0: {
                    POINT cursorPos;
                    if (GetCursorPos(&cursorPos)) {
                        HWND hwnd = GetForegroundWindow();
                        if (ScreenToClient(hwnd, &cursorPos)) {
                            origin_pos = ImVec2((float)cursorPos.x, (float)cursorPos.y);
                        }
                        else {
                            origin_pos = ImVec2(screenSize.x * 0.5f, screenSize.y);
                        }
                    }
                    else {
                        origin_pos = ImVec2(screenSize.x * 0.5f, screenSize.y);
                    }
                    break;
                }
                case 1: origin_pos = ImVec2(screenSize.x * 0.5f, screenSize.y * 0.5f); break;
                case 2: origin_pos = ImVec2(screenSize.x * 0.5f, 0.f); break;
                case 3: origin_pos = ImVec2(screenSize.x * 0.5f, screenSize.y); break;
                case 4: {
                    auto localChar = RBX::RbxInstance(Globals::localPlayer.GetModelRef());
                    auto localHead = localChar.FindChild("Head");
                    if (localHead.Addr != 0) {
                        auto headPos2 = W2S::WorldToScreen(localHead.GetPos(), viewMatrix);
                        origin_pos = ImVec2(headPos2.X, headPos2.Y);
                    }
                    else {
                        origin_pos = ImVec2(screenSize.x * 0.5f, screenSize.y);
                    }
                    break;
                }
                case 5: {
                    auto localChar = RBX::RbxInstance(Globals::localPlayer.GetModelRef());
                    auto localHRP = localChar.FindChild("HumanoidRootPart");
                    if (localHRP.Addr != 0) {
                        auto hrpPos2 = W2S::WorldToScreen(localHRP.GetPos(), viewMatrix);
                        origin_pos = ImVec2(hrpPos2.X, hrpPos2.Y);
                    }
                    else {
                        origin_pos = ImVec2(screenSize.x * 0.5f, screenSize.y);
                    }
                    break;
                }
                default: origin_pos = ImVec2(screenSize.x * 0.5f, screenSize.y); break;
                }

                switch (variables::ESP::snaplinesDestination) {
                case 0: {
                    destination_pos = box.head;
                    break;
                }
                case 1: {
                    destination_pos = ImVec2((dMinX + dMaxX) * 0.5f, dMaxY);
                    break;
                }
                case 2: {
                    ImVec2 best = ImVec2((dMinX + dMaxX) * 0.5f, (dMinY + dMaxY) * 0.5f);
                    float closest = FLT_MAX;

                    auto delta = ImVec2(origin_pos.x - box.head.x, origin_pos.y - box.head.y);
                    float distance = delta.x * delta.x + delta.y * delta.y;
                    if (distance < closest) {
                        closest = distance;
                        best = box.head;
                    }

                    ImVec2 bodyPoint = ImVec2((dMinX + dMaxX) * 0.5f, dMaxY);
                    delta = ImVec2(origin_pos.x - bodyPoint.x, origin_pos.y - bodyPoint.y);
                    distance = delta.x * delta.x + delta.y * delta.y;
                    if (distance < closest) {
                        closest = distance;
                        best = bodyPoint;
                    }

                    destination_pos = best;
                    break;
                }
                default: destination_pos = box.head; break;
                }

                switch (variables::ESP::snaplinesStyle) {
                case 0: {
                    DrawLine(drawList, origin_pos, destination_pos, color, variables::ESP::snaplinesThickness, variables::ESP::snaplinesOutline);
                    break;
                }
                case 1: {
                    auto drop = 180.f;
                    auto segments = 24;
                    ImVec2 prev = origin_pos;
                    auto control = ImVec2(
                        (origin_pos.x + destination_pos.x) * 0.5f,
                        (origin_pos.y + destination_pos.y) * 0.5f + drop
                    );
                    for (auto i = 1; i <= segments; ++i) {
                        auto t = (float)(i) / segments;
                        auto it = 1.0f - t;
                        ImVec2 point;
                        point.x = it * it * origin_pos.x + 2 * it * t * control.x + t * t * destination_pos.x;
                        point.y = it * it * origin_pos.y + 2 * it * t * control.y + t * t * destination_pos.y;
                        DrawLine(drawList, prev, point, color, variables::ESP::snaplinesThickness, variables::ESP::snaplinesOutline);
                        prev = point;
                    }
                    break;
                }
                case 2: {
                    auto delta = ImVec2(destination_pos.x - origin_pos.x, destination_pos.y - origin_pos.y);
                    auto length = std::sqrt(delta.x * delta.x + delta.y * delta.y);
                    if (length < 1.0f) break;
                    auto dir = ImVec2(delta.x / length, delta.y / length);
                    auto dash_len = length / (10 * 2.f);
                    for (auto i = 0; i < 10; ++i) {
                        auto start = i * 2.f * dash_len;
                        auto end = start + dash_len;
                        auto s = ImVec2(origin_pos.x + dir.x * start, origin_pos.y + dir.y * start);
                        auto e = ImVec2(origin_pos.x + dir.x * end, origin_pos.y + dir.y * end);
                        DrawLine(drawList, s, e, color, variables::ESP::snaplinesThickness, variables::ESP::snaplinesOutline);
                    }
                    break;
                }
                }
            }
        }
    }
}