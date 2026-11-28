#pragma once
#include <string>

namespace Auth {
    struct Entry { const char* user; const char* pass; };

    inline const Entry entries[] = {
        { "feather", "feather" },
        { "test", "test" },
    };

    inline bool Check(const std::string& user, const std::string& pass) {
        if (user.empty() || pass.empty()) return false;
        for (const auto& e : entries) if (user == e.user && pass == e.pass) return true;
        return false;
    }

    inline const char* ErrorText() { return "Incorrect username or password."; }
}