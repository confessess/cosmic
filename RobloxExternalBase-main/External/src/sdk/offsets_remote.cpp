#include "offsets_remote.h"
#include "offsets.h"
#include "builds.h"

#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#pragma comment(lib, "winhttp.lib")

namespace {

    struct Alias { const char* from; const char* to; };

    const Alias aliases[] = {
        { "Humanoid::WalkSpeed",      "Humanoid::Walkspeed" },
        { "Humanoid::WalkSpeedCheck", "Humanoid::WalkspeedCheck" },
        { "Instance::Children",       "Instance::ChildrenStart" },
        { "Player::Character",        "Player::ModelInstance" },
        { "Players::LocalPlayer",     "Player::LocalPlayer" },
        { "Primitive::CFrame",        "Primitive::Rotation" },
        { "BasePart::CFrame",         "Primitive::Rotation" },
        { "BasePart::Position",       "Primitive::Position" },
        { "BasePart::Size",           "Primitive::Size" },
        { "DataModel::CurrentCamera", "Workspace::CurrentCamera" },
        { "Weld::Part0",              "JointInstance::Part0" },
        { "Weld::Part1",              "JointInstance::Part1" },
    };

    constexpr int kMinFields = 20;

    std::vector<Offsets::Entry>& registry() {
        static std::vector<Offsets::Entry> r = [] {
            std::vector<Offsets::Entry> e;
            auto add = [&](const char* n, uintptr_t* p) { e.push_back({ n, p }); };

            add("FakeDataModel::Pointer", &Offsets::FakeDataModel::Pointer);
            add("FakeDataModel::RealDataModel", &Offsets::FakeDataModel::RealDataModel);
            add("VisualEngine::Pointer", &Offsets::VisualEngine::Pointer);
            add("VisualEngine::ViewMatrix", &Offsets::VisualEngine::ViewMatrix);
            add("VisualEngine::Dimensions", &Offsets::VisualEngine::Dimensions);
            add("TaskScheduler::Pointer", &Offsets::TaskScheduler::Pointer);

            add("DataModel::Workspace", &Offsets::DataModel::Workspace);
            add("DataModel::ScriptContext", &Offsets::DataModel::ScriptContext);
            add("DataModel::PlaceId", &Offsets::DataModel::PlaceId);
            add("DataModel::GameId", &Offsets::DataModel::GameId);

            add("Workspace::CurrentCamera", &Offsets::Workspace::CurrentCamera);

            add("Instance::ChildrenStart", &Offsets::Instance::ChildrenStart);
            add("Instance::ChildrenEnd", &Offsets::Instance::ChildrenEnd);
            add("Instance::NameContainer", &Offsets::Instance::NameContainer);
            add("Instance::ClassDescriptor", &Offsets::Instance::ClassDescriptor);
            add("Instance::ClassName", &Offsets::Instance::ClassName);
            add("Instance::Parent", &Offsets::Instance::Parent);
            add("Instance::Name", &Offsets::Instance::Name);

            add("Player::LocalPlayer", &Offsets::Player::LocalPlayer);
            add("Player::ModelInstance", &Offsets::Player::ModelInstance);
            add("Player::Team", &Offsets::Player::Team);
            add("Player::DisplayName", &Offsets::Player::DisplayName);
            add("Player::UserId", &Offsets::Player::UserId);

            add("Humanoid::Health", &Offsets::Humanoid::Health);
            add("Humanoid::MaxHealth", &Offsets::Humanoid::MaxHealth);
            add("Humanoid::Walkspeed", &Offsets::Humanoid::Walkspeed);
            add("Humanoid::WalkspeedCheck", &Offsets::Humanoid::WalkspeedCheck);
            add("Humanoid::JumpPower", &Offsets::Humanoid::JumpPower);
            add("Humanoid::HumanoidRootPart", &Offsets::Humanoid::HumanoidRootPart);
            add("Humanoid::RigType", &Offsets::Humanoid::RigType);

            add("BasePart::Primitive", &Offsets::BasePart::Primitive);
            add("Primitive::Position", &Offsets::Primitive::Position);
            add("Primitive::Rotation", &Offsets::Primitive::Rotation);
            add("Primitive::Size", &Offsets::Primitive::Size);

            add("Camera::Position", &Offsets::Camera::Position);
            add("Camera::Rotation", &Offsets::Camera::Rotation);
            add("Camera::ViewportSize", &Offsets::Camera::ViewportSize);
            add("Camera::FieldOfView", &Offsets::Camera::FieldOfView);
            add("Camera::CameraSubject", &Offsets::Camera::CameraSubject);

            add("Model::PrimaryPart", &Offsets::Model::PrimaryPart);
            add("Misc::AnimationId", &Offsets::Misc::AnimationId);
            add("Misc::StringLength", &Offsets::Misc::StringLength);
            return e;
            }();
        return r;
    }

