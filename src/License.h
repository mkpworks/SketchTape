#pragma once
#include "Features.h"
#include <functional>
#include <mutex>
#include <optional>
#include <string>

namespace sketch {

enum class LicenseStatus : uint8_t {
    Free = 0,
    ProActivated = 1,
    ProValidationPending = 2,
    ProValidationError = 3,
    ProRevoked = 4,
};

struct LicenseConfig {
    std::string gumroadProductId;
    std::string freeProductUrl;
    std::string proProductUrl;
    std::string verifyEndpoint = "https://api.gumroad.com/v2/licenses/verify";
    std::string supportUrl;
    std::string updateManifestUrl;
};

struct LicenseRecord {
    LicenseStatus status = LicenseStatus::Free;
    std::string key;
    std::string productId;
    std::string provider; // "gumroad" or "serial"
    std::string lastVerifiedUTC;
    std::string message;
};

struct VerifyResult {
    bool ok = false;
    bool networkError = false;
    bool refunded = false;
    bool chargeback = false;
    std::string message;
    std::string productId;
};

using HttpPoster = std::function<std::string(const std::string &url, const std::string &body,
                                             std::string &error)>;

class LicenseProvider {
  public:
    virtual ~LicenseProvider() = default;
    virtual const char *name() const = 0;
    virtual VerifyResult verify(const std::string &key, const LicenseConfig &config,
                                HttpPoster poster) = 0;
};

class GumroadProvider final : public LicenseProvider {
  public:
    const char *name() const override { return "gumroad"; }
    VerifyResult verify(const std::string &key, const LicenseConfig &config,
                        HttpPoster poster) override;
};

class SerialProvider final : public LicenseProvider {
  public:
    const char *name() const override { return "serial"; }
    VerifyResult verify(const std::string &key, const LicenseConfig &config,
                        HttpPoster poster) override;
};

class LicenseManager {
    mutable std::mutex mutex;
    LicenseConfig config;
    LicenseRecord record;
    HttpPoster poster;
    GumroadProvider gumroad;
    SerialProvider serial;

    LicenseManager();
    void applyRecordLocked();
    bool loadLocked();
    bool saveLocked() const;
    std::string supportDirectory() const;
    std::string recordPath() const;
    std::string configPath() const;

  public:
    static LicenseManager &shared();
    void setHttpPoster(HttpPoster value);
    void reload();
    LicenseConfig getConfig() const;
    LicenseRecord getRecord() const;
    LicenseStatus getStatus() const;
    Edition getLicensedEdition() const;
    std::string statusMessage() const;

    // Network work. Call from UI or background threads, never from the audio callback.
    VerifyResult activate(const std::string &key);
    VerifyResult revalidate();
    void deactivate();
};

LicenseConfig loadLicenseConfigExample();

} // namespace sketch
