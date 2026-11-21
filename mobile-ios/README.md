# SketchTape universal iOS / iPadOS

Phase 8 scaffold: one SwiftUI codebase for iPhone and iPad with local SQLite and CloudKit sync of portable records.

## Status

- App shell and Record / Search tabs are stubbed for Xcode project creation.
- No Logic for iPad AU in this migration.
- CloudKit mapping is documented in `docs/architecture/SYNC_PROTOCOL.md`.
- Building/signing requires an Apple Developer team and is **blocked** until credentials exist (`IMPLEMENTATION_STATUS.md`).

## Layout

```
mobile-ios/
  README.md
  SketchTapeMobile/
    SketchTapeMobileApp.swift
    RecordView.swift
    SearchView.swift
    SettingsView.swift
    LocalStore.swift
```

Open these sources in a new multiplatform iOS 17+ App target named SketchTape when provisioning is available.