    void recordResolved(const std::unordered_set<std::string>& filled) {
        Offsets::ResolvedNames.clear();
        for (auto& e : registry())
            if (filled.count(e.name)) Offsets::ResolvedNames.push_back(e.name);
    }

    // Fills anything a source left at zero. theo's dumper reports some of these
    // as 0x0 when its scan fails; leaving them zero reads a vtable instead.
    void applyFallbacks(std::unordered_map<std::string, uintptr_t*>& lookup,
        std::unordered_set<std::string>& filled, int& total) {

        auto set = [&](const char* name, uintptr_t value) {
            if (filled.count(name)) return;
            auto it = lookup.find(name);
            if (it == lookup.end()) return;
            *it->second = value;
            filled.insert(name);
            ++total;
            };

        set("DataModel::ScriptContext", 0x440);
        set("Instance::Name", 0x0);
        set("Player::Team", 0x2d8);
        set("Player::DisplayName", 0x138);
        set("Player::UserId", 0xd0);
        set("Humanoid::JumpPower", 0x1a4);
        set("Humanoid::RigType", 0x1c0);
        set("Camera::Position", 0xfc);
        set("Camera::Rotation", 0xd8);
        set("Camera::ViewportSize", 0x2cc);
        set("Camera::FieldOfView", 0x140);
    }

