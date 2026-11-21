#include "../../shared/agent/LibraryAgentServer.h"
#include "../../shared/agent/RegistrationSpool.h"
#include <cassert>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>

namespace fs = std::filesystem;
using namespace sketch::agent;

int main() {
    auto root = fs::temp_directory_path() / "sketchtape-agent-test";
    fs::remove_all(root);
    fs::create_directories(root);
    auto support = root / "support";
    auto catalog = root / "catalog.sqlite";
    auto library = root / "library";
    fs::create_directories(library);

    LibraryAgentServer server(library, catalog, support);
    server.start();
    assert(server.isRunning());

    // Spool while "offline": enqueue before client connect path exercises drain.
    RegistrationSpool spool(server.spoolDir());
    spool.enqueue("cmd-1",
                  R"({"operation":"registerAsset","assetId":"spooled-1","path":"/tmp/a","title":"Spooled"})");

    std::this_thread::sleep_for(std::chrono::milliseconds(400));

    LibraryAgentClient client(server.socket());
    assert(client.connect());
    auto hello = client.request(R"({"operation":"hello","clientKind":"test"})");
    assert(hello.find("\"ok\":true") != std::string::npos);

    auto reg = client.request(
        R"({"operation":"registerAsset","assetId":"live-1","path":"/tmp/live","title":"Live take"})");
    assert(reg.find("\"ok\":true") != std::string::npos);

    auto title = client.request(
        R"({"operation":"updateTitle","assetId":"live-1","title":"F# aggressive riff","expectedRevision":1})");
    assert(title.find("\"ok\":true") != std::string::npos);

    auto conflict = client.request(
        R"({"operation":"updateTitle","assetId":"live-1","title":"stale","expectedRevision":1})");
    assert(conflict.find("Conflict") != std::string::npos);

    auto changes = client.request(R"({"operation":"changesSince","after":0})");
    assert(changes.find("live-1") != std::string::npos);

    // Spool should have been drained by accept loop.
    assert(spool.pending().empty());
    auto seq = client.request(R"({"operation":"currentSequence"})");
    assert(seq.find("sequence") != std::string::npos);

    // In-process process() path
    auto direct = server.process(R"({"operation":"ping"})");
    assert(direct.find("\"ok\":true") != std::string::npos);

    server.stop();
    assert(!server.isRunning());

    // Offline spool survives stop; new server drains it.
    spool.enqueue("cmd-2",
                  R"({"operation":"registerAsset","assetId":"spooled-2","title":"After stop"})");
    LibraryAgentServer server2(library, catalog, support);
    server2.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    LibraryAgentClient client2(server2.socket());
    auto after = client2.request(R"({"operation":"changesSince","after":0})");
    assert(after.find("spooled-2") != std::string::npos || spool.pending().empty());
    server2.stop();

    std::cout << "library_agent ok\n";
    return 0;
}
