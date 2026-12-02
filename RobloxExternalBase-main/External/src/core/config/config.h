#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <string>
#include <vector>
#include <cstdlib>
#include <cstdint>

#include "../profiles/profiles.h"

#pragma comment(lib, "crypt32.lib")

namespace Config
{
    inline constexpr int kSchema = 3;

    struct Data
    {
        int         schema = kSchema;
        std::string profile = "universal";
        uint32_t    features = 0;
        float       maxDistance = 0.0f;
        float       fov = 0.0f;

        std::string user;
        std::string pass;

        bool attachOnLaunch = true;
        bool streamProof = false;
        bool consoleOpen = false;
        bool closeOnLaunch = true;

        bool autoOffsets = true;
        bool autoDowngrade = true;

        bool armed = false;
    };

    inline Data* g_live = nullptr;
    inline Data* Live() { return g_live; }

    inline std::string B64(const BYTE* d, DWORD n)
    {
        static const char* k =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

        std::string out;
        out.reserve(((n + 2) / 3) * 4);

        for (DWORD i = 0; i < n; i += 3)
        {
            const DWORD a = d[i];
            const DWORD b = (i + 1 < n) ? d[i + 1] : 0;
            const DWORD c = (i + 2 < n) ? d[i + 2] : 0;
            const DWORD t = (a << 16) | (b << 8) | c;

            out += k[(t >> 18) & 0x3F];
            out += k[(t >> 12) & 0x3F];
            out += (i + 1 < n) ? k[(t >> 6) & 0x3F] : '=';
            out += (i + 2 < n) ? k[t & 0x3F] : '=';
        }
        return out;
    }

    inline bool UnB64(const std::string& s, std::vector<BYTE>& out)
    {
        auto val = [](char ch) -> int {
            if (ch >= 'A' && ch <= 'Z') return ch - 'A';
            if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
            if (ch >= '0' && ch <= '9') return ch - '0' + 52;
            if (ch == '+') return 62;
            if (ch == '/') return 63;
            return -1;
            };

        int buf = 0, bits = 0;
        for (char ch : s)
        {
            if (ch == '=') break;
            const int v = val(ch);
            if (v < 0) continue;

            buf = (buf << 6) | v;
            bits += 6;
            if (bits >= 8)
            {
                bits -= 8;
                out.push_back(BYTE((buf >> bits) & 0xFF));
            }
        }
        return !out.empty();
    }

    inline std::string Protect(const std::string& plain)
    {
        if (plain.empty()) return std::string();

        DATA_BLOB in{ DWORD(plain.size()), (BYTE*)plain.data() };
        DATA_BLOB out{};

        if (!CryptProtectData(&in, L"cosmic", nullptr, nullptr, nullptr,
            CRYPTPROTECT_UI_FORBIDDEN, &out))
            return std::string();

        std::string s = B64(out.pbData, out.cbData);
        LocalFree(out.pbData);
        return s;
    }

