#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <fstream>
#include <cctype>

namespace Whitelist
{
    inline std::vector<std::string> names;
    inline bool ignore = true;

    inline std::wstring Dir()
    {
        wchar_t buf[MAX_PATH]{};
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH)) return {};
        std::wstring d(buf);
        d += L"\\Cosmic";
        CreateDirectoryW(d.c_str(), nullptr);
        return d;
    }

    inline std::wstring Path()
    {
        const std::wstring d = Dir();
        return d.empty() ? std::wstring() : d + L"\\whitelist.txt";
    }

    inline std::string Lower(const std::string& s)
    {
        std::string o = s;
        for (auto& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return o;
    }

    inline void Save()
    {
        const std::wstring p = Path();
        if (p.empty()) return;
        std::ofstream f(p);
        if (!f) return;
        for (auto& e : names) f << e << '\n';
    }

    inline void Load()
    {
        names.clear();
        const std::wstring p = Path();
        if (p.empty()) return;
        std::ifstream f(p);
        if (!f) return;
        std::string line;
        while (std::getline(f, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (!line.empty()) names.push_back(Lower(line));
        }
    }

    inline bool Contains(const char* name)
    {
        if (!name || !*name) return false;
        const std::string n = Lower(name);
        for (auto& e : names) if (e == n) return true;
        return false;
    }

    inline bool Contains(const std::string& s) { return Contains(s.c_str()); }

    inline void Add(const char* name)
    {
        if (!name || !*name) return;
        const std::string n = Lower(name);
        if (Contains(n.c_str())) return;
        names.push_back(n);
        Save();
    }

    inline void Remove(size_t i)
    {
        if (i >= names.size()) return;
        names.erase(names.begin() + static_cast<ptrdiff_t>(i));
        Save();
    }
}