#include "LibraryAgentServer.h"
#include "LibraryAgentProtocol.h"
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace sketch::agent {
namespace {

std::string jsonGetString(const std::string &json, const std::string &key) {
    auto needle = "\"" + key + "\"";
    auto pos = json.find(needle);
    if (pos == std::string::npos)
        return {};
    pos = json.find(':', pos);
    if (pos == std::string::npos)
        return {};
    pos = json.find('"', pos);
    if (pos == std::string::npos)
        return {};
    auto end = json.find('"', pos + 1);
    if (end == std::string::npos)
        return {};
    return json.substr(pos + 1, end - pos - 1);
}

int64_t jsonGetInt(const std::string &json, const std::string &key, int64_t fallback = 0) {
    auto needle = "\"" + key + "\"";
    auto pos = json.find(needle);
    if (pos == std::string::npos)
        return fallback;
    pos = json.find(':', pos);
    if (pos == std::string::npos)
        return fallback;
    return std::strtoll(json.c_str() + pos + 1, nullptr, 10);
}

fs::path defaultSupport() {
    const char *home = getenv("HOME");
    return (home ? fs::path(home) / "Library/Application Support" / kSupportFolderName
                 : fs::temp_directory_path() / "SketchTapeAgent") /
           kAgentSubdir;
}

} // namespace

fs::path LibraryAgentClient::defaultSocketPath() { return defaultSupport() / kSocketName; }

LibraryAgentServer::LibraryAgentServer(fs::path libraryRootPath, fs::path catalogFile, fs::path support)
    : supportDir(support.empty() ? defaultSupport() : std::move(support)),
      socketPath(supportDir / kSocketName), catalogPath(std::move(catalogFile)),
      libraryRoot(std::move(libraryRootPath)), spool(supportDir / kSpoolSubdir) {
    fs::create_directories(supportDir);
}

LibraryAgentServer::~LibraryAgentServer() { stop(); }

void LibraryAgentServer::openCatalog() {
    fs::create_directories(catalogPath.parent_path());
    if (sqlite3_open_v2(catalogPath.c_str(), &db,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        nullptr) != SQLITE_OK)
        throw std::runtime_error("agent cannot open catalog");
    sqlite3_busy_timeout(db, 3000);
    storage::migrateCatalog(db);
}

void LibraryAgentServer::closeCatalog() {
    if (db) {
        sqlite3_close(db);
        db = nullptr;
    }
}

void LibraryAgentServer::writeHeartbeat() {
    auto path = supportDir / kHeartbeatName;
    auto tmp = supportDir / (std::string(kHeartbeatName) + ".part");
    std::ofstream out(tmp);
    out << "{\"protocolVersion\":" << kProtocolVersion
        << ",\"pid\":" << getpid()
        << ",\"socket\":\"" << socketPath.string() << "\"}\n";
    out.close();
    fs::rename(tmp, path);
}

void LibraryAgentServer::drainSpool() {
    for (auto &path : spool.pending()) {
        std::ifstream in(path);
        std::stringstream buffer;
        buffer << in.rdbuf();
        auto body = buffer.str();
        auto id = path.stem().string();
        try {
            process(body);
            spool.acknowledge(id);
        } catch (const std::exception &ex) {
            std::cerr << "spool command failed: " << id << " " << ex.what() << "\n";
        }
    }
}

std::string LibraryAgentServer::handleRequest(const std::string &line) {
    auto op = jsonGetString(line, "operation");
    if (op.empty())
        op = jsonGetString(line, "op");
    if (op == "ping" || op == "hello") {
        return std::string("{\"ok\":true,\"protocolVersion\":") + std::to_string(kProtocolVersion) +
               ",\"sequence\":" + std::to_string(storage::currentChangeSequence(db)) + "}";
    }
    if (op == "currentSequence") {
        return std::string("{\"ok\":true,\"sequence\":") +
               std::to_string(storage::currentChangeSequence(db)) + "}";
    }
    if (op == "changesSince") {
        int64_t after = jsonGetInt(line, "after");
        sqlite3_stmt *stmt = nullptr;
        const char *sql =
            "SELECT sequence, entity_kind, entity_id, op FROM local_change_log "
            "WHERE sequence > ? ORDER BY sequence ASC LIMIT 500";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK)
            return "{\"ok\":false,\"error\":\"prepare\"}";
        sqlite3_bind_int64(stmt, 1, after);
        std::ostringstream out;
        out << "{\"ok\":true,\"events\":[";
        bool first = true;
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (!first)
                out << ",";
            first = false;
            out << "{\"sequence\":" << sqlite3_column_int64(stmt, 0) << ",\"entityKind\":\""
                << (const char *)sqlite3_column_text(stmt, 1) << "\",\"entityId\":\""
                << (const char *)sqlite3_column_text(stmt, 2) << "\",\"op\":\""
                << (const char *)sqlite3_column_text(stmt, 3) << "\"}";
        }
        sqlite3_finalize(stmt);
        out << "],\"sequence\":" << storage::currentChangeSequence(db) << "}";
        return out.str();
    }
    if (op == "registerAsset" || op == "enrollRecording") {
        auto assetId = jsonGetString(line, "assetId");
        if (assetId.empty())
            assetId = jsonGetString(line, "id");
        auto path = jsonGetString(line, "path");
        auto title = jsonGetString(line, "title");
        if (title.empty())
            title = assetId;
        if (assetId.empty())
            return "{\"ok\":false,\"error\":\"assetId required\"}";
        char *err = nullptr;
        sqlite3_exec(db, "BEGIN IMMEDIATE;", nullptr, nullptr, &err);
        sqlite3_free(err);
        sqlite3_stmt *stmt = nullptr;
        const char *sql =
            "INSERT INTO audio_assets(id, origin, title, media_kind, duration_seconds, format, "
            "sample_rate, channels, created_at, status, favorite, project_id, revision) "
            "VALUES(?,?,?,'audio',0,'',0,0,datetime('now'),'ready',0,'',1) "
            "ON CONFLICT(id) DO UPDATE SET title=excluded.title";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK)
            return "{\"ok\":false,\"error\":\"asset prepare\"}";
        sqlite3_bind_text(stmt, 1, assetId.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, "tape", -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 3, title.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        if (!path.empty()) {
            std::string locId = assetId + ":loc";
            const char *lsql =
                "INSERT INTO asset_locations(id, asset_id, kind, absolute_path, available) "
                "VALUES(?,?, 'managed', ?, 1) ON CONFLICT(asset_id, absolute_path) DO UPDATE SET "
                "available=1";
            if (sqlite3_prepare_v2(db, lsql, -1, &stmt, nullptr) == SQLITE_OK) {
                sqlite3_bind_text(stmt, 1, locId.c_str(), -1, SQLITE_TRANSIENT);
                sqlite3_bind_text(stmt, 2, assetId.c_str(), -1, SQLITE_TRANSIENT);
                sqlite3_bind_text(stmt, 3, path.c_str(), -1, SQLITE_TRANSIENT);
                sqlite3_step(stmt);
                sqlite3_finalize(stmt);
            }
        }
        auto seq = storage::appendChangeLog(db, "asset", assetId, "created");
        sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr);
        return std::string("{\"ok\":true,\"assetId\":\"") + assetId +
               "\",\"sequence\":" + std::to_string(seq) + "}";
    }
    if (op == "updateTitle") {
        auto assetId = jsonGetString(line, "assetId");
        auto title = jsonGetString(line, "title");
        int64_t expected = jsonGetInt(line, "expectedRevision", -1);
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT revision FROM audio_assets WHERE id=?", -1, &stmt,
                               nullptr) != SQLITE_OK)
            return "{\"ok\":false,\"error\":\"prepare\"}";
        sqlite3_bind_text(stmt, 1, assetId.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) != SQLITE_ROW) {
            sqlite3_finalize(stmt);
            return "{\"ok\":false,\"error\":\"NotFound\"}";
        }
        int64_t rev = sqlite3_column_int64(stmt, 0);
        sqlite3_finalize(stmt);
        if (expected >= 0 && rev != expected)
            return "{\"ok\":false,\"error\":\"Conflict\"}";
        if (sqlite3_prepare_v2(db,
                               "UPDATE audio_assets SET title=?, revision=revision+1 WHERE id=?", -1,
                               &stmt, nullptr) != SQLITE_OK)
            return "{\"ok\":false,\"error\":\"update\"}";
        sqlite3_bind_text(stmt, 1, title.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, assetId.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        auto seq = storage::appendChangeLog(db, "asset", assetId, "updated");
        return std::string("{\"ok\":true,\"revision\":") + std::to_string(rev + 1) +
               ",\"sequence\":" + std::to_string(seq) + "}";
    }
    return "{\"ok\":false,\"error\":\"Unsupported operation\"}";
}

