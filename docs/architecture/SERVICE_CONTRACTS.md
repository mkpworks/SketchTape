# Service contracts

**Phase:** 1  
**Headers:** `shared/domain/`, `shared/services/`

## Principles

- Domain types have no JUCE, AppKit, CloudKit, or SQLite imports.
- Services return `Result<T>` with typed `ServiceError`.
- UIs invoke commands and subscribe to change sequences; they do not run SQL or parse CloudKit records.
- Entitlements go through `EntitlementService` / `FeatureEntitlements` wrapping `FeatureManager`.

## Interfaces

| Service | Key operations |
| --- | --- |
| `LibraryService` | `registerAudio`, `list`, `get`, `changesSince`, `currentSequence` |
| `AnnotationService` | `updateTitle`, `updateDescription`, `setTagTexts` (revision-checked) |
| `SearchService` | `query(SearchRequest)` |
| `PreviewExportService` | `renderSelection` |
| `AnalyzerService` | `enqueue`, `available` (stubs until Phase 6) |
| `SyncService` | `status`, `requestSyncIfPermitted` (local-only until Phase 8) |
| `EntitlementService` | `hasFeature`, `editionName` |

## IPC / schema version

Protocol version negotiation lands with the Mac agent (Phase 3). Until then, in-process adapters call `sketch::libraryRequest` JSON v1 (`LegacyLibraryAdapter`).

## Change events

`ChangeEvent` carries `sequence`, `entityKind`, `entityId`, `op`. Events are invalidation notices; clients re-fetch summaries. Burst coalescing is agent-side (Phase 3).

## Tests

`tests/contracts/ServiceContracts.cpp` exercises in-memory conflict revisions, emoji tag filter text, change log monotonicity, and `FeatureEntitlements`.
