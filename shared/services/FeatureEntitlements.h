#pragma once
#include "Contracts.h"
#include "../../src/Features.h"

namespace sketch::services {

// Adapts the existing FeatureManager without scattering isPro checks.
class FeatureEntitlements final : public EntitlementService {
  public:
    bool hasFeature(const std::string &featureId) const override {
        for (auto &info : FeatureManager::shared().allFeatures()) {
            if (featureId == info.id)
                return FeatureManager::shared().hasFeature(info.feature);
        }
        return false;
    }
    std::string editionName() const override {
        return FeatureManager::shared().productNameForEdition();
    }
};

} // namespace sketch::services
