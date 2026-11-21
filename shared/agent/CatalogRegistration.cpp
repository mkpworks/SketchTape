#include "CatalogRegistration.h"
#include "LibraryAgentServer.h"
#include "RegistrationSpool.h"
#include "../../src/Library.h"
#include "../../src/Recorder.h"
#include "../../src/WorkspaceHost.h"
#include <sstream>

namespace sketch::agent {
namespace {

std::string jsonEscape(const std::string &s) {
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

std::string buildRegisterCommand(const std::string &assetId, const std::string &path,
                                 const std::string &title) {
    std::ostringstream out;
    out << R"({"operation":"registerAsset","assetId":")" << jsonEscape(assetId)
        << R"(","path":")" << jsonEscape(path) << R"(","title":")" << jsonEscape(title) << "\"}";
    return out.str();
}

bool tryAgent(const std::string &command) {
    try {
        LibraryAgentClient client;
        if (!client.connect(200))
            return false;
        auto response = client.request(command);
        return response.find("\"ok\":true") != std::string::npos;
    } catch (...) {
        return false;
    }
}

void tryLocalEnroll(const std::string &libraryRoot, const std::string &tapePath,
                    const std::string &assetId) {
    try {
        char *catalog = sketch_catalog_path(libraryRoot.c_str());
        std::ostringstream req;
        req << R"({"version":1,"operation":"enrollRecording","arguments":{"path":")"
            << jsonEscape(tapePath) << R"(","id":")" << jsonEscape(assetId) << "\"}}";
        if (char *result =
                sketch_library_request(libraryRoot.c_str(), catalog ? catalog : "", req.str().c_str()))
            sketch_library_free(result);
        sketch_catalog_path_free(catalog);
    } catch (...) {
    }
}

} // namespace

RegistrationOutcome registerFinalizedRecording(const std::string &libraryRoot,
                                               const std::string &tapePath,
                                               const std::string &titleHint) {
    if (libraryRoot.empty() || tapePath.empty())
        return RegistrationOutcome::Skipped;
    std::string assetId;
    std::string title = titleHint;
    try {
        auto info = sketch::inspect(Path(tapePath));
        assetId = info.id;
        if (title.empty())
            title = info.track.empty() ? info.project : info.track;
        if (title.empty())
            title = assetId;
    } catch (...) {
        return RegistrationOutcome::Skipped;
    }
    if (assetId.empty())
        return RegistrationOutcome::Skipped;

    auto command = buildRegisterCommand(assetId, tapePath, title);
    if (tryAgent(command))
        return RegistrationOutcome::RegisteredLive;

    try {
        // Idempotent by asset id so panic + stop cannot double-corrupt the spool.
        RegistrationSpool spool(RegistrationSpool::defaultDirectory());
        spool.enqueue(assetId, command);
    } catch (...) {
        tryLocalEnroll(libraryRoot, tapePath, assetId);
        return RegistrationOutcome::Failed;
    }

    // Keep the take searchable even while the agent is down.
    tryLocalEnroll(libraryRoot, tapePath, assetId);
    return RegistrationOutcome::Spooled;
}

} // namespace sketch::agent

extern "C" int sketch_register_finalized_recording(const char *libraryRoot, const char *tapePath,
                                                   const char *titleHint) {
    using sketch::agent::RegistrationOutcome;
    auto outcome = sketch::agent::registerFinalizedRecording(
        libraryRoot ? libraryRoot : "", tapePath ? tapePath : "", titleHint ? titleHint : "");
    return static_cast<int>(outcome);
}
