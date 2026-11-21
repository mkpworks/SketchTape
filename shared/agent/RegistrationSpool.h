#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace sketch::agent {

namespace fs = std::filesystem;

// Durable pending catalog registrations when the agent/IPC is unavailable.
// Audio must already be finalized on disk before enqueueing.
class RegistrationSpool {
    fs::path directory;

  public:
    explicit RegistrationSpool(fs::path dir) : directory(std::move(dir)) {
        fs::create_directories(directory);
    }

    fs::path root() const { return directory; }

    // Writes an idempotent JSON command keyed by command id.
    void enqueue(const std::string &commandId, const std::string &jsonBody);

    // Lists pending command file paths (sorted).
    std::vector<fs::path> pending() const;

    // Removes a command after successful processing.
    void acknowledge(const std::string &commandId);

    static fs::path defaultDirectory();
};

} // namespace sketch::agent
