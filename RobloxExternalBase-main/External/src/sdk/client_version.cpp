#include "client_version.h"
#include <windows.h>
#include <tlhelp32.h>
#include <shlobj.h>
#include <cwchar>
#include <filesystem>

namespace {

    DWORD findPid(const wchar_t* exe) {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return 0;
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        DWORD pid = 0;
        if (Process32FirstW(snap, &pe))
            do {
                if (_wcsicmp(pe.szExeFile, exe) == 0) { pid = pe.th32ProcessID; break; }
            } while (Process32NextW(snap, &pe));
        CloseHandle(snap);
        return pid;
    }

    std::string fromFolderScan() {
        PWSTR raw = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw))) return {};
        std::filesystem::path versions = std::filesystem::path(raw) / "Roblox" / "Versions";
        CoTaskMemFree(raw);

        std::string newest;
        std::filesystem::file_time_type newestTime{};
        std::error_code ec;
        for (auto& d : std::filesystem::directory_iterator(versions, ec)) {
            const auto name = d.path().filename().string();
            if (name.rfind("version-", 0) != 0) continue;
            std::error_code tec;
            const auto t = std::filesystem::last_write_time(d.path(), tec);
            if (tec) continue;
            if (newest.empty() || t > newestTime) { newest = name; newestTime = t; }
        }
        return newest;
    }

} // namespace

std::string GetInstalledClientVersion() {
    // Exact: the folder the running client was actually launched from.
    if (const DWORD pid = findPid(L"RobloxPlayerBeta.exe")) {
        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t buf[MAX_PATH];
            DWORD len = MAX_PATH;
            if (QueryFullProcessImageNameW(h, 0, buf, &len)) {
                const auto parent = std::filesystem::path(buf).parent_path().filename().string();
                if (parent.rfind("version-", 0) == 0) {
                    CloseHandle(h);
                    return parent;
                }
            }
            CloseHandle(h);
        }
    }
    return fromFolderScan();
}