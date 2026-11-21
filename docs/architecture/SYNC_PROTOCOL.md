# Sync protocol (CloudKit)

## Rules

- Never sync the live SQLite file via iCloud Drive.
- Each device owns its SQLite store.
- Mac library agent owns the Mac `CKSyncEngine`; the iOS app owns its own.
- Sync portable logical records only.

## Portable vs device-local

**Portable:** asset IDs, titles, descriptions, tags/assignments, markers/segments, selected analysis summaries, tombstones, project membership.

**Device-local (never sync as authoritative elsewhere):** absolute paths, security-scoped bookmarks, mount UUIDs, XPC endpoints, window geometry, waveform caches, text-size preference, analyzer worker queues.

## Conflicts

- Tag assignments are independently addressable (OR-set / unique assignment ids).
- Field-level revisions for title/description; preserve losing text in history when same-field conflicts cannot merge.
- Deletes use tombstones with retention.

## Media policy

External folders are never auto-uploaded. Optional preview/full-audio CloudKit assets require explicit user policy (quota-aware). Default: metadata-only.

## Status

Implementation scaffold: `mobile-ios/`. Entitlements and TestFlight are **blocked** on Apple Developer credentials.
