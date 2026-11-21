#include "../shared/agent/LibraryAgentServer.h"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

int main(int argc, char **argv) {
    using namespace sketch::agent;
    const char *home = getenv("HOME");
    std::filesystem::path library =
        argc > 1 ? std::filesystem::path(argv[1])
                 : (home ? std::filesystem::path(home) / "Music/Sketch Tape"
                         : std::filesystem::temp_directory_path() / "Sketch Tape");
    std::filesystem::path catalog =
        argc > 2 ? std::filesystem::path(argv[2])
                 : (home ? std::filesystem::path(home) /
                               "Library/Application Support/Sketch Tape/Catalogs/agent.sqlite"
                         : library / "agent.sqlite");
    try {
        LibraryAgentServer server(library, catalog);
        server.start();
        std::cout << "SketchTape library agent listening on " << server.socket() << std::endl;
        std::cout << "Spool: " << server.spoolDir() << std::endl;
        while (server.isRunning())
            std::this_thread::sleep_for(std::chrono::seconds(1));
    } catch (const std::exception &ex) {
        std::cerr << "agent failed: " << ex.what() << std::endl;
        return 1;
    }
    return 0;
}
