#include "SchemaMigration.h"
#include <stdexcept>
#include <string>

namespace sketch::storage {
namespace {

void exec(sqlite3 *db, const char *sql) {
    char *err = nullptr;
    int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    std::string message = err ? err : "Schema migration failed";
    sqlite3_free(err);
    if (rc != SQLITE_OK)
        throw std::runtime_error(message);
}

int userVersion(sqlite3 *db) {
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, "PRAGMA user_version", -1, &stmt, nullptr) != SQLITE_OK)
        throw std::runtime_error("Cannot read user_version");
    int version = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        version = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return version;
}

void ensureV2(sqlite3 *db) {
    exec(db,
         "CREATE TABLE IF NOT EXISTS recordings(id TEXT PRIMARY KEY, path TEXT NOT NULL UNIQUE, "
         "project TEXT NOT NULL, created TEXT NOT NULL, title TEXT NOT NULL, bytes INTEGER NOT NULL, "
         "seconds REAL NOT NULL, favorite INTEGER NOT NULL, json TEXT NOT NULL, missing INTEGER NOT "
         "NULL DEFAULT 0);"
         "CREATE INDEX IF NOT EXISTS recording_project ON recordings(project,created);"
         "CREATE VIRTUAL TABLE IF NOT EXISTS search USING fts5(id UNINDEXED, text);"
         "CREATE TABLE IF NOT EXISTS images(id TEXT PRIMARY KEY, metadata_path TEXT NOT NULL, "
         "relative_path TEXT NOT NULL, created_at TEXT NOT NULL, updated_at TEXT NOT NULL, "
         "title TEXT NOT NULL, caption TEXT NOT NULL, width INTEGER NOT NULL, height INTEGER NOT NULL, "
         "size_bytes INTEGER NOT NULL, sha256 TEXT NOT NULL, mime_type TEXT NOT NULL, "
         "thumbnail_path TEXT NOT NULL, source_type TEXT NOT NULL, json TEXT NOT NULL, "
         "missing INTEGER NOT NULL DEFAULT 0);"
         "CREATE TABLE IF NOT EXISTS image_links(id TEXT PRIMARY KEY, image_id TEXT NOT NULL, "
         "target_type TEXT NOT NULL, target_id TEXT NOT NULL, recording_id TEXT NOT NULL DEFAULT '', "
         "tape_frame INTEGER, timing_provenance TEXT NOT NULL, created_at TEXT NOT NULL);"
         "CREATE TABLE IF NOT EXISTS image_tags(image_id TEXT NOT NULL, tag TEXT NOT NULL COLLATE NOCASE, "
         "PRIMARY KEY(image_id,tag));"
         "CREATE VIRTUAL TABLE IF NOT EXISTS image_search USING fts5(id UNINDEXED,text);");
}

void ensureV3(sqlite3 *db) {
    exec(db,
         "CREATE TABLE IF NOT EXISTS schema_migrations("
         "id TEXT PRIMARY KEY, applied_at TEXT NOT NULL);"
         "CREATE TABLE IF NOT EXISTS projects("
         "id TEXT PRIMARY KEY, name TEXT NOT NULL, created_at TEXT NOT NULL, updated_at TEXT NOT NULL, "
         "revision INTEGER NOT NULL DEFAULT 1);"
         "CREATE TABLE IF NOT EXISTS audio_assets("
         "id TEXT PRIMARY KEY, origin TEXT NOT NULL DEFAULT 'tape', title TEXT NOT NULL, "
         "media_kind TEXT NOT NULL DEFAULT 'audio', duration_seconds REAL NOT NULL DEFAULT 0, "
         "format TEXT NOT NULL DEFAULT '', sample_rate REAL NOT NULL DEFAULT 0, "
         "channels INTEGER NOT NULL DEFAULT 0, created_at TEXT NOT NULL, "
         "recording_at TEXT, status TEXT NOT NULL DEFAULT 'ready', "
         "favorite INTEGER NOT NULL DEFAULT 0, project_id TEXT NOT NULL DEFAULT '', "
         "revision INTEGER NOT NULL DEFAULT 1);"
         "CREATE TABLE IF NOT EXISTS asset_locations("
         "id TEXT PRIMARY KEY, asset_id TEXT NOT NULL, kind TEXT NOT NULL DEFAULT 'managed', "
         "root_source_id TEXT NOT NULL DEFAULT '', absolute_path TEXT NOT NULL, "
         "relative_path TEXT NOT NULL DEFAULT '', volume_id TEXT NOT NULL DEFAULT '', "
         "bookmark BLOB, available INTEGER NOT NULL DEFAULT 1, "
         "fingerprint TEXT NOT NULL DEFAULT '', UNIQUE(asset_id, absolute_path));"
         "CREATE INDEX IF NOT EXISTS asset_locations_asset ON asset_locations(asset_id);"
         "CREATE TABLE IF NOT EXISTS library_sources("
         "id TEXT PRIMARY KEY, display_name TEXT NOT NULL, root_path TEXT NOT NULL, "
         "bookmark BLOB, scan_status TEXT NOT NULL DEFAULT 'idle', "
         "last_scan_at TEXT, error TEXT NOT NULL DEFAULT '');"
         "CREATE TABLE IF NOT EXISTS segments("
         "id TEXT PRIMARY KEY, asset_id TEXT NOT NULL, start_frame INTEGER NOT NULL, "
         "end_frame INTEGER NOT NULL, name TEXT NOT NULL DEFAULT '', "
         "kind TEXT NOT NULL DEFAULT 'clip', revision INTEGER NOT NULL DEFAULT 1);"
         "CREATE INDEX IF NOT EXISTS segments_asset ON segments(asset_id, start_frame);"
         "CREATE TABLE IF NOT EXISTS tags("
         "id TEXT PRIMARY KEY, display_text TEXT NOT NULL, normalized TEXT NOT NULL, "
         "description TEXT NOT NULL DEFAULT '', UNIQUE(normalized));"
         "CREATE TABLE IF NOT EXISTS tag_assignments("
         "id TEXT PRIMARY KEY, tag_id TEXT NOT NULL, target_kind TEXT NOT NULL, "
         "target_id TEXT NOT NULL, origin TEXT NOT NULL DEFAULT 'user', "
         "revision INTEGER NOT NULL DEFAULT 1, "
         "UNIQUE(tag_id, target_kind, target_id));"
         "CREATE TABLE IF NOT EXISTS annotations("
         "asset_id TEXT PRIMARY KEY, title TEXT NOT NULL DEFAULT '', "
         "notes TEXT NOT NULL DEFAULT '', status TEXT NOT NULL DEFAULT '', "
         "revision INTEGER NOT NULL DEFAULT 1, updated_at TEXT NOT NULL);"
         "CREATE TABLE IF NOT EXISTS analysis_jobs("
         "id TEXT PRIMARY KEY, asset_id TEXT NOT NULL, analyzer_id TEXT NOT NULL, "
         "status TEXT NOT NULL, priority INTEGER NOT NULL DEFAULT 0, "
         "attempt_count INTEGER NOT NULL DEFAULT 0, last_error TEXT NOT NULL DEFAULT '', "
         "created_at TEXT NOT NULL, updated_at TEXT NOT NULL);"
         "CREATE TABLE IF NOT EXISTS local_change_log("
         "sequence INTEGER PRIMARY KEY AUTOINCREMENT, "
         "entity_kind TEXT NOT NULL, entity_id TEXT NOT NULL, "
         "op TEXT NOT NULL, created_at TEXT NOT NULL);"
         "CREATE TABLE IF NOT EXISTS tombstones("
         "id TEXT PRIMARY KEY, entity_kind TEXT NOT NULL, entity_id TEXT NOT NULL, "
         "deleted_at TEXT NOT NULL, retention_until TEXT);"
         "INSERT OR IGNORE INTO schema_migrations(id, applied_at) "
         "VALUES('v3_normalized_core', datetime('now'));");
}

} // namespace

