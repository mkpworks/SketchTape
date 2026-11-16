#include "License.h"
#include "Brand.h"
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace sketch {
namespace {

std::string trim(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\n' || s.front() == '\r'))
        s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n' || s.back() == '\r'))
        s.pop_back();
    return s;
}

std::string jsonString(const std::string &source, const char *key) {
    const std::string needle = std::string("\"") + key + "\"";
    auto pos = source.find(needle);
    if (pos == std::string::npos)
        return {};
    pos = source.find(':', pos + needle.size());
    if (pos == std::string::npos)
        return {};
    pos = source.find_first_not_of(" \t\n\r", pos + 1);
    if (pos == std::string::npos)
        return {};
    if (source[pos] == '"') {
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
    auto end = source.find_first_of(",}\n\r", pos);
    return trim(source.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
}

bool jsonBool(const std::string &source, const char *key, bool fallback = false) {
    auto value = jsonString(source, key);
    if (value.empty()) {
        const std::string needle = std::string("\"") + key + "\"";
        auto pos = source.find(needle);
        if (pos == std::string::npos)
            return fallback;
        pos = source.find(':', pos + needle.size());
        if (pos == std::string::npos)
            return fallback;
        pos = source.find_first_not_of(" \t\n\r", pos + 1);
        if (pos == std::string::npos)
            return fallback;
        if (source.compare(pos, 4, "true") == 0)
            return true;
        if (source.compare(pos, 5, "false") == 0)
            return false;
        return fallback;
    }
    return value == "true" || value == "1";
}

std::string urlEncode(const std::string &value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : value) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_' || c == '.' || c == '~')
            out.push_back(char(c));
        else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 15]);
        }
    }
    return out;
}

std::string defaultHttpPost(const std::string &url, const std::string &body, std::string &error) {
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / "sketchtape-license";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const auto bodyPath = dir / "body.txt";
    const auto responsePath = dir / "response.json";
    {
        std::ofstream out(bodyPath, std::ios::binary);
        out << body;
    }
    std::ostringstream cmd;
    cmd << "/usr/bin/curl -sS -X POST --data-binary @" << bodyPath.string() << " -H "
        << "'Content-Type: application/x-www-form-urlencoded' "
        << "'" << url << "' -o " << responsePath.string() << " -w '%{http_code}' 2>/dev/null";
    FILE *pipe = popen(cmd.str().c_str(), "r");
    if (!pipe) {
        error = "Could not start license verification.";
        return {};
    }
    char buffer[16]{};
    const auto read = fread(buffer, 1, sizeof(buffer) - 1, pipe);
    const int status = pclose(pipe);
    std::string code(buffer, read);
    if (status != 0 || code.empty() || code[0] != '2') {
        error = "License verification is unavailable (HTTP " + code + ").";
        return {};
    }
    std::ifstream in(responsePath);
    std::ostringstream response;
    response << in.rdbuf();
    return response.str();
}

LicenseConfig parseConfig(const std::string &text) {
    LicenseConfig config;
    config.gumroadProductId = jsonString(text, "gumroadProductId");
    config.freeProductUrl = jsonString(text, "freeProductUrl");
    config.proProductUrl = jsonString(text, "proProductUrl");
    auto endpoint = jsonString(text, "verifyEndpoint");
    if (!endpoint.empty())
        config.verifyEndpoint = endpoint;
    config.supportUrl = jsonString(text, "supportUrl");
    config.updateManifestUrl = jsonString(text, "updateManifestUrl");
    return config;
}

} // namespace