std::string LibraryAgentServer::process(const std::string &jsonLine) {
    std::lock_guard lock(dbMutex);
    if (!db)
        openCatalog();
    return handleRequest(jsonLine);
}

void LibraryAgentServer::acceptLoop() {
    while (running.load()) {
        writeHeartbeat();
        drainSpool();
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(listenFd, &fds);
        timeval tv{0, 200000};
        int ready = select(listenFd + 1, &fds, nullptr, nullptr, &tv);
        if (ready <= 0)
            continue;
        int client = accept(listenFd, nullptr, nullptr);
        if (client < 0)
            continue;
        std::string buffer;
        char chunk[1024];
        ssize_t n;
        while ((n = read(client, chunk, sizeof(chunk))) > 0) {
            buffer.append(chunk, chunk + n);
            auto nl = buffer.find('\n');
            if (nl != std::string::npos) {
                auto line = buffer.substr(0, nl);
                auto response = process(line);
                response.push_back('\n');
                write(client, response.data(), response.size());
                break;
            }
            if (buffer.size() > 1 << 20)
                break;
        }
        close(client);
    }
}

void LibraryAgentServer::start() {
    if (running.exchange(true))
        return;
    openCatalog();
    std::error_code ec;
    fs::remove(socketPath, ec);
    listenFd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (listenFd < 0)
        throw std::runtime_error("agent socket create failed");
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", socketPath.c_str());
    if (::bind(listenFd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0)
        throw std::runtime_error("agent socket bind failed");
    if (::listen(listenFd, 8) < 0)
        throw std::runtime_error("agent socket listen failed");
    writeHeartbeat();
    drainSpool();
    acceptThread = std::thread([this] { acceptLoop(); });
}

void LibraryAgentServer::stop() {
    if (!running.exchange(false))
        return;
    if (listenFd >= 0) {
        close(listenFd);
        listenFd = -1;
    }
    if (acceptThread.joinable())
        acceptThread.join();
    std::error_code ec;
    fs::remove(socketPath, ec);
    closeCatalog();
}

LibraryAgentClient::LibraryAgentClient(fs::path sock)
    : socketPath(sock.empty() ? defaultSocketPath() : std::move(sock)) {}

LibraryAgentClient::~LibraryAgentClient() { disconnect(); }

bool LibraryAgentClient::connect(int timeoutMs) {
    disconnect();
    fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return false;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", socketPath.c_str());
    // Simple connect; timeoutMs reserved for future non-blocking connect.
    (void)timeoutMs;
    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
        disconnect();
        return false;
    }
    return true;
}

void LibraryAgentClient::disconnect() {
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}

std::string LibraryAgentClient::request(const std::string &jsonLine) {
    if (fd < 0 && !connect())
        throw std::runtime_error("agent unavailable");
    auto payload = jsonLine;
    if (payload.empty() || payload.back() != '\n')
        payload.push_back('\n');
    if (write(fd, payload.data(), payload.size()) < 0)
        throw std::runtime_error("agent write failed");
    std::string response;
    char chunk[1024];
    ssize_t n;
    while ((n = read(fd, chunk, sizeof(chunk))) > 0) {
        response.append(chunk, chunk + n);
        if (response.find('\n') != std::string::npos)
            break;
    }
    disconnect();
    while (!response.empty() && (response.back() == '\n' || response.back() == '\r'))
        response.pop_back();
    return response;
}

} // namespace sketch::agent
