#pragma once
#include <string>
#include <filesystem>

namespace Downgrade {
    std::filesystem::path InstallDir(const std::string& tag);
    std::filesystem::path LocalBuild(const std::string& tag);

    bool Available(const std::string& tag);
    bool Install(const std::string& tag, std::filesystem::path& exeOut);
    bool Launch(const std::filesystem::path& exe);

    void KillRoblox();
    bool RobloxRunning();
}