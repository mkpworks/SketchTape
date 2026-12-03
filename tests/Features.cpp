#include "Brand.h"
#include "Features.h"
#include "License.h"
#include "Playback.h"
#include "Updates.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>

using namespace sketch;

static int failures = 0;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << "\n";                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static void testBrand() {
    CHECK(std::string(brand::productName) == "SketchTape");
    CHECK(std::string(brand::publisherName) == "TorusHead");
    CHECK(std::string(brand::version) == "0.5.0");
}

static void testFeatureRegistry() {
    std::set<uint64_t> bits;
    std::set<std::string> ids;
    for (const auto &info : kFeatureRegistry) {
        CHECK(bits.insert(uint64_t(info.feature)).second);
        CHECK(ids.insert(info.id).second);
        CHECK((kProFeatures & uint64_t(info.feature)) != 0);
        if (uint64_t(info.feature) & kProOnlyFeatures)
            CHECK((kFreeFeatures & uint64_t(info.feature)) == 0);
        else
            CHECK((kFreeFeatures & uint64_t(info.feature)) != 0);
    }
    CHECK((kProFeatures & kFreeFeatures) == kFreeFeatures);
    CHECK((kProOnlyFeatures & uint64_t(Feature::VideoCapture)) != 0);
    CHECK((kFreeFeatures & uint64_t(Feature::VideoCapture)) == 0);
}

static void testVideoCaptureEntitlement() {
    auto &features = FeatureManager::shared();
    features.setOverride(EditionOverride::Free);
    features.setEdition(Edition::Free);
    CHECK(!features.hasFeature(Feature::VideoCapture));
    features.setOverride(EditionOverride::Pro);
    features.setEdition(Edition::Pro);
    CHECK(features.hasFeature(Feature::VideoCapture));
    features.setOverride(EditionOverride::None);
}

static void testDevelopmentMode() {
    auto &features = FeatureManager::shared();
    features.setOverride(EditionOverride::None);
    features.setEdition(Edition::Free);
#if defined(SKETCHTAPE_DEVELOPMENT)
    CHECK(features.hasFeature(Feature::Images));
    CHECK(features.hasFeature(Feature::WavPackArchive));
    features.setOverride(EditionOverride::Free);
    CHECK(features.hasFeature(Feature::Recording));
    features.setOverride(EditionOverride::Pro);
    CHECK(features.isPro() || features.getOverride() == EditionOverride::Pro);
    features.setOverride(EditionOverride::None);
#endif
}

static void testGumroadMock() {
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / "sketchtape-feature-tests";
    fs::create_directories(dir);
    setenv("SKETCHTAPE_LICENSE_DIR", dir.string().c_str(), 1);
    std::ofstream(dir / "license-config.json") << R"({
  "gumroadProductId": "prod",
  "verifyEndpoint": "https://api.gumroad.com/v2/licenses/verify"
})";
    std::ofstream(dir / "license-v1.json")
        << R"({"status":"free","key":"","productId":"","provider":"","lastVerifiedUTC":"","message":""})";

    LicenseManager::shared().setHttpPoster([](const std::string &url, const std::string &body, std::string &error) {
        CHECK(url.find("licenses/verify") != std::string::npos);
        CHECK(body.find("increment_uses_count=false") != std::string::npos);
        if (body.find("bad-key") != std::string::npos)
            return std::string(R"({"success":false})");
        if (body.find("refund-key") != std::string::npos)
            return std::string(R"({"success":true,"refunded":true,"product_id":"prod"})");
        if (body.find("network") != std::string::npos) {
            error = "offline";
            return std::string();
        }
        return std::string(R"({"success":true,"product_id":"prod"})");
    });
    LicenseManager::shared().reload();
    CHECK(LicenseManager::shared().getLicensedEdition() == Edition::Free);

    auto ok = LicenseManager::shared().activate("good-key");
    CHECK(ok.ok);
    CHECK(LicenseManager::shared().getStatus() == LicenseStatus::ProActivated);
    CHECK(FeatureManager::shared().getEdition() == Edition::Pro);

    LicenseManager::shared().deactivate();
    CHECK(LicenseManager::shared().getStatus() == LicenseStatus::Free);

    auto bad = LicenseManager::shared().activate("bad-key");
    CHECK(!bad.ok);
    CHECK(LicenseManager::shared().getStatus() != LicenseStatus::ProActivated);

    auto refunded = LicenseManager::shared().activate("refund-key");
    CHECK(!refunded.ok);
    CHECK(refunded.refunded || LicenseManager::shared().getStatus() == LicenseStatus::ProRevoked);

    auto network = LicenseManager::shared().activate("network");
    CHECK(network.networkError);
}

