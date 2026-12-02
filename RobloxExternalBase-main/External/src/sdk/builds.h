#pragma once
#include <string>
#include <vector>
#include <filesystem>

namespace Builds {
    struct Entry { std::string tag; long long added = 0; };

    std::filesystem::path JsonPath();
    std::filesystem::path OffsetsRoot();
    std::filesystem::path VersionsRoot();
    std::filesystem::path RobloxVersionsRoot();

    std::vector<Entry> Load();
    void Save(const std::vector<Entry>& entries);

    bool Touch(const std::string& tag);
    size_t Count();

    // Keeps at most `keep` entries, never removing `protect`.
    // Deletes the offsets folder and both client folders of anything evicted.
    int Trim(size_t keep, const std::string& protect);
}