    bool httpGet(const std::wstring& url, std::string& out) {
        auto sp = url.find(L"://");
        if (sp == std::wstring::npos) return false;
        const bool secure = url.substr(0, sp) == L"https";
        auto rest = url.substr(sp + 3);
        auto slash = rest.find(L'/');
        if (slash == std::wstring::npos) return false;
        std::wstring host = rest.substr(0, slash);
        std::wstring path = rest.substr(slash);

        HINTERNET s = WinHttpOpen(L"cosmic/1.7", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!s) return false;
        HINTERNET c = WinHttpConnect(s, host.c_str(),
            secure ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT, 0);
        HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0)
            : nullptr;
        bool ok = r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
            && WinHttpReceiveResponse(r, nullptr);
        if (ok) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(r, &avail) && avail > 0) {
                std::vector<char> buf(avail);
                DWORD read = 0;
                if (!WinHttpReadData(r, buf.data(), avail, &read) || !read) break;
                out.append(buf.data(), read);
            }
        }
        if (r) WinHttpCloseHandle(r);
        if (c) WinHttpCloseHandle(c);
        WinHttpCloseHandle(s);
        return !out.empty();
    }

    bool readTextFile(const std::string& p, std::string& out) {
        HANDLE h = CreateFileA(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        char buf[4096];
        DWORD got = 0;
        while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0)
            out.append(buf, got);
        CloseHandle(h);
        return !out.empty();
    }

    std::string trim(const std::string& v) {
        auto a = v.find_first_not_of(" \t\r\n");
        if (a == std::string::npos) return {};
        auto b = v.find_last_not_of(" \t\r\n");
        return v.substr(a, b - a + 1);
    }

    std::string remap(const std::string& full) {
        for (const auto& a : aliases)
            if (full == a.from) return a.to;
        return full;
    }

    int applyDump(const std::string& text, std::unordered_map<std::string, uintptr_t*>& lookup,
        std::unordered_set<std::string>& filled) {
        std::vector<std::string> ns;
        std::istringstream in(text);
        std::string line;
        int applied = 0;

        while (std::getline(in, line)) {
            std::string t = trim(line);
            if (t.empty()) continue;
            if (auto c = t.find("//"); c != std::string::npos) {
                t = trim(t.substr(0, c));
                if (t.empty()) continue;
            }
            if (t.rfind("namespace ", 0) == 0) {
                const size_t a = 10; // past "namespace "
                const auto b = t.find_first_of(" {", a);
                if (b == std::string::npos) continue;
                ns.push_back(t.substr(a, b - a));
                continue;
            }
            if (t.find('}') != std::string::npos && !ns.empty()) {
                ns.pop_back();
                t = trim(t.substr(t.find('}') + 1));
                if (t.empty()) continue;
            }
            auto tp = t.find("uintptr_t");
            auto eq = t.find('=', tp == std::string::npos ? 0 : tp);
            if (tp == std::string::npos || eq == std::string::npos) continue;

            auto ns0 = t.find_first_not_of(" \t", tp + 9);
            auto ne = t.find_first_of(" =\t", ns0);
            if (ns0 == std::string::npos || ne == std::string::npos) continue;
            std::string field = t.substr(ns0, ne - ns0);

            auto vs = t.find("0x", ne);
            if (vs == std::string::npos) continue;
            auto ve = t.find_first_of(" ;\t", vs);
            uintptr_t value = 0;
            try { value = std::stoull(t.substr(vs, ve - vs), nullptr, 16); }
            catch (...) { continue; }
            if (!value) continue;

            std::string full;
            for (auto& n : ns) {
                if (n == "Offsets") continue;
                if (!full.empty()) full += "::";
                full += n;
            }
            if (full.empty()) continue;
            full += "::";
            full += field;
            full = remap(full);

            if (!filled.insert(full).second) continue;
            if (auto it = lookup.find(full); it != lookup.end()) {
                *it->second = value;
                ++applied;
            }
        }
        return applied;
    }

    int applyJson(const std::string& text, std::unordered_map<std::string, uintptr_t*>& lookup,
        std::unordered_set<std::string>& filled) {
        int applied = 0;
        std::string cls;
        std::istringstream in(text);
        std::string line;

        while (std::getline(in, line)) {
            const auto q1 = line.find('"');
            if (q1 == std::string::npos) continue;
            const auto q2 = line.find('"', q1 + 1);
            if (q2 == std::string::npos) continue;
            const std::string key = line.substr(q1 + 1, q2 - q1 - 1);

            if (line.find('{', q2) != std::string::npos && line.find("\"0x", q2) == std::string::npos) {
                cls = key;
                continue;
            }
            if (cls.empty()) continue;

            const auto vs = line.find("\"0x", q2);
            if (vs == std::string::npos) continue;
            const auto ve = line.find('"', vs + 1);
            if (ve == std::string::npos) continue;

            uintptr_t value = 0;
            try { value = std::stoull(line.substr(vs + 1, ve - vs - 1), nullptr, 16); }
            catch (...) { continue; }
            if (!value) continue;

            const std::string full = remap(cls + "::" + key);
            if (!filled.insert(full).second) continue;
            if (auto it = lookup.find(full); it != lookup.end()) {
                *it->second = value;
                ++applied;
            }
        }
        return applied;
    }

    bool isHexTag(const std::string& s) {
        if (s.size() != 24 || s.rfind("version-", 0) != 0) return false;
        for (size_t i = 8; i < s.size(); ++i)
            if (!isxdigit(static_cast<unsigned char>(s[i]))) return false;
        return true;
    }

    void pushUnique(std::vector<Offsets::Build>& out, const std::string& tag,
        const std::string& when, const std::string& url) {
        for (auto& b : out)
            if (b.tag == tag) {
                if (std::find(b.urls.begin(), b.urls.end(), url) == b.urls.end())
                    b.urls.push_back(url);
                return;
            }
        out.push_back({ tag, when,{ url } });
    }

    int64_t parseWhen(const std::string& s) {
        if (s.size() < 19) return 0;
        std::tm tm{};
        std::istringstream in(s.substr(0, 19));
        in >> std::get_time(&tm, "%Y-%m-%d %H:%M:%S");
        if (in.fail()) return 0;
        return static_cast<int64_t>(_mkgmtime(&tm));
    }

    int applyBuild(const std::string& tag, const std::vector<std::string>& urls,
        std::unordered_map<std::string, uintptr_t*>& lookup,
        std::unordered_set<std::string>& filled) {

        int total = 0;
        std::vector<std::string> all(urls);

        const char* directTemplates[] = {
            "https://offsets.imtheo.lol/version-%s/offsets.hpp",
            "https://mur4offsets.github.io/offsets_%s.json",
        };
        for (const char* tpl : directTemplates) {
            std::string url = tpl;
            url.replace(url.find("%s"), 2, tag);
            if (std::find(all.begin(), all.end(), url) == all.end()) all.push_back(url);
        }

        for (const auto& url : all) {
            std::string body;
            if (!httpGet(std::wstring(url.begin(), url.end()), body)) {
                printf("[offsets] %s: unreachable\n", url.c_str());
                continue;
            }
            if (body.find(tag) == std::string::npos) {
                printf("[offsets] %s: wrong build\n", url.c_str());
                continue;
            }
            const bool json = url.size() > 5 && url.compare(url.size() - 5, 5, ".json") == 0;
            const int n = json ? applyJson(body, lookup, filled) : applyDump(body, lookup, filled);
            printf("[offsets] %s: +%d\n", url.c_str(), n);
            total += n;
        }
        return total;
    }

}

