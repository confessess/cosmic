#include "builds.h"

#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>

namespace {

    std::filesystem::path exeDir() {
        wchar_t buf[MAX_PATH]{};
        GetModuleFileNameW(nullptr, buf, MAX_PATH);
        return std::filesystem::path(buf).parent_path();
    }

    std::string readAll(const std::filesystem::path& p) {
        HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return {};

        std::string out;
        char buf[4096];
        DWORD got = 0;
        while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0)
            out.append(buf, got);
        CloseHandle(h);
        return out;
    }

    bool writeAll(const std::filesystem::path& p, const std::string& in) {
        HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;

        DWORD put = 0;
        const bool ok = WriteFile(h, in.data(), DWORD(in.size()), &put, nullptr) != 0;
        CloseHandle(h);
        return ok;
    }

    bool isTag(const std::string& s) {
        if (s.size() != 24 || s.rfind("version-", 0) != 0) return false;
        for (size_t i = 8; i < s.size(); ++i)
            if (!isxdigit(static_cast<unsigned char>(s[i]))) return false;
        return true;
    }

}

namespace Builds {

    std::filesystem::path JsonPath() { return exeDir() / "builds.json"; }
    std::filesystem::path OffsetsRoot() { return exeDir() / "offsets"; }

    std::filesystem::path VersionsRoot() {
        wchar_t buf[MAX_PATH]{};
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH)) return {};
        return std::filesystem::path(buf) / "Cosmic" / "versions";
    }

    std::filesystem::path RobloxVersionsRoot() {
        wchar_t buf[MAX_PATH]{};
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH)) return {};
        return std::filesystem::path(buf) / "Roblox" / "Versions";
    }

    std::vector<Entry> Load() {
        std::vector<Entry> out;

        const std::string raw = readAll(JsonPath());
        if (raw.empty()) return out;

        size_t pos = 0;
        while ((pos = raw.find("\"tag\"", pos)) != std::string::npos) {
            const auto q1 = raw.find('"', raw.find(':', pos));
            const auto q2 = q1 == std::string::npos ? std::string::npos : raw.find('"', q1 + 1);
            if (q2 == std::string::npos) break;

            const std::string tag = raw.substr(q1 + 1, q2 - q1 - 1);
            pos = q2;
            if (!isTag(tag)) continue;

            Entry e;
            e.tag = tag;

            if (const auto a = raw.find("\"added\"", pos); a != std::string::npos) {
                const auto c = raw.find(':', a);
                if (c != std::string::npos) {
                    size_t v = c + 1;
                    while (v < raw.size() && (raw[v] == ' ' || raw[v] == '\t')) ++v;
                    try { e.added = std::stoll(raw.substr(v, 20)); }
                    catch (...) { e.added = 0; }
                }
            }

            bool dup = false;
            for (auto& x : out) if (x.tag == e.tag) { dup = true; break; }
            if (!dup) out.push_back(e);
        }

        std::stable_sort(out.begin(), out.end(),
            [](const Entry& a, const Entry& b) { return a.added > b.added; });
        return out;
    }

    void Save(const std::vector<Entry>& entries) {
        std::string s = "{\n  \"builds\": [\n";

        for (size_t i = 0; i < entries.size(); ++i) {
            s += "    { \"tag\": \"" + entries[i].tag + "\", \"added\": " +
                std::to_string(entries[i].added) + " }";
            if (i + 1 < entries.size()) s += ",";
            s += "\n";
        }

        s += "  ]\n}\n";
        writeAll(JsonPath(), s);
    }

    bool Touch(const std::string& tag) {
        if (!isTag(tag)) return false;

        auto e = Load();
        const long long now = static_cast<long long>(std::time(nullptr));

        bool found = false;
        for (auto& x : e) {
            if (x.tag != tag) continue;
            x.added = now;
            found = true;
            break;
        }
        if (!found) e.push_back({ tag, now });

        std::stable_sort(e.begin(), e.end(),
            [](const Entry& a, const Entry& b) { return a.added > b.added; });

        Save(e);
        return true;
    }

    size_t Count() { return Load().size(); }

    int Trim(size_t keep, const std::string& protect) {
        auto e = Load();
        if (e.size() <= keep) return 0;

        std::vector<Entry> kept;

        for (auto& x : e)
            if (x.tag == protect && kept.size() < keep) { kept.push_back(x); break; }

        for (auto& x : e) {
            if (kept.size() >= keep) break;
            bool dup = false;
            for (auto& k : kept) if (k.tag == x.tag) { dup = true; break; }
            if (!dup) kept.push_back(x);
        }

        int removed = 0;
        for (auto& x : e) {
            bool keepIt = false;
            for (auto& k : kept) if (k.tag == x.tag) { keepIt = true; break; }
            if (keepIt) continue;

            std::error_code ec;
            std::filesystem::remove_all(OffsetsRoot() / x.tag, ec);
            std::filesystem::remove_all(VersionsRoot() / x.tag, ec);
            std::filesystem::remove_all(RobloxVersionsRoot() / x.tag, ec);
            printf("[builds] evicted %s\n", x.tag.c_str());
            ++removed;
        }

        Save(kept);
        return removed;
    }

}