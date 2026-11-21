#pragma once
#include "Contracts.h"
#include <cctype>
#include <map>
#include <mutex>

namespace sketch::services {

// Contract-test doubles and Phase 1 stand-ins. No SQLite.
class InMemoryEntitlements final : public EntitlementService {
    std::map<std::string, bool> flags;
    std::string edition = "Free";

  public:
    void setEdition(std::string name) { edition = std::move(name); }
    void setFeature(const std::string &id, bool on) { flags[id] = on; }
    bool hasFeature(const std::string &featureId) const override {
        auto it = flags.find(featureId);
        return it == flags.end() ? true : it->second;
    }
    std::string editionName() const override { return edition; }
};

class InMemoryLibrary final : public LibraryService,
                              public AnnotationService,
                              public SearchService,
                              public PreviewExportService,
                              public AnalyzerService,
                              public SyncService {
    mutable std::mutex mutex;
    std::map<std::string, domain::AssetDetail> assets;
    domain::ChangeSequence seq = 0;
    std::vector<domain::ChangeEvent> log;

    void append(domain::ChangeEvent e) {
        e.sequence = ++seq;
        log.push_back(std::move(e));
    }

  public:
    Result<domain::AssetId> registerAudio(const std::string &path, const std::string &origin,
                                          const domain::ProjectId &projectId) override {
        std::lock_guard lock(mutex);
        (void)origin;
        if (path.empty())
            return Result<domain::AssetId>::fail(domain::ServiceError::InvalidArgument, "path");
        domain::AssetDetail d;
        d.id.value = "asset-" + std::to_string(assets.size() + 1);
        d.path = path;
        d.projectId = projectId;
        d.title = path.substr(path.find_last_of("/\\") == std::string::npos
                                  ? 0
                                  : path.find_last_of("/\\") + 1);
        d.revision = 1;
        assets[d.id.value] = d;
        append({0, "asset", d.id.value, "created"});
        return Result<domain::AssetId>::success(d.id);
    }

    Result<domain::AssetSummaryPage> list(const domain::ProjectId &scope, const std::string &,
                                          const std::string &, int limit) override {
        std::lock_guard lock(mutex);
        domain::AssetSummaryPage page;
        for (auto &kv : assets) {
            if (!scope.empty() && kv.second.projectId.value != scope.value)
                continue;
            page.items.push_back(kv.second);
            if ((int)page.items.size() >= limit)
                break;
        }
        return Result<domain::AssetSummaryPage>::success(page);
    }

    Result<domain::AssetDetail> get(const domain::AssetId &id) override {
        std::lock_guard lock(mutex);
        auto it = assets.find(id.value);
        if (it == assets.end())
            return Result<domain::AssetDetail>::fail(domain::ServiceError::NotFound, id.value);
        return Result<domain::AssetDetail>::success(it->second);
    }

    Result<std::vector<domain::ChangeEvent>> changesSince(domain::ChangeSequence after) override {
        std::lock_guard lock(mutex);
        std::vector<domain::ChangeEvent> out;
        for (auto &e : log)
            if (e.sequence > after)
                out.push_back(e);
        return Result<std::vector<domain::ChangeEvent>>::success(out);
    }

    domain::ChangeSequence currentSequence() const override {
        std::lock_guard lock(mutex);
        return seq;
    }

    Result<domain::Revision> updateTitle(const domain::AssetId &id, const std::string &text,
                                         domain::Revision expected) override {
        std::lock_guard lock(mutex);
        auto it = assets.find(id.value);
        if (it == assets.end())
            return Result<domain::Revision>::fail(domain::ServiceError::NotFound);
        if (it->second.revision != expected)
            return Result<domain::Revision>::fail(domain::ServiceError::Conflict, "revision");
        it->second.title = text;
        it->second.revision++;
        append({0, "asset", id.value, "updated"});
        return Result<domain::Revision>::success(it->second.revision);
    }

    Result<domain::Revision> updateDescription(const domain::AssetId &id, const std::string &text,
                                               domain::Revision expected) override {
        std::lock_guard lock(mutex);
        auto it = assets.find(id.value);
        if (it == assets.end())
            return Result<domain::Revision>::fail(domain::ServiceError::NotFound);
        if (it->second.revision != expected)
            return Result<domain::Revision>::fail(domain::ServiceError::Conflict);
        it->second.notes = text;
        it->second.revision++;
        append({0, "asset", id.value, "updated"});
        return Result<domain::Revision>::success(it->second.revision);
    }

    Result<domain::Revision> setTagTexts(const domain::AssetId &id,
                                         const std::vector<std::string> &tags,
                                         domain::Revision expected) override {
        std::lock_guard lock(mutex);
        auto it = assets.find(id.value);
        if (it == assets.end())
            return Result<domain::Revision>::fail(domain::ServiceError::NotFound);
        if (it->second.revision != expected)
            return Result<domain::Revision>::fail(domain::ServiceError::Conflict);
        it->second.tagTexts = tags;
        it->second.revision++;
        append({0, "asset", id.value, "updated"});
        return Result<domain::Revision>::success(it->second.revision);
    }

    Result<domain::SearchPage> query(const domain::SearchRequest &req) override {
        std::lock_guard lock(mutex);
        domain::SearchPage page;
        auto needle = req.text;
        for (char &c : needle)
            c = (char)tolower((unsigned char)c);
        for (auto &kv : assets) {
            if (!req.filters.projectId.empty() &&
                kv.second.projectId.value != req.filters.projectId.value)
                continue;
            auto hay = kv.second.title + " " + kv.second.notes;
            for (auto &t : kv.second.tagTexts)
                hay += " " + t;
            auto lower = hay;
            for (char &c : lower)
                c = (char)tolower((unsigned char)c);
            if (!needle.empty() && lower.find(needle) == std::string::npos)
                continue;
            domain::SearchHit hit;
            hit.asset = kv.second;
            hit.evidence.push_back(needle.empty() ? "browse" : "title/notes/tags match");
            hit.score = 1.0;
            page.hits.push_back(hit);
            if ((int)page.hits.size() >= req.limit)
                break;
        }
        return Result<domain::SearchPage>::success(page);
    }

    Result<domain::ExportResult> renderSelection(const domain::ExportRequest &req) override {
        std::lock_guard lock(mutex);
        if (!assets.count(req.assetId.value))
            return Result<domain::ExportResult>::fail(domain::ServiceError::NotFound);
        if (req.destinationPath.empty())
            return Result<domain::ExportResult>::fail(domain::ServiceError::InvalidArgument);
        domain::ExportResult out;
        out.path = req.destinationPath;
        out.frames = req.range ? (req.range->end - req.range->start) : 0;
        return Result<domain::ExportResult>::success(out);
    }

    Result<domain::JobId> enqueue(const domain::AssetId &id,
                                  const std::vector<std::string> &) override {
        {
            std::lock_guard lock(mutex);
            if (!assets.count(id.value))
                return Result<domain::JobId>::fail(domain::ServiceError::NotFound);
        }
        domain::JobId job;
        job.value = "job-stub";
        return Result<domain::JobId>::success(job);
    }

    bool available(const std::string &) const override { return false; }

    Result<std::string> status() override {
        return Result<std::string>::success("local-only");
    }
    Result<bool> requestSyncIfPermitted() override {
        return Result<bool>::success(false);
    }
};

inline ServiceBundle makeInMemoryBundle() {
    auto store = std::make_shared<InMemoryLibrary>();
    auto entitlements = std::make_shared<InMemoryEntitlements>();
    return ServiceBundle{entitlements, store, store, store, store, store, store};
}

} // namespace sketch::services
