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
#include <vector>
#include <cstdint>
#include <unordered_map>

namespace Visuals {
    // no gui for this. one number, raise if it still trails, lower if it runs
    // ahead of people and snaps back
    inline constexpr float espLeadMs = 30.0f;

    inline constexpr float kMaxLeadStuds = 12.0f;
    inline constexpr float kWorldVelDead = 0.02f;
    inline constexpr float kWorldVelMax = 4.0f;
    inline constexpr float kWorldAlphaUp = 0.35f;
    inline constexpr float kWorldAlphaDown = 0.50f;

    struct RootSample
    {
        RBX::Vec3 pos{};
        uint64_t frame = 0;
    };

    inline std::unordered_map<uintptr_t, RootSample> g_lastRoot;
    inline std::unordered_map<uintptr_t, RBX::Vec3> g_worldVel;
    inline std::unordered_map<uintptr_t, uint64_t> g_seen;
    inline uint64_t g_frame = 0;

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

    inline void DrawCorners(ImDrawList* drawList, const ImVec2& a, const ImVec2& b,
        ImU32 color, float thickness, bool outline)
    {
        const float w = b.x - a.x;
        const float h = b.y - a.y;
        if (w <= 1.0f || h <= 1.0f) return;

        const float len = (std::min)(w, h) * 0.28f;

        const ImVec2 seg[8][2] = {
            { ImVec2(a.x, a.y),       ImVec2(a.x + len, a.y) },
            { ImVec2(a.x, a.y),       ImVec2(a.x, a.y + len) },
            { ImVec2(b.x - len, a.y), ImVec2(b.x, a.y) },
            { ImVec2(b.x, a.y),       ImVec2(b.x, a.y + len) },
            { ImVec2(a.x, b.y - len), ImVec2(a.x, b.y) },
            { ImVec2(a.x, b.y),       ImVec2(a.x + len, b.y) },
            { ImVec2(b.x - len, b.y), ImVec2(b.x, b.y) },
            { ImVec2(b.x, b.y - len), ImVec2(b.x, b.y) }
        };

        for (auto& s : seg) DrawLine(drawList, s[0], s[1], color, thickness, outline);
    }

    inline void DrawFovCircle(ImDrawList* drawList, const ImVec2& centre, float radius)
    {
        if (radius <= 0.0f) return;
        drawList->AddCircle(centre, radius, IM_COL32(0, 0, 0, 200), 0, 3.0f);
        drawList->AddCircle(centre, radius, IM_COL32(255, 255, 255, 190), 0, 1.5f);
    }

