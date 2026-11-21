#pragma once
#include <sqlite3.h>
#include <string>

namespace sketch::storage {

// Catalog user_version history:
// 0/1 → 2: recordings + images (legacy Library.mm)
// 2 → 3: additive normalized entities + local_change_log (Phase 2)
inline constexpr int kCatalogUserVersion = 3;

// Applies additive migrations. Safe to call on every open. Throws std::runtime_error.
void migrateCatalog(sqlite3 *db);

// Records a change-log row inside an open transaction. Returns new sequence.
int64_t appendChangeLog(sqlite3 *db, const std::string &entityKind, const std::string &entityId,
                        const std::string &op);

int64_t currentChangeSequence(sqlite3 *db);

// Copies rows from legacy `recordings` into audio_assets / asset_locations / annotations / tags
// when those tables are empty for a given id. Idempotent.
void importLegacyRecordings(sqlite3 *db);

} // namespace sketch::storage
