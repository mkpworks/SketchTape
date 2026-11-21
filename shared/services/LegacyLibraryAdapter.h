#pragma once
#include "Contracts.h"
#include "../../src/Library.h"
#include <sstream>

namespace sketch::services {

// Wraps sketch::libraryRequest for Phase 1. Full cutover is Phase 3.
class LegacyLibraryAdapter final : public LibraryService,
                                   public AnnotationService,
                                   public SearchService {
    Path root;
    Path catalog;

    static std::string jsonEscape(const std::string &s) {
        std::string o;
        o.reserve(s.size() + 8);
        for (char c : s) {
            switch (c) {
            case '\\': o += "\\\\"; break;
            case '"': o += "\\\""; break;
            case '\n': o += "\\n"; break;
            default: o += c; break;
            }
        }
        return o;
    }

  public:
    LegacyLibraryAdapter(Path libraryRoot, Path catalogPath)
        : root(std::move(libraryRoot)), catalog(std::move(catalogPath)) {}

    Result<domain::AssetId> registerAudio(const std::string &path, const std::string &,
                                          const domain::ProjectId &) override {
        std::ostringstream req;
        req << R"({"version":1,"operation":"enrollRecording","path":")" << jsonEscape(path) << "\"}";
        try {
            auto response = sketch::libraryRequest(root, catalog, req.str());
            (void)response;
            domain::AssetId id;
            // enroll returns recording id inside JSON; callers may refresh. Path basename fallback:
            auto slash = path.find_last_of("/\\");
            id.value = slash == std::string::npos ? path : path.substr(slash + 1);
            return Result<domain::AssetId>::success(id);
        } catch (const std::exception &ex) {
            return Result<domain::AssetId>::fail(domain::ServiceError::Unavailable, ex.what());
        }
    }

    Result<domain::AssetSummaryPage> list(const domain::ProjectId &scope, const std::string &sort,
                                          const std::string &, int limit) override {
        std::ostringstream req;
        req << R"({"version":1,"operation":"listRecordings","limit":)" << limit;
        if (!scope.empty())
            req << R"(,"projectId":")" << jsonEscape(scope.value) << "\"";
        if (!sort.empty())
            req << R"(,"sort":")" << jsonEscape(sort) << "\"";
        req << "}";
        try {
            auto response = sketch::libraryRequest(root, catalog, req.str());
            domain::AssetSummaryPage page;
            // Opaque pass-through: Phase 2 parses rows; Phase 1 proves the call succeeds.
            if (response.find("\"ok\":false") != std::string::npos ||
                response.find("\"error\"") != std::string::npos)
                return Result<domain::AssetSummaryPage>::fail(domain::ServiceError::Unavailable,
                                                              response);
            return Result<domain::AssetSummaryPage>::success(page);
        } catch (const std::exception &ex) {
            return Result<domain::AssetSummaryPage>::fail(domain::ServiceError::Unavailable,
                                                          ex.what());
        }
    }

    Result<domain::AssetDetail> get(const domain::AssetId &id) override {
        std::ostringstream req;
        req << R"({"version":1,"operation":"getRecording","id":")" << jsonEscape(id.value) << "\"}";
        try {
            auto response = sketch::libraryRequest(root, catalog, req.str());
            domain::AssetDetail d;
            d.id = id;
            (void)response;
            return Result<domain::AssetDetail>::success(d);
        } catch (const std::exception &ex) {
            return Result<domain::AssetDetail>::fail(domain::ServiceError::NotFound, ex.what());
        }
    }

    Result<std::vector<domain::ChangeEvent>> changesSince(domain::ChangeSequence) override {
        return Result<std::vector<domain::ChangeEvent>>::success({});
    }
    domain::ChangeSequence currentSequence() const override { return 0; }

    Result<domain::Revision> updateTitle(const domain::AssetId &id, const std::string &text,
                                         domain::Revision expected) override {
        return updateField(id, "title", text, expected);
    }
    Result<domain::Revision> updateDescription(const domain::AssetId &id, const std::string &text,
                                               domain::Revision expected) override {
        return updateField(id, "notes", text, expected);
    }
    Result<domain::Revision> setTagTexts(const domain::AssetId &id,
                                         const std::vector<std::string> &tags,
                                         domain::Revision expected) override {
        std::ostringstream tagJson;
        tagJson << "[";
        for (size_t i = 0; i < tags.size(); ++i) {
            if (i)
                tagJson << ",";
            tagJson << "\"" << jsonEscape(tags[i]) << "\"";
        }
        tagJson << "]";
        std::ostringstream req;
        req << R"({"version":1,"operation":"updateAnnotations","id":")" << jsonEscape(id.value)
            << R"(","expectedRevision":)" << expected << R"(,"tags":)" << tagJson.str() << "}";
        try {
            auto response = sketch::libraryRequest(root, catalog, req.str());
            if (response.find("stale") != std::string::npos ||
                response.find("revision") != std::string::npos)
                return Result<domain::Revision>::fail(domain::ServiceError::Conflict, response);
            return Result<domain::Revision>::success(expected + 1);
        } catch (const std::exception &ex) {
            return Result<domain::Revision>::fail(domain::ServiceError::Unavailable, ex.what());
        }
    }

    Result<domain::SearchPage> query(const domain::SearchRequest &search) override {
        std::ostringstream req;
        req << R"({"version":1,"operation":"searchLibrary","query":")" << jsonEscape(search.text)
            << R"(","limit":)" << search.limit << "}";
        try {
            auto response = sketch::libraryRequest(root, catalog, req.str());
            (void)response;
            return Result<domain::SearchPage>::success({});
        } catch (const std::exception &ex) {
            return Result<domain::SearchPage>::fail(domain::ServiceError::Unavailable, ex.what());
        }
    }

  private:
    Result<domain::Revision> updateField(const domain::AssetId &id, const char *field,
                                         const std::string &text, domain::Revision expected) {
        std::ostringstream req;
        req << R"({"version":1,"operation":"updateAnnotations","id":")" << jsonEscape(id.value)
            << R"(","expectedRevision":)" << expected << ",\"" << field << "\":\""
            << jsonEscape(text) << "\"}";
        try {
            auto response = sketch::libraryRequest(root, catalog, req.str());
            if (response.find("stale") != std::string::npos)
                return Result<domain::Revision>::fail(domain::ServiceError::Conflict, response);
            return Result<domain::Revision>::success(expected + 1);
        } catch (const std::exception &ex) {
            return Result<domain::Revision>::fail(domain::ServiceError::Unavailable, ex.what());
        }
    }
};

} // namespace sketch::services
