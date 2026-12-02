#include "downgrade.h"
#include "../../sdk/builds.h"

#include <windows.h>
#include <urlmon.h>
#include <filesystem>
#include <string>
#pragma comment(lib, "urlmon.lib")

namespace {

    bool download(const std::wstring& url, const std::wstring& out) {
        DeleteFileW(out.c_str());
        const HRESULT hr = URLDownloadToFileW(nullptr, url.c_str(), out.c_str(), 0, nullptr);
        return SUCCEEDED(hr) && std::filesystem::exists(out);
    }

}

namespace Downgrade {

    std::filesystem::path InstallDir(const std::string& tag) {
        return Builds::VersionsRoot() / tag;
    }

    // A build Roblox already installed and left on disk. Cheaper than downloading.
    std::filesystem::path LocalBuild(const std::string& tag) {
        std::error_code ec;
        const auto p = Builds::RobloxVersionsRoot() / tag / "RobloxPlayerBeta.exe";
        return std::filesystem::exists(p, ec) ? p : std::filesystem::path();
    }

    bool Available(const std::string& tag) {
        if (!LocalBuild(tag).empty()) return true;
        std::error_code ec;
        return std::filesystem::exists(InstallDir(tag) / "RobloxPlayerBeta.exe", ec);
    }

    bool Install(const std::string& tag, std::filesystem::path& exeOut) {
        if (auto local = LocalBuild(tag); !local.empty()) {
            printf("[downgrade] %s already installed, using it\n", tag.c_str());
            exeOut = local;
            return true;
        }

        const auto root = InstallDir(tag);
        exeOut = root / "RobloxPlayerBeta.exe";

        std::error_code ec;
        if (std::filesystem::exists(exeOut, ec)) {
            printf("[downgrade] %s already on disk, no download\n", tag.c_str());
            return true;
        }

        // a previous attempt may have left a half-extracted folder
        std::filesystem::remove_all(root, ec);
        std::filesystem::create_directories(root, ec);
        if (ec) return false;

        const auto zip = root / (tag + ".zip");
        const std::wstring url = L"https://setup.rbxcdn.com/" +
            std::wstring(tag.begin(), tag.end()) + L"-RobloxPlayer.zip";

        printf("[downgrade] downloading %s\n", tag.c_str());
        if (!download(url, zip.wstring())) {
            printf("[downgrade] download failed\n");
            std::filesystem::remove_all(root, ec);
            return false;
        }

        printf("[downgrade] extracting\n");
        const std::wstring cmd = L"tar -xf \"" + zip.wstring() + L"\" -C \"" + root.wstring() + L"\"";
        _wsystem(cmd.c_str());
        std::filesystem::remove(zip, ec);

        if (!std::filesystem::exists(exeOut, ec)) {
            printf("[downgrade] extract produced no exe\n");
            std::filesystem::remove_all(root, ec);
            return false;
        }

        return true;
    }

    bool Launch(const std::filesystem::path& exe) {
        STARTUPINFOW si{ sizeof(si) };
        PROCESS_INFORMATION pi{};

        std::wstring cmd = L"\"" + exe.wstring() + L"\"";
        const auto dir = exe.parent_path();

        if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0,
            nullptr, dir.c_str(), &si, &pi))
            return false;

        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }

    bool RobloxRunning() { return FindWindowW(nullptr, L"Roblox") != nullptr; }

    void KillRoblox() {
        _wsystem(L"taskkill /F /IM RobloxPlayerBeta.exe >nul 2>&1");
        for (int i = 0; i < 40 && RobloxRunning(); ++i) Sleep(250);
        Sleep(1500);
    }

}