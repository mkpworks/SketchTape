#pragma once
#include "../storage/SchemaMigration.h"
#include "RegistrationSpool.h"
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace sketch::agent {

// Single-writer catalog authority for local Mac clients.
// Transport: newline-delimited JSON over a Unix domain socket (XPC proof deferred).
// ADR-004: if Logic AU cannot use XPC, this WAL+socket path is the tested fallback.
class LibraryAgentServer {
    fs::path supportDir;
    fs::path socketPath;
    fs::path catalogPath;
    fs::path libraryRoot;
    RegistrationSpool spool;
    std::atomic<bool> running{false};
    std::thread acceptThread;
    std::mutex dbMutex;
    sqlite3 *db = nullptr;
    int listenFd = -1;

    void openCatalog();
    void closeCatalog();
    void writeHeartbeat();
    void drainSpool();
    std::string handleRequest(const std::string &line);
    void acceptLoop();

  public:
    LibraryAgentServer(fs::path libraryRootPath, fs::path catalogFile,
                       fs::path support = {});
    ~LibraryAgentServer();

    void start();
    void stop();
    bool isRunning() const { return running.load(); }
    fs::path socket() const { return socketPath; }
    fs::path spoolDir() const { return spool.root(); }

    // In-process call for unit tests (same handlers as socket).
    std::string process(const std::string &jsonLine);
};

class LibraryAgentClient {
    fs::path socketPath;
    int fd = -1;

  public:
    explicit LibraryAgentClient(fs::path sock = {});
    ~LibraryAgentClient();
    bool connect(int timeoutMs = 500);
    void disconnect();
    bool connected() const { return fd >= 0; }
    std::string request(const std::string &jsonLine);
    static fs::path defaultSocketPath();
};

} // namespace sketch::agent
