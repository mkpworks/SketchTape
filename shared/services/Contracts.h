#pragma once
#include "../domain/Types.h"
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace sketch::services {

template <typename T>
struct Result {
    domain::ServiceError error = domain::ServiceError::Ok;
    std::string message;
    T value{};
    bool ok() const { return error == domain::ServiceError::Ok; }
    static Result success(T v) {
        Result r;
        r.value = std::move(v);
        return r;
    }
    static Result fail(domain::ServiceError e, std::string msg = {}) {
        Result r;
        r.error = e;
        r.message = std::move(msg);
        return r;
    }
};

struct EntitlementService {
    virtual ~EntitlementService() = default;
    virtual bool hasFeature(const std::string &featureId) const = 0;
    virtual std::string editionName() const = 0;
};

struct LibraryService {
    virtual ~LibraryService() = default;
    virtual Result<domain::AssetId> registerAudio(const std::string &path,
                                                  const std::string &origin,
                                                  const domain::ProjectId &projectId) = 0;
    virtual Result<domain::AssetSummaryPage> list(const domain::ProjectId &scope,
                                                  const std::string &sort,
                                                  const std::string &cursor,
                                                  int limit) = 0;
    virtual Result<domain::AssetDetail> get(const domain::AssetId &id) = 0;
    virtual Result<std::vector<domain::ChangeEvent>> changesSince(domain::ChangeSequence after) = 0;
    virtual domain::ChangeSequence currentSequence() const = 0;
};

struct AnnotationService {
    virtual ~AnnotationService() = default;
    virtual Result<domain::Revision> updateTitle(const domain::AssetId &, const std::string &text,
                                                 domain::Revision expected) = 0;
    virtual Result<domain::Revision> updateDescription(const domain::AssetId &, const std::string &text,
                                                       domain::Revision expected) = 0;
    virtual Result<domain::Revision> setTagTexts(const domain::AssetId &,
                                                 const std::vector<std::string> &tags,
                                                 domain::Revision expected) = 0;
};

struct SearchService {
    virtual ~SearchService() = default;
    virtual Result<domain::SearchPage> query(const domain::SearchRequest &) = 0;
};

struct PreviewExportService {
    virtual ~PreviewExportService() = default;
    virtual Result<domain::ExportResult> renderSelection(const domain::ExportRequest &) = 0;
};

struct AnalyzerService {
    virtual ~AnalyzerService() = default;
    virtual Result<domain::JobId> enqueue(const domain::AssetId &,
                                          const std::vector<std::string> &analyzerIds) = 0;
    virtual bool available(const std::string &analyzerId) const = 0;
};

struct SyncService {
    virtual ~SyncService() = default;
    virtual Result<std::string> status() = 0;
    virtual Result<bool> requestSyncIfPermitted() = 0;
};

struct ServiceBundle {
    std::shared_ptr<EntitlementService> entitlements;
    std::shared_ptr<LibraryService> library;
    std::shared_ptr<AnnotationService> annotations;
    std::shared_ptr<SearchService> search;
    std::shared_ptr<PreviewExportService> previewExport;
    std::shared_ptr<AnalyzerService> analyzers;
    std::shared_ptr<SyncService> sync;
};

} // namespace sketch::services
