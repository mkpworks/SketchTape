#include "../../shared/storage/SchemaMigration.h"
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <sqlite3.h>
#include <string>

namespace fs = std::filesystem;

static void fail(const std::string &message) {
    std::cerr << message << "\n";
    std::exit(1);
}

static void exec(sqlite3 *db, const char *sql) {
    char *err = nullptr;
    int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    std::string message = err ? err : "sql failed";
    sqlite3_free(err);
    if (rc != SQLITE_OK)
        fail(std::string("SQL error: ") + message);
}

static int version(sqlite3 *db) {
    sqlite3_stmt *s = nullptr;
    if (sqlite3_prepare_v2(db, "PRAGMA user_version", -1, &s, nullptr) != SQLITE_OK)
        fail("version prepare");
    if (sqlite3_step(s) != SQLITE_ROW) {
        sqlite3_finalize(s);
        fail("version step");
    }
    int v = sqlite3_column_int(s, 0);
    sqlite3_finalize(s);
    return v;
}

static int count(sqlite3 *db, const char *sql) {
    sqlite3_stmt *s = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &s, nullptr) != SQLITE_OK)
        fail("count prepare");
    if (sqlite3_step(s) != SQLITE_ROW) {
        sqlite3_finalize(s);
        fail("count step");
    }
    int n = sqlite3_column_int(s, 0);
    sqlite3_finalize(s);
    return n;
}

int main() {
    auto dir = fs::temp_directory_path() / "sketchtape-schema-mig";
    std::error_code ec;
    fs::remove_all(dir, ec);
    if (!fs::create_directories(dir, ec))
        fail(std::string("create_directories failed: ") + ec.message());
    auto path = dir / "test.sqlite";

    sqlite3 *db = nullptr;
    int openRc = sqlite3_open(path.c_str(), &db);
    if (openRc != SQLITE_OK || !db)
        fail(std::string("sqlite3_open failed: ") + std::to_string(openRc) + " path=" + path.string());

    sketch::storage::migrateCatalog(db); // empty → v3
    if (version(db) != sketch::storage::kCatalogUserVersion)
        fail("expected user_version 3 after empty migrate");

    exec(db,
         "INSERT INTO recordings(id,path,project,created,title,bytes,seconds,favorite,json,missing) "
         "VALUES('rec-1','/tmp/tapes/one','proj-a','2026-01-01T00:00:00Z','Piano café 🎹',"
         "100,1.5,1,'{}',0);");
    sketch::storage::importLegacyRecordings(db);
    if (count(db, "SELECT COUNT(*) FROM audio_assets WHERE id='rec-1'") != 1)
        fail("audio_assets import missing");
    if (count(db, "SELECT COUNT(*) FROM asset_locations WHERE asset_id='rec-1'") != 1)
        fail("asset_locations import missing");
    if (count(db, "SELECT COUNT(*) FROM annotations WHERE asset_id='rec-1'") != 1)
        fail("annotations import missing");

    auto seq1 = sketch::storage::appendChangeLog(db, "asset", "rec-1", "created");
    auto seq2 = sketch::storage::appendChangeLog(db, "asset", "rec-1", "updated");
    if (seq2 != seq1 + 1)
        fail("change log not monotonic");
    if (sketch::storage::currentChangeSequence(db) != seq2)
        fail("currentChangeSequence mismatch");

    sketch::storage::migrateCatalog(db);
    if (version(db) != 3)
        fail("re-migrate changed version");
    if (count(db, "SELECT COUNT(*) FROM audio_assets") != 1)
        fail("re-migrate duplicated assets");

    sqlite3_stmt *s = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT title FROM audio_assets WHERE id='rec-1'", -1, &s, nullptr) !=
        SQLITE_OK)
        fail("title prepare");
    if (sqlite3_step(s) != SQLITE_ROW)
        fail("title step");
    std::string title = (const char *)sqlite3_column_text(s, 0);
    sqlite3_finalize(s);
    if (title.find("🎹") == std::string::npos)
        fail("emoji title lost");

    sqlite3_close(db);
    db = nullptr;

    auto path2 = dir / "legacy-v2.sqlite";
    openRc = sqlite3_open(path2.c_str(), &db);
    if (openRc != SQLITE_OK || !db)
        fail(std::string("sqlite3_open legacy failed: ") + std::to_string(openRc));
    exec(db,
         "CREATE TABLE recordings(id TEXT PRIMARY KEY, path TEXT NOT NULL UNIQUE, "
         "project TEXT NOT NULL, created TEXT NOT NULL, title TEXT NOT NULL, bytes INTEGER NOT NULL, "
         "seconds REAL NOT NULL, favorite INTEGER NOT NULL, json TEXT NOT NULL, missing INTEGER NOT "
         "NULL DEFAULT 0);"
         "CREATE VIRTUAL TABLE search USING fts5(id UNINDEXED, text);"
         "PRAGMA user_version=2;");
    exec(db,
         "INSERT INTO recordings VALUES('r2','/p','pr','2026-02-01T00:00:00Z','riff',10,0.5,0,'{}',0);");
    sketch::storage::migrateCatalog(db);
    if (version(db) != 3)
        fail("legacy v2 did not migrate to 3");
    if (count(db, "SELECT COUNT(*) FROM audio_assets WHERE id='r2'") != 1)
        fail("legacy recording not imported");
    sqlite3_close(db);

    std::cout << "schema_migration ok\n";
    return 0;
}
