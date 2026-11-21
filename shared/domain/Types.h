#pragma once
#include "Ids.h"
#include <optional>
#include <string>
#include <vector>

namespace sketch::domain {

enum class ServiceError {
    Ok = 0,
    NotFound,
    Conflict,
    UnavailableOriginal,
    PermissionRequired,
    OfflineSource,
    UnsupportedFormat,
    Cancelled,
    AnalyzerUnavailable,
    NotEntitled,
    StorageFull,
    Unavailable,
    InvalidArgument,
};

inline const char *serviceErrorName(ServiceError e) {
    switch (e) {
    case ServiceError::Ok: return "Ok";
    case ServiceError::NotFound: return "NotFound";
    case ServiceError::Conflict: return "Conflict";
    case ServiceError::UnavailableOriginal: return "UnavailableOriginal";
    case ServiceError::PermissionRequired: return "PermissionRequired";
    case ServiceError::OfflineSource: return "OfflineSource";
    case ServiceError::UnsupportedFormat: return "UnsupportedFormat";
    case ServiceError::Cancelled: return "Cancelled";
    case ServiceError::AnalyzerUnavailable: return "AnalyzerUnavailable";
    case ServiceError::NotEntitled: return "NotEntitled";
    case ServiceError::StorageFull: return "StorageFull";
    case ServiceError::Unavailable: return "Unavailable";
    case ServiceError::InvalidArgument: return "InvalidArgument";
    }
    return "Unknown";
}

struct TimeRange {
    Frame start = 0;
    Frame end = 0; // exclusive
};

struct Tag {
    TagId id;
    std::string displayText; // Unicode / emoji as entered
    std::string normalized;
};

struct AssetSummary {
    AssetId id;
    ProjectId projectId;
    std::string title;
    std::string createdUTC;
    double durationSeconds = 0;
    uint64_t bytes = 0;
    bool favorite = false;
    bool missing = false;
    std::vector<std::string> tagTexts; // display until Phase 2 tag IDs
    Revision revision = 0;
};

struct AssetDetail : AssetSummary {
    std::string notes;
    std::string path; // device-local; never sync
    std::string projectName;
    std::string status;
    int channels = 0;
    double sampleRate = 0;
};

struct AssetSummaryPage {
    std::vector<AssetSummary> items;
    std::string nextCursor;
};

struct ChangeEvent {
    ChangeSequence sequence = 0;
    std::string entityKind; // asset, tag, project, …
    std::string entityId;
    std::string op; // created, updated, deleted
};

struct SearchFilters {
    ProjectId projectId;
    std::vector<TagId> tagIds;
    std::string fromUTC;
    std::string toUTC;
    bool availableOnly = false;
};

struct SearchRequest {
    std::string text;
    SearchFilters filters;
    std::string sort = "relevance"; // relevance|recent|oldest|title|duration
    int limit = 50;
    std::string cursor;
};

struct SearchHit {
    AssetSummary asset;
    std::optional<TimeRange> bestPassage;
    std::vector<std::string> evidence; // grounded short strings
    double score = 0;
};

struct SearchPage {
    std::vector<SearchHit> hits;
    std::string nextCursor;
};

struct ExportRequest {
    AssetId assetId;
    std::optional<TimeRange> range;
    std::string format = "wav"; // wav for now
    std::string destinationPath;
};

struct ExportResult {
    std::string path;
    Frame frames = 0;
};

} // namespace sketch::domain