namespace Offsets {

    const std::vector<Entry>& Registry() { return registry(); }

    int ApplyLocalDump(const std::string& dir, std::string& reason) {
        std::unordered_map<std::string, uintptr_t*> lookup;
        for (auto& e : registry()) lookup[e.name] = e.ptr;

        std::unordered_set<std::string> filled;
        int total = 0;

        for (const char* name : { "Offsets.hpp", "Offsets.json", "OffsetsHex.json" }) {
            std::string body;
            if (!readTextFile(dir + name, body)) continue;
            const bool json = std::string(name).find(".json") != std::string::npos;
            const int n = json ? applyJson(body, lookup, filled) : applyDump(body, lookup, filled);
            printf("[offsets] local %s: +%d\n", name, n);
            total += n;
        }

        applyFallbacks(lookup, filled, total);

        if (total < kMinFields) reason = "not enough fields in " + dir;
        recordResolved(filled);
        return total;
    }

    bool CacheResolved(const std::string& tag) {
        if (ResolvedNames.empty()) return false;

        std::error_code ec;
        const auto root = Builds::OffsetsRoot() / tag;
        std::filesystem::create_directories(root, ec);
        if (ec) return false;

        std::unordered_map<std::string, uintptr_t*> lookup;
        for (auto& e : registry()) lookup[e.name] = e.ptr;

        std::string out = "#pragma once\n#include <cstdint>\nnamespace Offsets {\n";
        std::string ns;

        for (auto& name : ResolvedNames) {
            auto it = lookup.find(name);
            if (it == lookup.end()) continue;

            const auto sep = name.rfind("::");
            if (sep == std::string::npos) continue;

            const auto cls = name.substr(0, sep);
            const auto field = name.substr(sep + 2);

            if (cls != ns) {
                if (!ns.empty()) out += "    }\n";
                out += "    namespace " + cls + " {\n";
                ns = cls;
            }

            char line[128];
            std::snprintf(line, sizeof(line), "        inline uintptr_t %s = 0x%llx;\n",
                field.c_str(), static_cast<unsigned long long>(*it->second));
            out += line;
        }
        if (!ns.empty()) out += "    }\n";
        out += "}\n";

        const auto file = root / "Offsets.hpp";
        HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;

        DWORD put = 0;
        const bool ok = WriteFile(h, out.data(), DWORD(out.size()), &put, nullptr) != 0;
        CloseHandle(h);
        if (!ok) return false;

        Builds::Touch(tag);
        Builds::Trim(3, tag);
        return true;
    }

