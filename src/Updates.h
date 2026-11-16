#pragma once
#include <optional>
#include <string>

namespace sketch {

struct UpdateManifest {
    std::string version;
    std::string minimumMacOS;
    std::string releaseNotes;
    std::string downloadUrl;
    std::string publicationDate;
    std::string sha256;
};

struct UpdateCheckResult {
    bool updateAvailable = false;
    bool offlineOrError = false;
    std::string message;
    UpdateManifest manifest;
};

bool versionIsNewer(const std::string &candidate, const std::string &current);
std::optional<UpdateManifest> parseUpdateManifest(const std::string &json, std::string &error);
UpdateCheckResult evaluateUpdate(const std::string &currentVersion, const std::string &json);

} // namespace sketch