VerifyResult GumroadProvider::verify(const std::string &key, const LicenseConfig &config,
                                     HttpPoster poster) {
    VerifyResult result;
    if (config.gumroadProductId.empty()) {
        result.message = "Gumroad product id is not configured.";
        return result;
    }
    if (key.empty()) {
        result.message = "Enter a license key.";
        return result;
    }
    const std::string body = "product_id=" + urlEncode(config.gumroadProductId) +
                             "&license_key=" + urlEncode(key) + "&increment_uses_count=false";
    std::string error;
    const auto response = poster(config.verifyEndpoint, body, error);
    if (response.empty()) {
        result.networkError = true;
        result.message = error.empty() ? "Could not reach Gumroad." : error;
        return result;
    }
    const bool success = jsonBool(response, "success");
    result.refunded = jsonBool(response, "refunded") || jsonBool(jsonString(response, "purchase"), "refunded");
    result.chargeback = jsonBool(response, "chargebacked") ||
                        jsonBool(jsonString(response, "purchase"), "chargebacked") ||
                        jsonBool(response, "disputed") || jsonBool(jsonString(response, "purchase"), "disputed");
    result.productId = jsonString(response, "product_id");
    if (result.productId.empty())
        result.productId = jsonString(jsonString(response, "purchase"), "product_id");
    if (!success || result.refunded || result.chargeback) {
        result.message = result.refunded || result.chargeback ? "This license is no longer valid."
                                                              : "That license key was not accepted.";
        return result;
    }
    if (!result.productId.empty() && result.productId != config.gumroadProductId) {
        result.message = "That key belongs to a different product.";
        return result;
    }
    result.ok = true;
    result.productId = config.gumroadProductId;
    result.message = "SketchTape Pro is activated. Thank you for supporting TorusHead.";
    return result;
}

VerifyResult SerialProvider::verify(const std::string &key, const LicenseConfig &, HttpPoster) {
    VerifyResult result;
    (void)key;
    result.message = "Serial-number activation is not configured yet.";
    return result;
}

LicenseManager &LicenseManager::shared() {
    static LicenseManager manager;
    return manager;
}

LicenseManager::LicenseManager() {
    poster = defaultHttpPost;
    reload();
}

void LicenseManager::setHttpPoster(HttpPoster value) {
    std::lock_guard lock(mutex);
    poster = value ? std::move(value) : HttpPoster(defaultHttpPost);
}

std::string LicenseManager::supportDirectory() const {
    if (const char *overridePath = getenv("SKETCHTAPE_LICENSE_DIR"))
        if (overridePath[0] != '\0')
            return overridePath;
    const char *home = getenv("HOME");
    if (!home)
        return {};
    return std::string(home) + "/Library/Application Support/Sketch Tape";
}

std::string LicenseManager::recordPath() const { return supportDirectory() + "/license-v1.json"; }
std::string LicenseManager::configPath() const { return supportDirectory() + "/license-config.json"; }

void LicenseManager::applyRecordLocked() {
    Edition edition = Edition::Free;
    if (record.status == LicenseStatus::ProActivated)
        edition = Edition::Pro;
    FeatureManager::shared().setEdition(edition);
}

bool LicenseManager::loadLocked() {
    config = {};
    record = {};
    if (std::ifstream in(configPath()); in) {
        std::ostringstream text;
        text << in.rdbuf();
        config = parseConfig(text.str());
    }
    if (std::ifstream in(recordPath()); in) {
        std::ostringstream text;
        text << in.rdbuf();
        const auto body = text.str();
        record.key = jsonString(body, "key");
        record.productId = jsonString(body, "productId");
        record.provider = jsonString(body, "provider");
        record.lastVerifiedUTC = jsonString(body, "lastVerifiedUTC");
        record.message = jsonString(body, "message");
        const auto status = jsonString(body, "status");
        if (status == "pro")
            record.status = LicenseStatus::ProActivated;
        else if (status == "pending")
            record.status = LicenseStatus::ProValidationPending;
        else if (status == "error")
            record.status = LicenseStatus::ProValidationError;
        else if (status == "revoked")
            record.status = LicenseStatus::ProRevoked;
        else
            record.status = LicenseStatus::Free;
    }
    applyRecordLocked();
    return true;
}

