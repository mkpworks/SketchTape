#include "Updates.h"
#include <cctype>
#include <sstream>
#include <vector>

namespace sketch {
namespace {

std::string jsonString(const std::string &source, const char *key) {
    const std::string needle = std::string("\"") + key + "\"";
    auto pos = source.find(needle);
    if (pos == std::string::npos)
        return {};
    pos = source.find(':', pos + needle.size());
    if (pos == std::string::npos)
        return {};
    pos = source.find_first_not_of(" \t\n\r", pos + 1);
    if (pos == std::string::npos || source[pos] != '"')
        return {};
    ++pos;
    std::string out;
    while (pos < source.size() && source[pos] != '"') {
        if (source[pos] == '\\' && pos + 1 < source.size()) {
            out.push_back(source[pos + 1]);
            pos += 2;
            continue;
        }
        out.push_back(source[pos++]);
    }
    return out;
}

std::vector<int> parts(const std::string &version) {
    std::vector<int> out;
    int value = 0;
    bool inNumber = false;
    for (char c : version) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            value = value * 10 + (c - '0');
            inNumber = true;
        } else if (c == '.' && inNumber) {
            out.push_back(value);
            value = 0;
            inNumber = false;
        } else if (c == '.') {
            out.push_back(0);
        }
    }
    if (inNumber)
        out.push_back(value);
    while (out.size() < 3)
        out.push_back(0);
    return out;
}

} // namespace

bool versionIsNewer(const std::string &candidate, const std::string &current) {
    const auto a = parts(candidate);
    const auto b = parts(current);
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        if (a[i] > b[i])
            return true;
        if (a[i] < b[i])
            return false;
    }
    return a.size() > b.size();
}

std::optional<UpdateManifest> parseUpdateManifest(const std::string &json, std::string &error) {
    UpdateManifest manifest;
    manifest.version = jsonString(json, "version");
    manifest.minimumMacOS = jsonString(json, "minimumMacOS");
    manifest.releaseNotes = jsonString(json, "releaseNotes");
    manifest.downloadUrl = jsonString(json, "downloadUrl");
    manifest.publicationDate = jsonString(json, "publicationDate");
    manifest.sha256 = jsonString(json, "sha256");
    if (manifest.version.empty() || manifest.downloadUrl.empty()) {
        error = "Update manifest is missing version or downloadUrl.";
        return std::nullopt;
    }
    if (manifest.downloadUrl.rfind("https://", 0) != 0) {
        error = "Update download URL must use HTTPS.";
        return std::nullopt;
    }
    return manifest;
}

UpdateCheckResult evaluateUpdate(const std::string &currentVersion, const std::string &json) {
    UpdateCheckResult result;
    std::string error;
    auto manifest = parseUpdateManifest(json, error);
    if (!manifest) {
        result.offlineOrError = true;
        result.message = error;
        return result;
    }
    result.manifest = *manifest;
    if (versionIsNewer(manifest->version, currentVersion)) {
        result.updateAvailable = true;
        result.message = "SketchTape " + manifest->version + " is available.";
    } else {
        result.message = "SketchTape is up to date.";
    }
    return result;
}

} // namespace sketch