static void testPlaybackHelper() {
    CHECK(previewRatesMatch(0, 48000));
    CHECK(previewRatesMatch(48000, 48000));
    CHECK(!previewRatesMatch(44100, 48000));
    CHECK(!previewRatesMatch(48000, 0));

    const Range loop{100, 200};
    auto outside = playbackCue(5000, loop, 10000, true);
    CHECK(outside.range.first == 100 && outside.range.end == 200 && outside.start == 100);
    auto atEnd = playbackCue(200, loop, 10000, true);
    CHECK(atEnd.start == 100 && atEnd.range.end == 200);
    auto inside = playbackCue(150, loop, 10000, true);
    CHECK(inside.start == 100 && inside.range.first == 100 && inside.range.end == 200);
    auto resumeInside = playbackCue(150, loop, 10000, true, true);
    CHECK(resumeInside.start == 150 && resumeInside.range.first == 100);
    auto resumeOutside = playbackCue(5000, loop, 10000, true, true);
    CHECK(resumeOutside.start == 100 && resumeOutside.range.end == 200);
    auto once = playbackCue(5000, loop, 10000, false);
    CHECK(once.range.first == 0 && once.range.end == 10000 && once.start == 5000);
    auto onceInside = playbackCue(150, loop, 10000, false);
    CHECK(onceInside.range.first == 0 && onceInside.range.end == 10000 && onceInside.start == 150);
    auto atTapeEnd = playbackCue(10000, loop, 10000, false);
    CHECK(atTapeEnd.start == 100 && atTapeEnd.range.first == 0 && atTapeEnd.range.end == 10000);
    auto atTapeEndNoLoop = playbackCue(10000, {0, 0}, 10000, false);
    CHECK(atTapeEndNoLoop.start == 0 && atTapeEndNoLoop.range.end == 10000);
    auto resumeAtEnd = playbackCue(10000, loop, 10000, false, true);
    CHECK(resumeAtEnd.range.end <= resumeAtEnd.range.first);
    auto whole = playbackCue(10000, {0, 0}, 10000, true);
    CHECK(whole.start == 0 && whole.range.first == 0 && whole.range.end == 10000);
    auto point = playbackCue(1500, {250, 250}, 10000, true);
    CHECK(point.start == 0 && point.range.first == 0 && point.range.end == 10000);
    auto underHead = playbackCue(1500, {0, 0}, 10000, false);
    CHECK(underHead.start == 1500 && underHead.range.first == 0 && underHead.range.end == 10000);
    auto before = playbackCue(-5, {0, 0}, 10000, false);
    CHECK(before.range.end <= before.range.first);
    CHECK(playbackCue(0, {0, 0}, 10000, false).start == 0);
    CHECK(playbackCue(40, {0, 0}, 0, false).range.end == 0);

    CHECK(returnToStartFrame({100, 400}, 1000) == 100);
    CHECK(returnToStartFrame({0, 0}, 1000) == 0);
    CHECK(returnToStartFrame({250, 250}, 1000) == 0);
    CHECK(returnToStartFrame({-5, 20}, 1000) == 0);
    CHECK(returnToStartFrame({5000, 8000}, 1000) == 999);
    CHECK(returnToStartFrame({100, 400}, 0) == 0);
}

static void testUpdates() {
    CHECK(versionIsNewer("1.0.1", "1.0.0"));
    CHECK(!versionIsNewer("1.0.0", "1.0.1"));
    CHECK(!versionIsNewer("1.0.0", "1.0.0"));
    std::string error;
    auto bad = parseUpdateManifest(R"({"version":"1.0.0"})", error);
    CHECK(!bad);
    auto good = parseUpdateManifest(
        R"({"version":"9.9.9","downloadUrl":"https://example.com/SketchTape.pkg","releaseNotes":"n"})", error);
    CHECK(good.has_value());
    auto result = evaluateUpdate("0.5.0",
                                 R"({"version":"0.5.0","downloadUrl":"https://example.com/x.pkg"})");
    CHECK(!result.updateAvailable);
    result = evaluateUpdate("0.5.0", R"({"version":"0.6.0","downloadUrl":"https://example.com/x.pkg"})");
    CHECK(result.updateAvailable);
}

int main() {
    testBrand();
    testFeatureRegistry();
    testVideoCaptureEntitlement();
    testDevelopmentMode();
    testGumroadMock();
    testPlaybackHelper();
    testUpdates();
    if (failures) {
        std::cerr << failures << " failures\n";
        return 1;
    }
    std::cout << "feature tests ok\n";
    return 0;
}
