# Gap matrix — master specification vs as-built

**Spec:** SketchTape Master Development Specification v1.0 (21 Nov 2026)  
**Baseline:** [AS_BUILT_INVENTORY.md](AS_BUILT_INVENTORY.md)  
**Statuses:** `exists` | `partial` | `missing` | `blocked`

Older proposal [docs/shared-recording-editor-plan.md](../shared-recording-editor-plan.md) (GarageBand/MainStage/system taps/WebKit workspace) is **out of scope** for this migration.

| Spec area | Status | Evidence / notes |
| --- | --- | --- |
| §0 One shared logical library | partial | Tapes + SQLite `recordings`; not unified asset/segment model |
| §0 One live Mac library (AU↔desktop auto) | partial | Shared root + catalog; no change-sequence subscription / agent |
| §0 Offline-first mobile + CloudKit | missing / blocked | No iOS target; needs entitlements + Apple account |
| §0 Separate logic from UI | partial | `recorder` / `Library.mm` vs UI; ops still ad hoc JSON |
| §0 Two primary pages Record/Search | partial | Library web has Library/Search/Settings; AU is transport-centric |
| §0 Analyze broadly | missing | No Music Understanding / Sound Analysis / DSP pipeline |
| §0 Creative NL search | partial | FTS5 keywords only |
| §0 Referenced external libraries | missing | Single writable root scan |
| §0 Universal drag/export | partial | AU selection drag + WAV export; library whole-file jobs |
| §0 Plain text/emoji tags | partial | Tags as text in `library-v1.json` / FTS; no stable tag_id table |
| §0 Preserve Free/Pro flags | exists | `src/Features.h`, `src/License.cpp` |
| §0 Privacy / non-blocking record | exists | RT path free of SQL/IPC; local-first docs |
| §2.1 Inventory + gap docs | exists | This file + AS_BUILT_INVENTORY |
| §3 Shared domain/services modules | missing → Phase 1 | Planned `shared/` contracts |
| §4 Mac library agent + IPC | missing → Phase 3 | Companion is video helper, unbuilt |
| §4 Change log / subscribe | missing → Phase 2–3 | |
| §4 Crash-safe registration spool | missing → Phase 3 | Disk finalize exists; catalog spool does not |
| §5 Normalized schema | partial → Phase 2 | Catalog user_version=2 recordings/images |
| §6 CloudKit sync protocol | missing → Phase 8 | |
| §7 Sources / bookmarks / FSEvents | missing → Phase 5 | |
| §8 Preserve recorder semantics | exists | Do not regress |
| §8 Virtual clips + drag contract | partial → Phase 5 | |
| §9 Analyzer subsystem | missing → Phase 6 | |
| §10 Unified search service | partial → Phase 7 | |
| §11 Responsive UI + one Text Size slider | partial → Phase 4 | No text-size slider today |
| §12 Logic AU | exists | Keep bundle IDs |
| §12 Standalone macOS | partial | Library app works without Logic |
| §12 Universal iOS app | missing → Phase 8 | |
| §12 Final Cut host matrix | blocked | Smoke later; not release blocker |
| §13 Signing / notarization | partial | Scripts exist; credentials pending |
| §14 Acceptance / perf harness | partial | ctest + manual AU steps |
| Image/Genmoji subsystem | out of scope | Existing images preserved; do not extend for this migration |
| Apple Music playlist export | exists (legacy) | Freeze; master non-goal for new work |
| In-AU VideoCapture | exists (legacy) | Preserve; do not expand under this migration |

## Conflicts flagged

1. **Catalog path hashing** vs master “one per-user catalog” — migrate by import, keep asset IDs.
2. **WebKit Library UI** vs preferred SwiftUI — keep WebKit through Mac milestone (`DECISIONS.md`).
3. **ARCHITECTURE.md companion narrative** vs in-process `VideoCapture.mm` — inventory corrects this.
4. **auval** on this host: component present under `~/Library/Audio/Plug-Ins/Components/` but validation reported “didn't find the component” with Xcode 27.2 / macOS 27.2 — treat as **blocked / environment**, re-run after reinstall + AudioComponentRegistrar refresh.

## Baseline test evidence

2026-11-21: 10/13 ctest passed; media, music_automation_double, clipboard failed (pre-existing).
