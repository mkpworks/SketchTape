# Acceptance results

**Date:** 21 November 2026  
**Host:** macOS 27.2, Xcode 27.2 present (license acceptance may block full CMake reconfigure in some shells)

## Automated

| Suite | Result | Notes |
| --- | --- | --- |
| ctest engine, long_caf, processor, recovery, marker_edits, recording_state, features, video_clock, library, images | Pass | Baseline + after Library.mm schema v3 |
| media | Fail | Pre-existing AAC encoder |
| music_automation_double | Fail | Pre-existing Music simulation |
| clipboard | Fail | Pre-existing native bitmap |
| service_contracts | Pass | Phase 1 |
| schema_migration | Pass | Phase 2 |
| library_agent | Pass | Phase 3 (requires non-sandbox for UDS) |
| analyzers | Pass | Phase 6 DSP + stubs |
| search_plan | Pass | Phase 7 grammar parser |

## Manual / blocked

| Check | Status |
| --- | --- |
| `auval -v aufx SkTp SkAu` | Blocked / fail in this environment (“didn't find the component” despite installed bundle) — re-run after `install-local.sh` + registrar refresh with agreed Xcode license |
| Logic live AU↔desktop change propagation | Not exercised in this session — agent + `changesSince` polling implemented; requires Logic host test |
| Finder/Logic drag of exportSelection | Not exercised — `exportSelection` / existing AU drag paths present |
| CloudKit two-device offline merge | Blocked — no entitlements / devices |
| iOS TestFlight | Blocked — scaffold only |
| Signed/notarized PKG | Blocked — credentials pending |

## Free/Pro

`Features.h` unchanged commercially: only `videoCapture` is Pro-only. Development builds still enable all features. No Library edition introduced.
