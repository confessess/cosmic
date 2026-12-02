#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace Offsets {
    struct Build { std::string tag; std::string when; std::vector<std::string> urls; };
    struct Entry { const char* name; uintptr_t* ptr; };

    inline std::string InstalledVersion;
    inline std::string AppliedVersion;
    inline bool RolledBack = false;
    inline int ResolvedFields = 0;
    inline std::vector<std::string> ResolvedNames;
    inline std::vector<std::string> MissingFields;

    const std::vector<Entry>& Registry();

    std::vector<Build> CollectVersions();
    int ApplyLocalDump(const std::string& dir, std::string& reason);
    int RefreshFromRemote(const std::string& clientVersion, const std::vector<Build>& builds,
        std::string& reason, bool allowFallback = true, int64_t clientBuildTime = 0);

    bool CacheResolved(const std::string& tag);
}