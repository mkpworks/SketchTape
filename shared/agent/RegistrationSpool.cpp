#include "RegistrationSpool.h"
#include "LibraryAgentProtocol.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

namespace sketch::agent {

fs::path RegistrationSpool::defaultDirectory() {
    const char *home = getenv("HOME");
    fs::path base = home ? fs::path(home) / "Library/Application Support" / kSupportFolderName
                         : fs::temp_directory_path() / "SketchTapeAgent";
    return base / kAgentSubdir / kSpoolSubdir;
}

void RegistrationSpool::enqueue(const std::string &commandId, const std::string &jsonBody) {
    if (commandId.empty())
        throw std::runtime_error("registration spool requires command id");
    fs::create_directories(directory);
    auto dest = directory / (commandId + ".json");
    auto tmp = directory / (commandId + ".json.part");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out)
            throw std::runtime_error("cannot write registration spool");
        out << jsonBody;
        out.flush();
    }
    fs::rename(tmp, dest);
}

std::vector<fs::path> RegistrationSpool::pending() const {
    std::vector<fs::path> out;
    if (!fs::exists(directory))
        return out;
    for (auto &entry : fs::directory_iterator(directory)) {
        if (!entry.is_regular_file())
            continue;
        if (entry.path().extension() == ".json")
            out.push_back(entry.path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

void RegistrationSpool::acknowledge(const std::string &commandId) {
    auto path = directory / (commandId + ".json");
    std::error_code ec;
    fs::remove(path, ec);
}

} // namespace sketch::agent