    inline bool Unprotect(const std::string& b64, std::string& out)
    {
        std::vector<BYTE> raw;
        if (!UnB64(b64, raw)) return false;

        DATA_BLOB in{ DWORD(raw.size()), raw.data() };
        DATA_BLOB dec{};

        if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
            CRYPTPROTECT_UI_FORBIDDEN, &dec))
            return false;

        out.assign(reinterpret_cast<char*>(dec.pbData), dec.cbData);
        LocalFree(dec.pbData);
        return true;
    }

    inline std::wstring Dir()
    {
        wchar_t buf[MAX_PATH] = {};
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH)) return std::wstring();
        std::wstring d(buf);
        d += L"\\Cosmic";
        return d;
    }

    inline std::wstring Path()
    {
        const std::wstring d = Dir();
        return d.empty() ? std::wstring() : d + L"\\config.json";
    }

    inline void EnsureDir()
    {
        const std::wstring d = Dir();
        if (!d.empty()) CreateDirectoryW(d.c_str(), nullptr);
    }

    inline bool ReadAll(const std::wstring& p, std::string& out)
    {
        HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;

        char buf[2048];
        DWORD got = 0;
        while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0)
            out.append(buf, got);

        CloseHandle(h);
        return !out.empty();
    }

    inline bool WriteAll(const std::wstring& p, const std::string& in)
    {
        HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;

        DWORD put = 0;
        const bool ok = WriteFile(h, in.data(), DWORD(in.size()), &put, nullptr) != 0;
        CloseHandle(h);
        return ok && put == in.size();
    }

    inline const char* ValueAt(const std::string& src, const char* key, size_t& pos)
    {
        const std::string needle = std::string("\"") + key + "\"";
        size_t k = src.find(needle);
        if (k == std::string::npos) return nullptr;

        size_t c = src.find(':', k + needle.size());
        if (c == std::string::npos) return nullptr;

        size_t v = c + 1;
        while (v < src.size() && (src[v] == ' ' || src[v] == '\t' || src[v] == '\n' || src[v] == '\r'))
            ++v;

        pos = v;
        return src.c_str() + v;
    }

    inline bool Str(const std::string& src, const char* key, std::string& out)
    {
        size_t p = 0;
        const char* v = ValueAt(src, key, p);
        if (!v || *v != '"') return false;

        const size_t end = src.find('"', p + 1);
        if (end == std::string::npos) return false;

        out = src.substr(p + 1, end - p - 1);
        return true;
    }

    inline bool Num(const std::string& src, const char* key, float& out)
    {
        size_t p = 0;
        const char* v = ValueAt(src, key, p);
        if (!v) return false;

        char* stop = nullptr;
        const double d = std::strtod(v, &stop);
        if (stop == v) return false;

        out = float(d);
        return true;
    }

    inline bool Flag(const std::string& src, const char* key, bool& out)
    {
        size_t p = 0;
        const char* v = ValueAt(src, key, p);
        if (!v) return false;

        if (src.compare(p, 4, "true") == 0) { out = true; return true; }
        if (src.compare(p, 5, "false") == 0) { out = false; return true; }
        return false;
    }

    inline void Defaults(Data& d)
    {
        d = Data();
    }

    inline bool Load(Data& out)
    {
        Defaults(out);

        const std::wstring p = Path();
        if (p.empty()) return false;

        std::string raw;
        if (!ReadAll(p, raw)) return false;

        float schemaF = 0.0f;
        if (!Num(raw, "schema", schemaF) || int(schemaF) != kSchema) return false;

        std::string id;
        if (Str(raw, "profile", id))
            if (auto* pr = Profiles::ById(id.c_str())) out.profile = pr->id;

        Str(raw, "user", out.user);
        Str(raw, "pass", out.pass);

        float f = 0.0f;
        if (Num(raw, "features", f)) out.features = uint32_t(f);
        if (Num(raw, "maxDistance", f)) out.maxDistance = f;
        if (Num(raw, "fov", f)) out.fov = f;

        Flag(raw, "attachOnLaunch", out.attachOnLaunch);
        Flag(raw, "streamProof", out.streamProof);
        Flag(raw, "consoleOpen", out.consoleOpen);
        Flag(raw, "closeOnLaunch", out.closeOnLaunch);
        Flag(raw, "autoOffsets", out.autoOffsets);
        Flag(raw, "autoDowngrade", out.autoDowngrade);

        return true;
    }

    inline void Save(const Data& d)
    {
        const std::wstring p = Path();
        if (p.empty()) return;

        EnsureDir();

        char num[64];
        std::string s = "{\n";
        s += "  \"schema\": " + std::to_string(kSchema) + ",\n";
        s += "  \"profile\": \"" + d.profile + "\",\n";
        s += "  \"user\": \"" + d.user + "\",\n";
        s += "  \"pass\": \"" + d.pass + "\",\n";

        std::snprintf(num, sizeof(num), "%.4f", float(d.features));
        s += std::string("  \"features\": ") + num + ",\n";

        std::snprintf(num, sizeof(num), "%.1f", d.maxDistance);
        s += std::string("  \"maxDistance\": ") + num + ",\n";

        std::snprintf(num, sizeof(num), "%.1f", d.fov);
        s += std::string("  \"fov\": ") + num + ",\n";

        s += std::string("  \"attachOnLaunch\": ") + (d.attachOnLaunch ? "true" : "false") + ",\n";
        s += std::string("  \"streamProof\": ") + (d.streamProof ? "true" : "false") + ",\n";
        s += std::string("  \"consoleOpen\": ") + (d.consoleOpen ? "true" : "false") + ",\n";
        s += std::string("  \"closeOnLaunch\": ") + (d.closeOnLaunch ? "true" : "false") + ",\n";
        s += std::string("  \"autoOffsets\": ") + (d.autoOffsets ? "true" : "false") + ",\n";
        s += std::string("  \"autoDowngrade\": ") + (d.autoDowngrade ? "true" : "false") + ",\n";
        s += std::string("  \"armed\": ") + (d.armed ? "true" : "false") + "\n";
        s += "}\n";

        WriteAll(p, s);
    }

    inline void Persist()
    {
        if (g_live) Save(*g_live);
    }
}