    std::vector<Build> CollectVersions() {
        std::vector<Build> out;

        std::string manifest;
        if (httpGet(L"https://mur4offsets.github.io/versions.json", manifest)) {
            size_t pos = 0;
            while ((pos = manifest.find("\"tag\":", pos)) != std::string::npos) {
                const auto q1 = manifest.find('"', manifest.find(':', pos));
                const auto q2 = q1 == std::string::npos ? std::string::npos : manifest.find('"', q1 + 1);
                if (q2 == std::string::npos) break;
                const std::string tag = manifest.substr(q1 + 1, q2 - q1 - 1);
                pos = q2;
                if (!isHexTag(tag)) continue;

                std::string when;
                if (const auto w = manifest.find("\"dump_time\":", pos); w != std::string::npos) {
                    const auto w1 = manifest.find('"', manifest.find(':', w));
                    const auto w2 = w1 == std::string::npos ? std::string::npos : manifest.find('"', w1 + 1);
                    if (w2 != std::string::npos) when = manifest.substr(w1 + 1, w2 - w1 - 1);
                }
                pushUnique(out, tag, when, "https://mur4offsets.github.io/offsets_" + tag + ".json");
            }
        }

        std::string index;
        if (httpGet(L"https://offsets.imtheo.lol/", index)) {
            for (size_t p = 0; (p = index.find("version-", p)) != std::string::npos; p += 8) {
                if (p + 24 > index.size()) break;
                const std::string tag = index.substr(p, 24);
                if (!isHexTag(tag)) continue;
                pushUnique(out, tag, "", "https://offsets.imtheo.lol/version-" + tag + "/offsets.hpp");
            }
        }

        std::sort(out.begin(), out.end(),
            [](const Build& a, const Build& b) { return a.when > b.when; });
        return out;
    }

    int RefreshFromRemote(const std::string& clientVersion, const std::vector<Build>& builds,
        std::string& reason, bool allowFallback, int64_t clientBuildTime) {

        std::unordered_map<std::string, uintptr_t*> lookup;
        for (auto& e : registry()) lookup[e.name] = e.ptr;

        std::unordered_set<std::string> filled;
        int total = 0;

        AppliedVersion.clear();
        RolledBack = false;

        for (const auto& b : builds)
            if (b.tag == clientVersion)
                total += applyBuild(b.tag, b.urls, lookup, filled);

        if (total) AppliedVersion = clientVersion;

        if (total < kMinFields && allowFallback) {
            struct Cand { std::string tag; std::vector<std::string> urls; int64_t delta; };
            std::vector<Cand> cands;
            cands.reserve(builds.size());

            for (const auto& b : builds) {
                if (b.tag == clientVersion) continue;
                const int64_t when = parseWhen(b.when);
                const int64_t delta = (when && clientBuildTime)
                    ? std::llabs(when - clientBuildTime)
                    : INT64_MAX;
                cands.push_back({ b.tag, b.urls, delta });
            }

            std::stable_sort(cands.begin(), cands.end(),
                [](const Cand& a, const Cand& b) { return a.delta < b.delta; });

            constexpr size_t kMaxCandidates = 6;
            for (size_t i = 0; i < cands.size() && i < kMaxCandidates && total < kMinFields; ++i) {
                const int n = applyBuild(cands[i].tag, cands[i].urls, lookup, filled);
                if (!n) continue;
                printf("[offsets] fallback -> %s (+%d)\n", cands[i].tag.c_str(), n);
                total += n;
                AppliedVersion = cands[i].tag;
                RolledBack = true;
            }
        }

        applyFallbacks(lookup, filled, total);

        MissingFields.clear();
        for (auto& e : registry())
            if (!filled.count(e.name)) MissingFields.push_back(e.name);

        recordResolved(filled);

        if (total >= kMinFields) {
            ResolvedFields = total;
            printf("[offsets] %d/%zu fields resolved (source %s)\n",
                total, lookup.size(), AppliedVersion.c_str());
            return total;
        }

        reason = "no source lists " + clientVersion;
        return total;
    }

}