void migrateCatalog(sqlite3 *db) {
    if (!db)
        throw std::runtime_error("migrateCatalog: null db");
    exec(db, "PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;");
    int version = userVersion(db);
    if (version > kCatalogUserVersion)
        throw std::runtime_error("Catalog was created by a newer SketchTape");
    exec(db, "BEGIN IMMEDIATE;");
    try {
        if (version < 2)
            ensureV2(db);
        if (version < 3)
            ensureV3(db);
        if (version < kCatalogUserVersion) {
            std::string pragma = "PRAGMA user_version=" + std::to_string(kCatalogUserVersion);
            exec(db, pragma.c_str());
        }
        exec(db, "COMMIT;");
    } catch (...) {
        sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
        throw;
    }
    if (version < 3 || version == 0)
        importLegacyRecordings(db);
}

int64_t appendChangeLog(sqlite3 *db, const std::string &entityKind, const std::string &entityId,
                        const std::string &op) {
    sqlite3_stmt *stmt = nullptr;
    const char *sql =
        "INSERT INTO local_change_log(entity_kind, entity_id, op, created_at) "
        "VALUES(?,?,?,datetime('now'))";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK)
        throw std::runtime_error("appendChangeLog prepare failed");
    sqlite3_bind_text(stmt, 1, entityKind.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, entityId.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, op.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        sqlite3_finalize(stmt);
        throw std::runtime_error("appendChangeLog insert failed");
    }
    sqlite3_finalize(stmt);
    return sqlite3_last_insert_rowid(db);
}

int64_t currentChangeSequence(sqlite3 *db) {
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT IFNULL(MAX(sequence),0) FROM local_change_log", -1, &stmt,
                           nullptr) != SQLITE_OK)
        throw std::runtime_error("currentChangeSequence prepare failed");
    int64_t seq = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        seq = sqlite3_column_int64(stmt, 0);
    sqlite3_finalize(stmt);
    return seq;
}

void importLegacyRecordings(sqlite3 *db) {
    exec(db,
         "INSERT OR IGNORE INTO audio_assets("
         "id, origin, title, media_kind, duration_seconds, format, sample_rate, channels, "
         "created_at, recording_at, status, favorite, project_id, revision) "
         "SELECT id, 'tape', title, 'audio', seconds, '', 0, 0, created, created, "
         "CASE WHEN missing=0 THEN 'ready' ELSE 'missing' END, favorite, project, 1 "
         "FROM recordings;");
    exec(db,
         "INSERT OR IGNORE INTO asset_locations("
         "id, asset_id, kind, absolute_path, available) "
         "SELECT id || ':loc', id, 'managed', path, CASE WHEN missing=0 THEN 1 ELSE 0 END "
         "FROM recordings;");
    exec(db,
         "INSERT OR IGNORE INTO annotations(asset_id, title, notes, status, revision, updated_at) "
         "SELECT id, title, '', '', 1, created FROM recordings;");
    // Tag text import from JSON is handled by library refresh; normalized tags table fills later.
}

} // namespace sketch::storage
