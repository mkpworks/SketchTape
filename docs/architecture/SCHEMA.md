# Schema — current and target

## Current catalog (user_version = 3)

Location: `~/Library/Application Support/Sketch Tape/Catalogs/<sha256(root)>.sqlite`  
(Canonical per-user catalog consolidation remains Phase 3 agent work.)

Legacy v2 tables retained:

```sql
-- recordings: one row per tape UUID
-- path UNIQUE, project, created, title, bytes, seconds, favorite, json, missing
-- FTS5 search(id UNINDEXED, text)
-- images / image_links / image_tags / image_search (attachments)
```

Phase 2 additive tables (see `shared/storage/SchemaMigration.cpp`): `schema_migrations`, `projects`, `audio_assets`, `asset_locations`, `library_sources`, `segments`, `tags`, `tag_assignments`, `annotations`, `analysis_jobs`, `local_change_log`, `tombstones`.

Authoritative human fields also live in per-tape `library-v1.json` (revisioned) and library-root `projects-v1.json` / `collections-v1.json`.

Library JSON ops `currentSequence` / `changesSince` expose the change log.

## Remaining migrations (Phase 3+)

Continue toward master §5 without deleting legacy tables until dual-read is proven:

| Entity | Role |
| --- | --- |
| `schema_migrations` | Idempotent migration IDs |
| `audio_assets` | Stable asset ID (= recording UUID for legacy tapes) |
| `asset_locations` | Device-local paths, bookmarks, availability |
| `library_sources` | Referenced folders (Phase 5) |
| `projects` | Logical projects |
| `segments` | Time ranges / virtual clips |
| `tags` / `tag_assignments` | Stable tag IDs + Unicode display text |
| `annotations` | Title/notes provenance |
| `jobs` | Scan/analyze/export/sync |
| `local_change_log` | Monotonic `change_sequence` |
| `tombstones` | Logical deletes |
| `entitlement_state` | Mirror of license/edition (optional) |

FTS5 continues to index titles, notes, tags, marker/idea text. Structured musical fields land in typed columns when analyzers exist.

## Migration rules

1. Backup Application Support catalogs and the recording root first.
2. Additive DDL only where possible; keep `recordings` readable during transition.
3. Import `library-v1.json` into annotations/tags with revision checks.
4. Never delete CAF/WavPack or marker sidecars on schema failure.