    // part silhouettes only. corners come from each part's own cframe so the fill
    // follows the part rather than its world axis box, and no edge is stroked so
    // it reads as a body overlay instead of a stack of rectangles
    inline void DrawChams(ImDrawList* drawList, RBX::RbxInstance character, bool isR6,
        const RBX::Mat4& viewMatrix, const RBX::Vec2& dimensions,
        ImU32 fill, ImU32 edge, const RBX::Vec3& worldOffset = RBX::Vec3{})
    {
        (void)edge;

        static const char* r6parts[] = {
            "Head", "Torso", "Left Arm", "Right Arm", "Left Leg", "Right Leg"
        };
        static const char* r15parts[] = {
            "Head", "UpperTorso", "LowerTorso", "LeftUpperArm", "LeftLowerArm", "LeftHand",
            "RightUpperArm", "RightLowerArm", "RightHand", "LeftUpperLeg", "LeftLowerLeg",
            "LeftFoot", "RightUpperLeg", "RightLowerLeg", "RightFoot"
        };

        const char** list = isR6 ? r6parts : r15parts;
        const int count = isR6 ? 6 : 15;

        for (int i = 0; i < count; ++i) {
            auto part = character.FindChild(list[i]);
            if (part.Addr == 0) continue;

            const auto prim = part.GetPrimitivePtr();
            if (prim == 0) continue;

            const RBX::CFrame cf = part.GetCFrame();
            const RBX::Vec3 pos = cf.GetPosition();
            const RBX::Vec3 right = cf.GetRightVector();
            const RBX::Vec3 up = cf.GetUpVector();
            const RBX::Vec3 look = cf.GetLookVector();
            const RBX::Vec3 size = memory->read<RBX::Vec3>(prim + Offsets::Primitive::Size);

            if (!std::isfinite(pos.X) || !std::isfinite(pos.Y) || !std::isfinite(pos.Z)) continue;
            if (!std::isfinite(size.X) || !std::isfinite(size.Y) || !std::isfinite(size.Z)) continue;

            const float hx = (std::max)(size.X, 0.1f) * 0.5f;
            const float hy = (std::max)(size.Y, 0.1f) * 0.5f;
            const float hz = (std::max)(size.Z, 0.1f) * 0.5f;

            std::vector<rbx::vector2_t> pts;
            pts.reserve(8);

            bool ok = true;
            for (int c = 0; c < 8; ++c) {
                const float sx = (c & 1) ? hx : -hx;
                const float sy = (c & 2) ? hy : -hy;
                const float sz = (c & 4) ? hz : -hz;

                const RBX::Vec3 corner = {
                    pos.X + right.X * sx + up.X * sy + look.X * sz + worldOffset.X,
                    pos.Y + right.Y * sx + up.Y * sy + look.Y * sz + worldOffset.Y,
                    pos.Z + right.Z * sx + up.Z * sy + look.Z * sz + worldOffset.Z
                };

                RBX::Vec2 screen{};
                if (!W2S::WorldToScreen(corner, viewMatrix, dimensions, screen)) { ok = false; break; }

                pts.push_back({ screen.X, screen.Y });
            }

            if (!ok || pts.size() < 3) continue;

            const auto hull = rbx::convex_hull(pts);
            if (hull.size() < 3) continue;

            std::vector<ImVec2> poly;
            poly.reserve(hull.size());
            for (const auto& p : hull) poly.push_back(ImVec2(p.x, p.y));

            drawList->AddConvexPolyFilled(poly.data(), static_cast<int>(poly.size()), fill);
        }
    }

    inline void DrawSkeletonBone(ImDrawList* drawList, const RBX::Vec3& pos1, const RBX::Vec3& pos2,
        const RBX::Mat4& viewMatrix, const RBX::Vec2& dimensions,
        ImU32 color, float thickness, bool outline, const RBX::Vec3& worldOffset = RBX::Vec3{}) {
        const RBX::Vec3 a = { pos1.X + worldOffset.X, pos1.Y + worldOffset.Y, pos1.Z + worldOffset.Z };
        const RBX::Vec3 b = { pos2.X + worldOffset.X, pos2.Y + worldOffset.Y, pos2.Z + worldOffset.Z };

        RBX::Vec2 screenPos1{}, screenPos2{};
        bool visible1 = W2S::WorldToScreen(a, viewMatrix, dimensions, screenPos1);
        bool visible2 = W2S::WorldToScreen(b, viewMatrix, dimensions, screenPos2);

        if (visible1 && visible2) {
            ImVec2 start(screenPos1.X, screenPos1.Y);
            ImVec2 end(screenPos2.X, screenPos2.Y);
            DrawLine(drawList, start, end, color, thickness, outline);
        }
    }

    inline void DrawSkeletonConnection(ImDrawList* drawList, RBX::RbxInstance character,
        std::string_view fromName, std::string_view toName, bool isR6,
        const RBX::Mat4& viewMatrix, const RBX::Vec2& dimensions,
        ImU32 color, float thickness, bool outline, const RBX::Vec3& worldOffset = RBX::Vec3{}) {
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

        DrawSkeletonBone(drawList, fromPos, toPos, viewMatrix, dimensions, color, thickness, outline, worldOffset);
    }