bool LicenseManager::saveLocked() const {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(supportDirectory(), ec);
    std::ofstream out(recordPath(), std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    const char *status = "free";
    switch (record.status) {
    case LicenseStatus::ProActivated:
        status = "pro";
        break;
    case LicenseStatus::ProValidationPending:
        status = "pending";
        break;
    case LicenseStatus::ProValidationError:
        status = "error";
        break;
    case LicenseStatus::ProRevoked:
        status = "revoked";
        break;
    case LicenseStatus::Free:
        status = "free";
        break;
    }
    out << "{\n"
        << "  \"status\": \"" << status << "\",\n"
        << "  \"key\": \"" << record.key << "\",\n"
        << "  \"productId\": \"" << record.productId << "\",\n"
        << "  \"provider\": \"" << record.provider << "\",\n"
        << "  \"lastVerifiedUTC\": \"" << record.lastVerifiedUTC << "\",\n"
        << "  \"message\": \"" << record.message << "\"\n"
        << "}\n";
    out.close();
#if defined(__APPLE__)
    chmod(recordPath().c_str(), 0600);
#endif
    return true;
}

void LicenseManager::reload() {
    std::lock_guard lock(mutex);
    loadLocked();
}

LicenseConfig LicenseManager::getConfig() const {
    std::lock_guard lock(mutex);
    return config;
}

LicenseRecord LicenseManager::getRecord() const {
    std::lock_guard lock(mutex);
    return record;
}

LicenseStatus LicenseManager::getStatus() const {
    std::lock_guard lock(mutex);
    return record.status;
}

Edition LicenseManager::getLicensedEdition() const {
    return getStatus() == LicenseStatus::ProActivated ? Edition::Pro : Edition::Free;
}

std::string LicenseManager::statusMessage() const {
    std::lock_guard lock(mutex);
    if (!record.message.empty())
        return record.message;
    switch (record.status) {
    case LicenseStatus::ProActivated:
        return "SketchTape Pro is activated. Thank you for supporting TorusHead.";
    case LicenseStatus::ProValidationPending:
        return "Pro activation is pending verification.";
    case LicenseStatus::ProValidationError:
        return "The last license check reported an error.";
    case LicenseStatus::ProRevoked:
        return "This Pro license is no longer valid.";
    case LicenseStatus::Free:
        return "You're using SketchTape Free. Upgrade to Pro to unlock additional features.";
    }
    return {};
}

VerifyResult LicenseManager::activate(const std::string &key) {
    LicenseConfig localConfig;
    HttpPoster localPoster;
    {
        std::lock_guard lock(mutex);
        localConfig = config;
        localPoster = poster;
        record.status = LicenseStatus::ProValidationPending;
        record.message = "Checking license…";
        saveLocked();
        applyRecordLocked();
    }
    auto result = gumroad.verify(key, localConfig, localPoster);
    if (!result.ok && result.message.find("not configured") != std::string::npos)
        result = serial.verify(key, localConfig, localPoster);
    std::lock_guard lock(mutex);
    if (result.ok) {
        record.status = LicenseStatus::ProActivated;
        record.key = key;
        record.productId = result.productId.empty() ? localConfig.gumroadProductId : result.productId;
        record.provider = gumroad.name();
        record.message = result.message;
        char stamp[64]{};
        time_t now = time(nullptr);
        strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", gmtime(&now));
        record.lastVerifiedUTC = stamp;
    } else if (result.networkError) {
        record.status = record.key == key && !record.key.empty() &&
                                record.status == LicenseStatus::ProActivated
                            ? LicenseStatus::ProActivated
                            : LicenseStatus::ProValidationError;
        record.message = result.message;
    } else if (result.refunded || result.chargeback) {
        record.status = LicenseStatus::ProRevoked;
        record.message = result.message;
    } else {
        record.status = LicenseStatus::ProValidationError;
        record.message = result.message;
    }
    saveLocked();
    applyRecordLocked();
    return result;
}

VerifyResult LicenseManager::revalidate() {
    std::string key;
    {
        std::lock_guard lock(mutex);
        key = record.key;
        if (key.empty()) {
            VerifyResult result;
            result.message = "No license key is stored.";
            return result;
        }
    }
    return activate(key);
}

void LicenseManager::deactivate() {
    std::lock_guard lock(mutex);
    record = {};
    record.message = "You're using SketchTape Free. Upgrade to Pro to unlock additional features.";
    saveLocked();
    applyRecordLocked();
}

LicenseConfig loadLicenseConfigExample() {
    LicenseConfig config;
    config.verifyEndpoint = "https://api.gumroad.com/v2/licenses/verify";
    return config;
}

} // namespace sketch
