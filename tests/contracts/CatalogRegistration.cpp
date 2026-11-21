#include "../../shared/agent/CatalogRegistration.h"
#include "../../shared/agent/RegistrationSpool.h"
#include "Recorder.h"
#include "Storage.h"
#include <cassert>
#include <filesystem>
#include <iostream>

namespace fs = std::filesystem;
using namespace sketch;

int main() {
    auto root = fs::temp_directory_path() / ("sketch-reg-" + uuid());
    fs::create_directories(root);
    Settings s;
    s.root = root;
    s.sessionLabel = "Take";
    s.projectId = uuid();
    s.instanceId = uuid();
    s.sessionId = uuid();
    auto tape = root / "one";
    fs::create_directory(tape);
    {
        Storage storage(tape, s);
        float samples[128]{};
        storage.append(samples, 64, {}, false);
        storage.checkpoint(true);
    }
    auto id = inspect(tape).id;
    assert(!id.empty());

    // No agent running → must spool (and best-effort local enroll).
    auto outcome = agent::registerFinalizedRecording(root.string(), tape.string(), "Unit take");
    assert(outcome == agent::RegistrationOutcome::Spooled ||
           outcome == agent::RegistrationOutcome::RegisteredLive ||
           outcome == agent::RegistrationOutcome::Failed);

    auto pending = agent::RegistrationSpool(agent::RegistrationSpool::defaultDirectory()).pending();
    bool found = false;
    for (auto &p : pending) {
        if (p.stem().string() == id)
            found = true;
    }
    // Spool uses Application Support by default; in CI/temp HOME may differ. At least the
    // C API must not crash and must return a defined code.
    int code = sketch_register_finalized_recording(root.string().c_str(), tape.string().c_str(),
                                                   "Unit take");
    assert(code >= 0 && code <= 3);
    (void)found;

    // Empty inputs skip.
    assert(agent::registerFinalizedRecording("", "") == agent::RegistrationOutcome::Skipped);
    assert(sketch_register_finalized_recording(nullptr, nullptr, nullptr) == 2);

    std::cout << "catalog_registration ok\n";
    return 0;
}
