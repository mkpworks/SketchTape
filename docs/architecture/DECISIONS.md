# Architecture decisions (ADRs)

## ADR-001 — Tape folders remain audio masters

**Decision:** Keep float32 CAF / WavPack tape directories as authoritative audio. SQLite indexes and syncs metadata; it never replaces the tape format.

**Why:** Working Logic workflow and recovery depend on the existing layout. Master spec forbids destructive rewrite.

## ADR-002 — One per-user Mac catalog (migrate from path-hashed catalogs)

**Decision:** Introduce a canonical catalog under Application Support while importing existing `Catalogs/<hash>.sqlite` rows. Asset IDs remain recording UUIDs.

**Why:** Master requires one live Mac library. Path-hashed catalogs break when roots relocate.

## ADR-003 — Desktop UI stays AppKit + WKWebView through Mac milestone

**Decision:** Do not rewrite the Library shell in SwiftUI for Phases 1–5. Native SwiftUI is required for the iOS app (Phase 8). Revisit desktop SwiftUI only if WebKit blocks bookmarks/drag/accessibility gates.

**Why:** Existing Library already delivers browse/search/preview; service boundary matters more than shell rewrite.

## ADR-004 — IPC: Unix-domain socket agent first; XPC later

**Decision:** Phase 3 ships `LibraryAgentServer` over a per-user Unix domain socket with WAL SQLite, `local_change_log`, and a durable registration spool (`shared/agent/`). XPC/SMAppService remains the preferred packaging end-state but is not required to unblock catalog authority. Signed Logic-hosted proof is still a manual gate. Never split into competing catalogs.

## ADR-005 — Optional Apple Intelligence adapters

**Decision:** Keep AU deployment at macOS 13. Music Understanding, Sound Analysis, and Foundation Models are weak-linked / availability-gated. FTS5 and manual tags always work without them.

## ADR-006 — Free/Pro unchanged; no Library edition

**Decision:** Continue `FeatureManager` masks. Only document future Library capabilities; do not invent prices or DRM.

## ADR-007 — Out-of-scope freeze list

Preserve but do not expand under this migration: image attachments, in-AU VideoCapture, Music playlist export, WavPack archive beyond maintenance. Defer Genmoji, system-audio productization, GarageBand/MainStage matrix, Final Cut automation to `docs/roadmap/DEFERRED.md`.