    inline void RenderSkeleton(ImDrawList* drawList, RBX::RbxInstance character,
        const RBX::Mat4& viewMatrix, const RBX::Vec2& dimensions, bool isR6,
        const RBX::Vec3& worldOffset = RBX::Vec3{}) {
        const ImU32 boneColor = IM_COL32(255, 255, 255, 255);
        const float thickness = variables::ESP::skeletonThickness;
        const bool outline = variables::ESP::skeletonOutline;

        if (isR6) {
            DrawSkeletonConnection(drawList, character, "Head", "Torso", true, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
            DrawSkeletonConnection(drawList, character, "Torso", "Left Arm", true, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
            DrawSkeletonConnection(drawList, character, "Torso", "Right Arm", true, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
            DrawSkeletonConnection(drawList, character, "Torso", "Left Leg", true, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
            DrawSkeletonConnection(drawList, character, "Torso", "Right Leg", true, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
            return;
        }

        DrawSkeletonConnection(drawList, character, "Head", "UpperTorso", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
        DrawSkeletonConnection(drawList, character, "UpperTorso", "LowerTorso", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);

        DrawSkeletonConnection(drawList, character, "UpperTorso", "LeftUpperArm", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
        DrawSkeletonConnection(drawList, character, "LeftUpperArm", "LeftLowerArm", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
        DrawSkeletonConnection(drawList, character, "LeftLowerArm", "LeftHand", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);

        DrawSkeletonConnection(drawList, character, "UpperTorso", "RightUpperArm", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
        DrawSkeletonConnection(drawList, character, "RightUpperArm", "RightLowerArm", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
        DrawSkeletonConnection(drawList, character, "RightLowerArm", "RightHand", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);

        const auto legAnchor = character.FindChild("LowerTorso").Addr != 0 ? "LowerTorso" : "UpperTorso";
        DrawSkeletonConnection(drawList, character, legAnchor, "LeftUpperLeg", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
        DrawSkeletonConnection(drawList, character, "LeftUpperLeg", "LeftLowerLeg", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
        DrawSkeletonConnection(drawList, character, "LeftLowerLeg", "LeftFoot", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);

        DrawSkeletonConnection(drawList, character, legAnchor, "RightUpperLeg", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
        DrawSkeletonConnection(drawList, character, "RightUpperLeg", "RightLowerLeg", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
        DrawSkeletonConnection(drawList, character, "RightLowerLeg", "RightFoot", false, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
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
        if (variables::Aimbot::showFOV) {
            POINT cp{};
            GetCursorPos(&cp);
            HWND fg = GetForegroundWindow();
            if (fg) ScreenToClient(fg, &cp);
            const float fovR = (std::max)(variables::Aimbot::fovRadius, 1.0f);
            DrawFovCircle(drawList, ImVec2(static_cast<float>(cp.x), static_cast<float>(cp.y)), fovR);
        }

        if (!variables::ESP::enabled) return;

        RBX::Vec2 dimensions{};
        if (!GetViewportSize(dimensions)) return;

        ++g_frame;

        if (g_frame % 240 == 0) {
            for (auto it = g_seen.begin(); it != g_seen.end();) {
                if (g_frame - it->second > 240) {
                    g_lastRoot.erase(it->first);
                    g_worldVel.erase(it->first);
                    it = g_seen.erase(it);
                }
                else ++it;
            }
        }

        const RBX::RbxInstance localCharacter = Globals::localPlayer.GetModelRef();
        const ImVec2 screenSize = ImGui::GetIO().DisplaySize;

        for (auto& plr : PlayerCache::players) {
            if (!plr.isValid) continue;
            if (localCharacter.Addr != 0 && plr.characterAddr == localCharacter.Addr) continue;

            RootSample& prev = g_lastRoot[plr.characterAddr];
            const RBX::Vec3 cur = plr.position;

            RBX::Vec3 rawVel{};
            const bool consecutive = (prev.frame != 0 && prev.frame + 1 == g_frame);
            if (consecutive) {
                rawVel = { cur.X - prev.pos.X, cur.Y - prev.pos.Y, cur.Z - prev.pos.Z };
            }

            prev.pos = cur;
            prev.frame = g_frame;

            RBX::Vec3& wv = g_worldVel[plr.characterAddr];

            const float rawLen = std::sqrt(rawVel.X * rawVel.X + rawVel.Y * rawVel.Y + rawVel.Z * rawVel.Z);
            const float curLen = std::sqrt(wv.X * wv.X + wv.Y * wv.Y + wv.Z * wv.Z);

            if (!consecutive || rawLen < kWorldVelDead) {
                wv = { 0.0f, 0.0f, 0.0f };
            }
            else if (!std::isfinite(wv.X) || !std::isfinite(wv.Y) || !std::isfinite(wv.Z)
                || curLen < kWorldVelDead) {
                wv = rawVel;
            }
            else {
                const float a = (rawLen < curLen) ? kWorldAlphaDown : kWorldAlphaUp;
                wv.X += (rawVel.X - wv.X) * a;
                wv.Y += (rawVel.Y - wv.Y) * a;
                wv.Z += (rawVel.Z - wv.Z) * a;
            }

            const float len = std::sqrt(wv.X * wv.X + wv.Y * wv.Y + wv.Z * wv.Z);
            if (len > kWorldVelMax) {
                const float s = kWorldVelMax / len;
                wv.X *= s;
                wv.Y *= s;
                wv.Z *= s;
            }
        }

        const float leadSec = std::clamp(espLeadMs, 0.0f, 80.0f) * 0.001f;

        // velocity is stored per frame, the lead is in seconds
        const float leadFrames = leadSec * static_cast<float>(RefreshHz());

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

            RBX::Vec3 worldOffset{};
            if (leadSec > 0.0f) {
                const RBX::Vec3& wv = g_worldVel[plr.characterAddr];
                worldOffset = { wv.X * leadFrames, wv.Y * leadFrames, wv.Z * leadFrames };

                const float len = std::sqrt(worldOffset.X * worldOffset.X
                    + worldOffset.Y * worldOffset.Y + worldOffset.Z * worldOffset.Z);
                if (len > kMaxLeadStuds) {
                    const float s = kMaxLeadStuds / len;
                    worldOffset.X *= s;
                    worldOffset.Y *= s;
                    worldOffset.Z *= s;
                }
            }

            RBX::Vec2 headScreen{}, hrpScreen{};
            bool headVisible = W2S::WorldToScreen(headPos, viewMatrix, dimensions, headScreen);
            bool hrpVisible = W2S::WorldToScreen(hrpPos, viewMatrix, dimensions, hrpScreen);

            if (!headVisible || !hrpVisible) continue;

            const float headYOffset = 0.5f;
            const float feetYOffset = isR6 ? 3.0f : 2.5f;

            RBX::Vec3 topPos = {
                headPos.X + worldOffset.X,
                headPos.Y + headYOffset + worldOffset.Y,
                headPos.Z + worldOffset.Z
            };
            RBX::Vec3 bottomPos = {
                hrpPos.X + worldOffset.X,
                hrpPos.Y - feetYOffset + worldOffset.Y,
                hrpPos.Z + worldOffset.Z
            };
            RBX::Vec3 headDotPos = {
                headPos.X + worldOffset.X,
                headPos.Y + worldOffset.Y,
                headPos.Z + worldOffset.Z
            };

            RBX::Vec2 topScreen{}, bottomScreen{}, headDotScreen{};
            bool topVisible = W2S::WorldToScreen(topPos, viewMatrix, dimensions, topScreen);
            bool bottomVisible = W2S::WorldToScreen(bottomPos, viewMatrix, dimensions, bottomScreen);
            bool headDotVisible = W2S::WorldToScreen(headDotPos, viewMatrix, dimensions, headDotScreen);

            if (!topVisible || !bottomVisible) continue;

            float height = bottomScreen.Y - topScreen.Y;
            if (!std::isfinite(height) || height <= 1.0f) continue;

            float width = height * 0.55f;
            if (width > height) width = height;

            const float minX = topScreen.X - width / 2.0f;
            const float minY = topScreen.Y;
            const float maxX = topScreen.X + width / 2.0f;
            const float maxY = bottomScreen.Y;

            if (minX < -500 || minY < -500 || maxX > screenSize.x + 500 || maxY > screenSize.y + 500) continue;

            float hp = 0.0f;
            if (plr.maxHealth > 0) {
                hp = static_cast<float>(plr.health) / static_cast<float>(plr.maxHealth);
                hp = std::clamp(hp, 0.0f, 1.0f);
            }

            g_seen[plr.characterAddr] = g_frame;

            if (variables::ESP::skeleton) {
                RenderSkeleton(drawList, character, viewMatrix, dimensions, isR6, worldOffset);
            }

            if (variables::ESP::chams)
                DrawChams(drawList, character, isR6, viewMatrix, dimensions,
                    IM_COL32(130, 215, 255, 80), IM_COL32(130, 215, 255, 190),
                    worldOffset);

            const ImU32 boxCol = IM_COL32(255, 255, 255, 255);
            const float boxThick = 1.0f;
            const int boxStyle = variables::ESP::boxStyle;

            if (variables::ESP::boxes) {
                if (boxStyle == 0 || boxStyle == 2) {
                    drawList->AddRect(ImVec2(minX, minY), ImVec2(maxX, maxY),
                        IM_COL32(0, 0, 0, 255), 0.0f, 0, boxThick + 2.0f);
                    drawList->AddRect(ImVec2(minX, minY), ImVec2(maxX, maxY),
                        boxCol, 0.0f, 0, boxThick);
                }
                if (boxStyle == 1 || boxStyle == 2) {
                    DrawCorners(drawList, ImVec2(minX, minY), ImVec2(maxX, maxY),
                        boxCol, boxThick, true);
                }
            }

            const ImVec2 headPoint = headDotVisible
                ? ImVec2(headDotScreen.X, headDotScreen.Y)
                : ImVec2(headScreen.X, headScreen.Y);

            if (variables::ESP::headDot) {
                drawList->AddCircleFilled(headPoint, 3.0f, IM_COL32(0, 0, 0, 255), 12);
                drawList->AddCircleFilled(headPoint, 1.7f, IM_COL32(255, 255, 255, 255), 12);
            }

            if (variables::ESP::healthBar && hp > 0.0f) {
                const ImU32 healthColor = IM_COL32(
                    static_cast<int>(255 * (1.0f - hp)),
                    static_cast<int>(255 * hp),
                    0, 255);

                const float barHeight = (maxY - minY) * hp;

                drawList->AddRectFilled(
                    ImVec2(minX - 9, minY),
                    ImVec2(minX - 2, maxY),
                    IM_COL32(0, 0, 0, 200)
                );

                drawList->AddRectFilled(
                    ImVec2(minX - 8, maxY - barHeight),
                    ImVec2(minX - 3, maxY),
                    healthColor
                );
            }

            if (variables::ESP::names) {
                ImVec2 textSize = ImGui::CalcTextSize(plr.name.c_str());
                float textX = (minX + maxX) / 2.0f - textSize.x / 2.0f;
                float textY = minY - textSize.y - 2;
                DrawOutlinedText(drawList, ImVec2(textX, textY), plr.name, IM_COL32(255, 255, 255, 255));
            }

            if (variables::ESP::distance) {
                std::string distText = std::to_string(static_cast<int>(plr.distance)) + "m";
                ImVec2 textSize = ImGui::CalcTextSize(distText.c_str());
                float textX = (minX + maxX) / 2.0f - textSize.x / 2.0f;
                float textY = maxY + 2;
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
                    destination_pos = headPoint;
                    break;
                }
                case 1: {
                    destination_pos = ImVec2((minX + maxX) * 0.5f, maxY);
                    break;
                }
                case 2: {
                    ImVec2 best = ImVec2((minX + maxX) * 0.5f, (minY + maxY) * 0.5f);
                    float closest = FLT_MAX;

                    auto delta = ImVec2(origin_pos.x - headPoint.x, origin_pos.y - headPoint.y);
                    float distance = delta.x * delta.x + delta.y * delta.y;
                    if (distance < closest) {
                        closest = distance;
                        best = headPoint;
                    }

                    ImVec2 bodyPoint = ImVec2((minX + maxX) * 0.5f, maxY);
                    delta = ImVec2(origin_pos.x - bodyPoint.x, origin_pos.y - bodyPoint.y);
                    distance = delta.x * delta.x + delta.y * delta.y;
                    if (distance < closest) {
                        closest = distance;
                        best = bodyPoint;
                    }

                    destination_pos = best;
                    break;
                }
                default: destination_pos = headPoint; break;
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