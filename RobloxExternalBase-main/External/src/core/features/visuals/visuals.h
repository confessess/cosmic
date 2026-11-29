#pragma once
#include "../../../../src/sdk/w2s.h"
#include "../../../../src/sdk/window.h"
#include "../../../../src/core/cache/cache.h"
#include "../../../../src/core/variables/variables.h"
#include "../../../../src/render/chams_target.h"
#include "../../../../ext/imgui/imgui.h"
#include <string>
#include <string_view>
#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdint>
#include <unordered_map>

namespace Visuals {
    inline constexpr float espLeadMs = 30.0f;

    inline constexpr float kMaxLeadStuds = 12.0f;
    inline constexpr float kWorldVelDead = 0.02f;
    inline constexpr float kWorldVelMax = 4.0f;
    inline constexpr float kWorldAlphaUp = 0.35f;
    inline constexpr float kWorldAlphaDown = 0.50f;

    // fill is drawn opaque into an offscreen target, then composited once at this
    // alpha, so the body stays visible through it and overlaps never stack
    inline constexpr ImU32 kChamsFill = IM_COL32(150, 130, 235, 255);
    inline constexpr ImU32 kChamsEdge = IM_COL32(248, 248, 255, 220);
    inline constexpr int   kChamsTintAlpha = 165;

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
        static const int hz = [] {
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
                return int(dm.dmDisplayFrequency);
            return 60;
            }();
        return hz;
    }

    enum : int {
        P_HEAD = 0, P_TORSO, P_UPPER_TORSO, P_LOWER_TORSO,
        P_L_UP_ARM, P_L_LO_ARM, P_L_HAND,
        P_R_UP_ARM, P_R_LO_ARM, P_R_HAND,
        P_L_UP_LEG, P_L_LO_LEG, P_L_FOOT,
        P_R_UP_LEG, P_R_LO_LEG, P_R_FOOT,
        P_HRP, P_COUNT
    };

    struct Bones
    {
        uintptr_t part[P_COUNT]{};
        bool r6 = false;
        uint64_t at = 0;
    };

    inline std::unordered_map<uintptr_t, Bones> g_bones;

    inline const Bones& GetBones(RBX::RbxInstance character)
    {
        static const Bones empty{};

        auto it = g_bones.find(character.Addr);
        if (it != g_bones.end() && it->second.at != 0 &&
            GetTickCount64() - it->second.at < 2000 &&
            it->second.part[P_HRP] != 0 && it->second.part[P_HEAD] != 0) {
            return it->second;
        }

        Bones b{};
        b.at = GetTickCount64();

        for (auto& child : character.GetChildList()) {
            const std::string n = child.GetName();
            int idx = -1;

            if (n == "Head") idx = P_HEAD;
            else if (n == "Torso") { idx = P_TORSO; b.r6 = true; }
            else if (n == "UpperTorso") idx = P_UPPER_TORSO;
            else if (n == "LowerTorso") idx = P_LOWER_TORSO;
            else if (n == "Left Arm") idx = P_L_UP_ARM;
            else if (n == "Right Arm") idx = P_R_UP_ARM;
            else if (n == "Left Leg") idx = P_L_UP_LEG;
            else if (n == "Right Leg") idx = P_R_UP_LEG;
            else if (n == "LeftUpperArm") idx = P_L_UP_ARM;
            else if (n == "LeftLowerArm") idx = P_L_LO_ARM;
            else if (n == "LeftHand") idx = P_L_HAND;
            else if (n == "RightUpperArm") idx = P_R_UP_ARM;
            else if (n == "RightLowerArm") idx = P_R_LO_ARM;
            else if (n == "RightHand") idx = P_R_HAND;
            else if (n == "LeftUpperLeg") idx = P_L_UP_LEG;
            else if (n == "LeftLowerLeg") idx = P_L_LO_LEG;
            else if (n == "LeftFoot") idx = P_L_FOOT;
            else if (n == "RightUpperLeg") idx = P_R_UP_LEG;
            else if (n == "RightLowerLeg") idx = P_R_LO_LEG;
            else if (n == "RightFoot") idx = P_R_FOOT;
            else if (n == "HumanoidRootPart") idx = P_HRP;

            if (idx >= 0) b.part[idx] = child.Addr;
        }

        if (b.part[P_HEAD] == 0 && b.part[P_HRP] == 0) return empty;

        g_bones[character.Addr] = b;
        return g_bones[character.Addr];
    }

    struct PartSample
    {
        bool ok = false;
        uintptr_t prim = 0;
        RBX::Vec3 pos{}, right{}, up{}, look{}, size{};
    };

    struct PartFrame
    {
        uint64_t frame = 0;
        bool r6 = false;
        PartSample s[P_COUNT];
        std::vector<PartSample> extra;
    };

    inline std::unordered_map<uintptr_t, PartFrame> g_partFrames;

    inline void CollectExtra(RBX::RbxInstance node, int depth, PartFrame& f, const Bones& b)
    {
        if (depth > 3 || f.extra.size() >= 16) return;

        for (auto& child : node.GetChildList()) {
            if (f.extra.size() >= 16) return;

            bool isBody = false;
            for (int i = 0; i < P_COUNT; ++i)
                if (b.part[i] == child.Addr) { isBody = true; break; }
            if (isBody) continue;

            const uintptr_t prim = child.GetPrimitivePtr();
            if (prim == 0) { CollectExtra(child, depth + 1, f, b); continue; }

            const RBX::CFrame cf = child.GetCFrame();
            const RBX::Vec3 pos = cf.GetPosition();
            const RBX::Vec3 size = memory->read<RBX::Vec3>(prim + Offsets::Primitive::Size);

            if (!std::isfinite(pos.X) || !std::isfinite(pos.Y) || !std::isfinite(pos.Z)) continue;
            if (!std::isfinite(size.X) || !std::isfinite(size.Y) || !std::isfinite(size.Z)) continue;
            if (size.X < 0.02f || size.Y < 0.02f || size.Z < 0.02f) continue;
            if (size.X > 12.0f || size.Y > 12.0f || size.Z > 12.0f) continue;

            if (f.s[P_HRP].ok) {
                const RBX::Vec3 hrp = f.s[P_HRP].pos;
                const float ddx = pos.X - hrp.X;
                const float ddy = pos.Y - hrp.Y;
                const float ddz = pos.Z - hrp.Z;
                if (ddx * ddx + ddy * ddy + ddz * ddz > 81.0f) continue;
            }

            PartSample s{};
            s.ok = true;
            s.prim = prim;
            s.pos = pos;
            s.size = size;
            s.right = cf.GetRightVector();
            s.up = cf.GetUpVector();
            s.look = cf.GetLookVector();

            f.extra.push_back(s);
        }
    }

    inline PartFrame& SampleParts(RBX::RbxInstance character)
    {
        PartFrame& f = g_partFrames[character.Addr];
        if (f.frame == g_frame) return f;

        f.frame = g_frame;

        const Bones& b = GetBones(character);
        f.r6 = b.r6;

        for (int i = 0; i < P_COUNT; ++i) {
            PartSample& s = f.s[i];
            s.ok = false;
            s.prim = 0;

            if (b.part[i] == 0) continue;

            RBX::RbxInstance part(b.part[i]);
            const uintptr_t prim = part.GetPrimitivePtr();
            if (prim == 0) continue;

            const RBX::CFrame cf = part.GetCFrame();
            const RBX::Vec3 pos = cf.GetPosition();

            if (!std::isfinite(pos.X) || !std::isfinite(pos.Y) || !std::isfinite(pos.Z)) continue;

            s.pos = pos;
            s.right = cf.GetRightVector();
            s.up = cf.GetUpVector();
            s.look = cf.GetLookVector();
            s.size = memory->read<RBX::Vec3>(prim + Offsets::Primitive::Size);
            s.prim = prim;
            s.ok = true;
        }

        f.extra.clear();
        CollectExtra(character, 0, f, b);

        return f;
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

    inline void Draw3DBox(ImDrawList* drawList, const RBX::Mat4& viewMatrix, const RBX::Vec2& dimensions,
        const PartFrame& frame, const RBX::Vec3& rootPos, const RBX::Vec3& topPos,
        const RBX::Vec3& bottomPos, const RBX::Vec3& worldOffset, ImU32 color, float thickness)
    {
        if (std::fabs(topPos.Y - bottomPos.Y) < 0.1f) return;

        RBX::Vec3 right = frame.s[P_HRP].right;
        RBX::Vec3 look = frame.s[P_HRP].look;

        const auto unit = [](RBX::Vec3& v, const RBX::Vec3& fallback) {
            const float l = std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z);
            if (!std::isfinite(l) || l < 0.0001f) { v = fallback; return; }
            v.X /= l; v.Y /= l; v.Z /= l;
            };

        unit(right, RBX::Vec3{ 1.0f, 0.0f, 0.0f });
        unit(look, RBX::Vec3{ 0.0f, 0.0f, 1.0f });

        const RBX::Vec3 centre = {
            rootPos.X + worldOffset.X,
            (topPos.Y + bottomPos.Y) * 0.5f,
            rootPos.Z + worldOffset.Z
        };

        const float halfH = std::fabs(topPos.Y - bottomPos.Y) * 0.5f;

        static const int bound[] = {
            P_HEAD, P_TORSO, P_UPPER_TORSO, P_LOWER_TORSO,
            P_L_UP_ARM, P_L_LO_ARM, P_L_HAND, P_R_UP_ARM, P_R_LO_ARM, P_R_HAND,
            P_L_UP_LEG, P_L_LO_LEG, P_L_FOOT, P_R_UP_LEG, P_R_LO_LEG, P_R_FOOT
        };

        float halfW = halfH * 0.34f;

        for (int idx : bound) {
            const PartSample& s = frame.s[idx];
            if (!s.ok) continue;

            const float dx = s.pos.X - rootPos.X;
            const float dz = s.pos.Z - rootPos.Z;

            float pad = 0.5f;
            if (s.prim != 0) {
                const RBX::Vec3 size = memory->read<RBX::Vec3>(s.prim + Offsets::Primitive::Size);
                if (std::isfinite(size.X) && std::isfinite(size.Z))
                    pad = (std::max)(pad, 0.5f * (std::max)(size.X, size.Z));
            }

            const float alongR = std::fabs(dx * right.X + dz * right.Z) + pad;

            if (alongR > halfW) halfW = alongR;
        }

        halfW = std::clamp(halfW, halfH * 0.52f, halfH * 1.40f);
        const float halfD = halfW * 0.50f;

        RBX::Vec3 corner[8];
        for (int i = 0; i < 8; ++i) {
            const float sx = (i & 1) ? 1.0f : -1.0f;
            const float sy = (i & 2) ? 1.0f : -1.0f;
            const float sz = (i & 4) ? 1.0f : -1.0f;

            corner[i] = {
                centre.X + right.X * halfW * sx + look.X * halfD * sz,
                centre.Y + halfH * sy,
                centre.Z + right.Z * halfW * sx + look.Z * halfD * sz
            };
        }

        RBX::Vec2 screen[8];
        for (int i = 0; i < 8; ++i)
            if (!W2S::WorldToScreen(corner[i], viewMatrix, dimensions, screen[i])) return;

        static const int edges[12][2] = {
            { 0,1 },{ 2,3 },{ 4,5 },{ 6,7 },
            { 0,2 },{ 1,3 },{ 4,6 },{ 5,7 },
            { 0,4 },{ 1,5 },{ 2,6 },{ 3,7 }
        };

        for (int pass = 0; pass < 2; ++pass) {
            const ImU32 col = pass == 0 ? IM_COL32(0, 0, 0, 255) : color;
            const float thick = pass == 0 ? thickness + 2.0f : thickness;

            for (int i = 0; i < 12; ++i)
                DrawLine(drawList, ImVec2(screen[edges[i][0]].X, screen[edges[i][0]].Y),
                    ImVec2(screen[edges[i][1]].X, screen[edges[i][1]].Y), col, thick, false);
        }
    }

    inline bool PointInPoly(const ImVec2& p, const std::vector<ImVec2>& poly)
    {
        bool inside = false;
        const size_t n = poly.size();

        for (size_t i = 0, j = n - 1; i < n; j = i++) {
            const ImVec2& a = poly[i];
            const ImVec2& b = poly[j];

            if (((a.y > p.y) != (b.y > p.y)) &&
                (p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x))
                inside = !inside;
        }

        return inside;
    }

    inline ImDrawList* g_chamsList = nullptr;
    inline std::vector<std::vector<ImVec2>> g_chamPolys;

    inline void PrepareChams()
    {
        g_chamPolys.clear();

        if (!g_chamsList) g_chamsList = new ImDrawList(ImGui::GetDrawListSharedData());

        g_chamsList->_ResetForNewFrame();
        g_chamsList->PushTextureID(ImGui::GetIO().Fonts->TexID);
        g_chamsList->PushClipRect(ImVec2(0.0f, 0.0f), ImGui::GetIO().DisplaySize, false);
    }

    // fills only, into the offscreen list
    inline void DrawChams(const PartFrame& frame, const RBX::Mat4& viewMatrix,
        const RBX::Vec2& dimensions, const RBX::Vec3& worldOffset = RBX::Vec3{})
    {
        if (!g_chamsList) return;

        static const int r6[] = { P_HEAD, P_TORSO, P_L_UP_ARM, P_R_UP_ARM, P_L_UP_LEG, P_R_UP_LEG };
        static const int r15[] = {
            P_HEAD, P_UPPER_TORSO, P_LOWER_TORSO, P_L_UP_ARM, P_L_LO_ARM, P_L_HAND,
            P_R_UP_ARM, P_R_LO_ARM, P_R_HAND, P_L_UP_LEG, P_L_LO_LEG, P_L_FOOT,
            P_R_UP_LEG, P_R_LO_LEG, P_R_FOOT
        };

        const int* list = frame.r6 ? r6 : r15;
        const int count = frame.r6 ? 6 : 15;

        const auto addHull = [&](const PartSample& s) {
            if (!s.ok || s.prim == 0) return;

            RBX::Vec3 size = s.size;
            if (size.X <= 0.0f || size.Y <= 0.0f || size.Z <= 0.0f)
                size = memory->read<RBX::Vec3>(s.prim + Offsets::Primitive::Size);

            if (!std::isfinite(size.X) || !std::isfinite(size.Y) || !std::isfinite(size.Z)) return;

            const float hx = (std::max)(size.X, 0.1f) * 0.5f;
            const float hy = (std::max)(size.Y, 0.1f) * 0.5f;
            const float hz = (std::max)(size.Z, 0.1f) * 0.5f;

            std::vector<rbx::vector2_t> pts;
            pts.reserve(8);

            for (int c = 0; c < 8; ++c) {
                const float sx = (c & 1) ? hx : -hx;
                const float sy = (c & 2) ? hy : -hy;
                const float sz = (c & 4) ? hz : -hz;

                const RBX::Vec3 corner = {
                    s.pos.X + s.right.X * sx + s.up.X * sy + s.look.X * sz + worldOffset.X,
                    s.pos.Y + s.right.Y * sx + s.up.Y * sy + s.look.Y * sz + worldOffset.Y,
                    s.pos.Z + s.right.Z * sx + s.up.Z * sy + s.look.Z * sz + worldOffset.Z
                };

                RBX::Vec2 screen{};
                if (!W2S::WorldToScreen(corner, viewMatrix, dimensions, screen)) continue;

                pts.push_back({ screen.X, screen.Y });
            }

            if (pts.size() < 3) return;

            const auto hull = rbx::convex_hull(pts);
            if (hull.size() < 3) return;

            std::vector<ImVec2> poly;
            poly.reserve(hull.size());
            for (const auto& p : hull) poly.push_back(ImVec2(p.x, p.y));

            g_chamsList->AddConvexPolyFilled(poly.data(), static_cast<int>(poly.size()), kChamsFill);
            g_chamPolys.push_back(std::move(poly));
            };

        for (int i = 0; i < count; ++i) addHull(frame.s[list[i]]);
        for (const auto& s : frame.extra) addHull(s);
    }

    // outline over the composited result. only the edges not buried inside another
    // part, so the rim traces the outer boundary and nothing else
    inline void DrawChamsOutline(ImDrawList* drawList)
    {
        for (size_t i = 0; i < g_chamPolys.size(); ++i) {
            const auto& poly = g_chamPolys[i];
            const size_t n = poly.size();

            for (size_t e = 0; e < n; ++e) {
                const ImVec2 a = poly[e];
                const ImVec2 b = poly[(e + 1) % n];

                for (int s = 0; s < 3; ++s) {
                    const float t0 = static_cast<float>(s) / 3.0f;
                    const float t1 = static_cast<float>(s + 1) / 3.0f;

                    const ImVec2 p0(a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0);
                    const ImVec2 p1(a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1);
                    const ImVec2 mid((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);

                    bool covered = false;
                    for (size_t k = 0; k < g_chamPolys.size() && !covered; ++k) {
                        if (k == i) continue;
                        if (PointInPoly(mid, g_chamPolys[k])) covered = true;
                    }

                    if (!covered) drawList->AddLine(p0, p1, kChamsEdge, 1.3f);
                }
            }
        }
    }

    inline void DrawBone(ImDrawList* drawList, const PartFrame& frame, int a, int b,
        const RBX::Mat4& viewMatrix, const RBX::Vec2& dimensions,
        ImU32 color, float thickness, bool outline, const RBX::Vec3& worldOffset)
    {
        if (a >= P_COUNT || b >= P_COUNT) return;

        const PartSample& pa = frame.s[a];
        const PartSample& pb = frame.s[b];
        if (!pa.ok || !pb.ok) return;

        const RBX::Vec3 p1 = { pa.pos.X + worldOffset.X, pa.pos.Y + worldOffset.Y, pa.pos.Z + worldOffset.Z };
        const RBX::Vec3 p2 = { pb.pos.X + worldOffset.X, pb.pos.Y + worldOffset.Y, pb.pos.Z + worldOffset.Z };

        RBX::Vec2 s1{}, s2{};
        if (!W2S::WorldToScreen(p1, viewMatrix, dimensions, s1)) return;
        if (!W2S::WorldToScreen(p2, viewMatrix, dimensions, s2)) return;

        DrawLine(drawList, ImVec2(s1.X, s1.Y), ImVec2(s2.X, s2.Y), color, thickness, outline);
    }

    inline void RenderSkeleton(ImDrawList* drawList, const PartFrame& frame,
        const RBX::Mat4& viewMatrix, const RBX::Vec2& dimensions, const RBX::Vec3& worldOffset)
    {
        const ImU32 boneColor = IM_COL32(255, 255, 255, 255);
        const float thickness = variables::ESP::skeletonThickness;
        const bool outline = variables::ESP::skeletonOutline;

        const auto bone = [&](int a, int b) {
            DrawBone(drawList, frame, a, b, viewMatrix, dimensions, boneColor, thickness, outline, worldOffset);
            };

        if (frame.r6) {
            bone(P_HEAD, P_TORSO);
            bone(P_TORSO, P_L_UP_ARM);
            bone(P_TORSO, P_R_UP_ARM);
            bone(P_TORSO, P_L_UP_LEG);
            bone(P_TORSO, P_R_UP_LEG);
            return;
        }

        bone(P_HEAD, P_UPPER_TORSO);
        bone(P_UPPER_TORSO, P_LOWER_TORSO);

        bone(P_UPPER_TORSO, P_L_UP_ARM);
        bone(P_L_UP_ARM, P_L_LO_ARM);
        bone(P_L_LO_ARM, P_L_HAND);

        bone(P_UPPER_TORSO, P_R_UP_ARM);
        bone(P_R_UP_ARM, P_R_LO_ARM);
        bone(P_R_LO_ARM, P_R_HAND);

        const int legs = frame.s[P_LOWER_TORSO].ok ? P_LOWER_TORSO : P_UPPER_TORSO;

        bone(legs, P_L_UP_LEG);
        bone(P_L_UP_LEG, P_L_LO_LEG);
        bone(P_L_LO_LEG, P_L_FOOT);

        bone(legs, P_R_UP_LEG);
        bone(P_R_UP_LEG, P_R_LO_LEG);
        bone(P_R_LO_LEG, P_R_FOOT);
    }

    inline bool GetViewportSize(RBX::Vec2& dimensions) {
        HWND game = W2S::GameWindow();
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

    inline void ProbeMeshOnce()
    {
        static bool lastDown = false;
        const bool down = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        if (!down || lastDown) { lastDown = down; return; }
        lastDown = down;

        printf("\n==== mesh probe ====\n");

        auto svc = Globals::dataModel.FindChildByClass("MeshContentProvider");
        printf("service %llx\n", (unsigned long long)svc.Addr);

        if (svc.Addr) {
            const uintptr_t holder = memory->read<uintptr_t>(svc.Addr + Offsets::MeshContentProvider::LRUHolder);
            printf("holder %llx\n", (unsigned long long)holder);

            if (holder) {
                const uintptr_t cache = memory->read<uintptr_t>(holder + Offsets::LRUHolder::MemEnforcedLRUCache);
                printf("cache %llx\n", (unsigned long long)cache);

                if (cache) {
                    uintptr_t head = memory->read<uintptr_t>(cache + Offsets::MemEnforcedLRUCache::Head);
                    printf("head %llx\n", (unsigned long long)head);

                    for (int i = 0; i < 6 && head; ++i) {
                        const uintptr_t item = memory->read<uintptr_t>(head + Offsets::LRUNode::CachedItem);
                        const uint64_t asset = memory->read<uint64_t>(head + Offsets::LRUNode::AssetID);
                        printf("  node asset %llx item %llx\n", (unsigned long long)asset, (unsigned long long)item);

                        if (item) {
                            const uintptr_t fmd = memory->read<uintptr_t>(item + Offsets::CachedItem::FileMeshData);
                            printf("    fmd %llx\n", (unsigned long long)fmd);

                            if (memory_t::is_valid(fmd)) {
                                const uintptr_t vs = memory->read<uintptr_t>(fmd + Offsets::FileMeshData::Vertices);
                                const uintptr_t ve = memory->read<uintptr_t>(fmd + Offsets::FileMeshData::VerticesEnd);
                                printf("    verts %llx..%llx\n", (unsigned long long)vs, (unsigned long long)ve);
                            }
                        }

                        head = memory->read<uintptr_t>(head + Offsets::LRUNode::Next);
                    }
                }
            }
        }

        auto ch = Globals::localPlayer.GetModelRef();
        if (ch.Addr == 0) { printf("no character\n"); return; }

        for (auto& part : ch.GetChildList()) {
            const uintptr_t prim = part.GetPrimitivePtr();
            if (prim == 0) continue;

            printf("\npart '%s' prim %llx\n", part.GetName().c_str(), (unsigned long long)prim);

            const uintptr_t raw = memory->read<uintptr_t>(part.Addr + Offsets::MeshPart::MeshId);
            printf("  content raw %llx\n", (unsigned long long)raw);
            if (memory_t::is_valid(raw)) printf("  content deref '%s'\n", memory->read_string(raw).c_str());
            printf("  content direct '%s'\n", memory->read_string(part.Addr + Offsets::MeshPart::MeshId).c_str());

            for (uintptr_t off = 0; off < 0x400; off += 8) {
                const uintptr_t p = memory->read<uintptr_t>(prim + off);
                if (!memory_t::is_valid(p)) continue;

                const uintptr_t vs = memory->read<uintptr_t>(p + Offsets::FileMeshData::Vertices);
                const uintptr_t ve = memory->read<uintptr_t>(p + Offsets::FileMeshData::VerticesEnd);
                if (!memory_t::is_valid(vs) || !memory_t::is_valid(ve) || ve <= vs) continue;

                const uintptr_t vb = ve - vs;
                if (vb % 12 != 0 || vb < 36 || vb > 400000) continue;

                const uintptr_t fs = memory->read<uintptr_t>(p + Offsets::FileMeshData::Faces);
                const uintptr_t fe = memory->read<uintptr_t>(p + Offsets::FileMeshData::FacesEnd);
                if (!memory_t::is_valid(fs) || !memory_t::is_valid(fe) || fe <= fs) continue;

                const uintptr_t fb = fe - fs;
                if (fb % 12 != 0 || fb > 800000) continue;

                printf("  HIT prim+0x%llx -> %llx  verts %llu  faces %llu\n",
                    (unsigned long long)off, (unsigned long long)p,
                    (unsigned long long)(vb / 12), (unsigned long long)(fb / 12));

                const RBX::Vec3 v0 = memory->read<RBX::Vec3>(vs);
                printf("    v0 %.3f %.3f %.3f\n", v0.X, v0.Y, v0.Z);

                const uint32_t i0 = memory->read<uint32_t>(fs);
                printf("    i0 %u\n", i0);
            }

            break;
        }
    }

    inline void RenderESP(ImDrawList* drawList, const RBX::Mat4& viewMatrix)
    {
        ProbeMeshOnce();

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
                    g_bones.erase(it->first);
                    g_partFrames.erase(it->first);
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
        const float leadFrames = leadSec * static_cast<float>(RefreshHz());

        const auto leadOffsetFor = [&](uintptr_t characterAddr) {
            RBX::Vec3 off{};
            if (leadSec <= 0.0f) return off;

            const RBX::Vec3& wv = g_worldVel[characterAddr];
            off = { wv.X * leadFrames, wv.Y * leadFrames, wv.Z * leadFrames };

            const float olen = std::sqrt(off.X * off.X + off.Y * off.Y + off.Z * off.Z);
            if (olen > kMaxLeadStuds) {
                const float s = kMaxLeadStuds / olen;
                off.X *= s;
                off.Y *= s;
                off.Z *= s;
            }

            return off;
            };

        // pass one: sample and fill the chams target, which has to be composited
        // before anything else is drawn so it sits underneath
        if (variables::ESP::chams) {
            PrepareChams();

            for (auto& plr : PlayerCache::players) {
                if (!plr.isValid) continue;
                if (localCharacter.Addr != 0 && plr.characterAddr == localCharacter.Addr) continue;

                PartFrame& pf = SampleParts(RBX::RbxInstance(plr.characterAddr));
                const RBX::Vec3 off = leadOffsetFor(plr.characterAddr);

                g_seen[plr.characterAddr] = g_frame;
                DrawChams(pf, viewMatrix, dimensions, off);
            }

            const int tw = static_cast<int>(screenSize.x);
            const int th = static_cast<int>(screenSize.y);

            if (tw > 0 && th > 0) {
                if (Chams::Pass(g_chamsList, tw, th) && Chams::srv) {
                    drawList->AddImage(reinterpret_cast<ImTextureID>(Chams::srv),
                        ImVec2(0.0f, 0.0f), ImVec2(static_cast<float>(tw), static_cast<float>(th)),
                        ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                        IM_COL32(255, 255, 255, kChamsTintAlpha));
                }
                else {
                    for (auto& poly : g_chamPolys)
                        drawList->AddConvexPolyFilled(poly.data(), static_cast<int>(poly.size()),
                            IM_COL32(150, 130, 235, kChamsTintAlpha));
                }

                DrawChamsOutline(drawList);
            }
        }

        // pass two: everything else
        for (auto& plr : PlayerCache::players) {
            if (!plr.isValid) continue;
            if (localCharacter.Addr != 0 && plr.characterAddr == localCharacter.Addr) continue;

            PartFrame& pf = SampleParts(RBX::RbxInstance(plr.characterAddr));
            const bool isR6 = pf.r6;

            const bool haveHead = pf.s[P_HEAD].ok;
            const bool haveRoot = pf.s[P_HRP].ok;

            RBX::Vec3 hrpPos = haveRoot ? pf.s[P_HRP].pos : plr.position;
            RBX::Vec3 headPos = haveHead
                ? pf.s[P_HEAD].pos
                : RBX::Vec3{ hrpPos.X, hrpPos.Y + 2.5f, hrpPos.Z };

            const RBX::Vec3 worldOffset = leadOffsetFor(plr.characterAddr);

            RBX::Vec2 headScreen{}, hrpScreen{};
            bool headVisible = W2S::WorldToScreen(headPos, viewMatrix, dimensions, headScreen);
            bool hrpVisible = W2S::WorldToScreen(hrpPos, viewMatrix, dimensions, hrpScreen);

            if (!headVisible || !hrpVisible) continue;

            const float headYOffset = 0.85f;

            float feetYOffset = isR6 ? 3.05f : 3.10f;
            {
                const int footIdx[2] = { P_L_FOOT, P_R_FOOT };
                float sole = -FLT_MAX;

                for (int fi : footIdx) {
                    const PartSample& fs = pf.s[fi];
                    if (!fs.ok) continue;

                    const float y = fs.pos.Y - 0.45f;
                    if (sole == -FLT_MAX || y < sole) sole = y;
                }

                if (sole > -FLT_MAX) feetYOffset = hrpPos.Y - sole;
            }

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

            float width = height * 0.78f;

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
                RenderSkeleton(drawList, pf, viewMatrix, dimensions, worldOffset);
            }

            const ImU32 boxCol = IM_COL32(255, 255, 255, 255);
            const float boxThick = 1.0f;
            const int boxStyle = variables::ESP::boxStyle;

            if (variables::ESP::boxes) {
                if (boxStyle == 0) {
                    drawList->AddRect(ImVec2(minX, minY), ImVec2(maxX, maxY),
                        IM_COL32(0, 0, 0, 255), 0.0f, 0, boxThick + 2.0f);
                    drawList->AddRect(ImVec2(minX, minY), ImVec2(maxX, maxY),
                        boxCol, 0.0f, 0, boxThick);
                }
                else if (boxStyle == 1) {
                    DrawCorners(drawList, ImVec2(minX, minY), ImVec2(maxX, maxY),
                        boxCol, boxThick, true);
                }
                else if (boxStyle == 2) {
                    Draw3DBox(drawList, viewMatrix, dimensions, pf, hrpPos, topPos, bottomPos,
                        worldOffset, boxCol, boxThick);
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