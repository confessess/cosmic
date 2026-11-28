#pragma once
#include <string>
#include <vector>

namespace Offsets {
    struct Build { std::string tag; std::string when; std::vector<std::string> urls; };

    inline std::string AppliedSource;
    inline std::string AppliedVersion;
    inline int ResolvedFields = 0;
    inline std::vector<std::string> MissingFields;

    std::vector<Build> CollectVersions();
    int RefreshFromRemote(const std::string& v, const std::vector<Build>&, std::string& reason);
}