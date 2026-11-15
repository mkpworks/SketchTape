# Library request checklist

Status is deliberately conservative: a feature with implementation but missing requested acceptance coverage is not marked complete. See `library-implementation.md` for formats, lock order, launch steps and limitations, and `library-request.md` for the complete supplied requirement text.

## Phase tracking

- [x] Phase 0: inspect working tree, preserve existing edits, map CAF/identity/locking/list dependencies, run baseline (6/6 tests).
- [ ] Phase 1 complete: core UUID association, default project filter and durable annotations implemented/tested; complete project registry, rename propagation, plugin annotation UI, and host copy/rename/multi-instance acceptance remain.
- [ ] Phase 2 complete: v1 SQLite/FTS5, pagination, idempotent refresh, relocation, duplicates, missing assets, corruption recovery implemented; normalized auxiliary tables, future migration fixtures, broader concurrency/scale coverage remain.
- [ ] Phase 3 complete: accepted/committed payloads, background tape/project/library totals, volume availability, configurable thresholds and existing reserve implemented; multi-writer rate estimates, conversion-threshold coordination and physical low-space tests remain.
- [ ] Phase 4 complete: native AppKit/Swift/WebKit application, typed/versioned operation envelope, search, annotations, waveform, markers/Ideas and playback implemented; full Browse/Manage UI and host-launch acceptance remain.
- [ ] Phase 5 complete: verified WavPack, shared frame reader, exclusive leases, durable publication, cancellation and persisted batch jobs implemented; comprehensive crash injection, long archive/seek performance and actual Logic drag tests remain.
- [ ] Phase 6 complete: non-destructive AAC 128/192/256 service (256 UI), exact decoded-length validation and WAV export implemented; destructive AAC replacement, ALAC, selected PCM output format, naming patterns and AAC-as-master remain unimplemented.
- [ ] Phase 7 complete: ordered portable cross-project collections, create/edit/delete/add/remove/reorder/preview implemented; duplicate collection, artwork, genre/year, per-item titles/disc metadata and ten-item UI acceptance remain.
- [ ] Phase 8 complete: local Music playlist/album automation, existing playlists, metadata, persistent IDs/history, duplicate avoidance and ordering checks implemented/tested with a double; actual Music, file tagging/artwork, richer update workflow and persistent Music jobs remain.
- [ ] Phase 9 complete: nine automated tests pass; full host/volume/crash/scale matrix remains.

## Coverage of every specification section

| Spec section | Current coverage | Outstanding work |
| --- | --- | --- |
| 1 Assignment | Existing repo expanded incrementally; callback untouched | Full requested product not finished |
| 2 Baseline | Existing six tests retained; identifiers/storage/timing contracts preserved | Actual Logic regression; Infinity Shelf reconciliation with pre-existing working-tree changes |
| 3 Product screens | Record retained; standalone browsing and management in one window | Full separate Browse/Manage affordances |
| 4 Standalone | Native Swift/AppKit, bundled HTML/JS, async bridge, independent launch/playback, URL scope | Bootstrap intentionally replaced with local CSS; production distribution |
| 5 Project identity | Distinct persistent UUID, explicit join/fork/copy, bulk tape reassignment, legacy unassigned | Complete registry/descriptions/location/instance association model and host acceptance |
| 6 Metadata | Identity, UTC/timezone, source representation, frames/rate/channels, sizes, annotations, timing provenance/changes | Complete technical asset/checksum/original-location summaries and indexed timing fields |
| 7 Audio compatibility | Native CAF retained for capture; float32 WAV/RF64/BWF and archived reader | Real Logic drag/placement verification |
| 8 Catalog | SQLite WAL v1/FTS5, bindings, short transactions, local location, rebuild | Full normalized auxiliary tables; collection FTS; future migrations and multi-process load tests |
| 9 Record storage UI | Accepted estimate versus committed payload; project/library/free-space presentation | Long-session/multi-instance visual acceptance |
| 10 Storage protection | Threshold preferences; existing hard reserve; conservative conversion free-space check | Cross-job reservations, critical-threshold suspension, combined rate estimate |
| 11 Quick Browse | Async plugin list, project default, added title/size/encoding/tags columns; standalone search | Plugin search/annotations/bulk workflow; full sort/selection/column customization |
| 12 Manage | Details/annotations/markers/Ideas/waveform/storage/actions/jobs | Complete asset/history inspector, missing-media repair controls |
| 13 Preview | Standalone play/pause/stop/seek, waveform/marker navigation, native device conversion | WavPack direct streaming, unfinished-prefix preview, missing cache rebuild |
| 14 Compression | Pure float32 WavPack, bit comparison, safety leases, fsync publication/cancellation/batches | Destructive AAC; all crash boundaries; configurable conversion reserves |
| 15 Stable recording identity | UUID/timing/markers/Ideas/sidecars survive archive; exports untouched | External dependency tracking beyond retaining exports |
| 16 Export | Float32 WAV/RF64 and AAC quality service, unique names, batch jobs | ALAC, selected PCM representation, naming patterns, explicit export/cache cleanup |
| 17 Collections | Portable ordered UUID membership, artist/description, CRUD/reorder/remove/preview | Artwork, genre/year, duplicate, title/disc overrides, aggregate collection storage UI |
| 18 Music modes | New/existing playlist, personal album fields, repeat export uses saved IDs | Multi-destination histories and full replace/update policy |
| 19 Music implementation | Native AppleScript, permission/error reporting, retained source copies, local IDs/order checks | Actual Music tests, pre-import file tagging, artwork, durable Music queue/cancel |
| 20 Sync | Explicit local-only success; no claim of cloud/iPhone availability | Current cloud-limit warning and real sync verification |
| 21 Bulk/jobs | Favorites/add tags/project/collection, WAV/AAC/archive jobs; statuses/errors/cancel/interruption | Remove tags/status/delete/reveal bulk operations, all-filtered selection, Music jobs |
| 22 Markers/Ideas | Original edit schema remains authoritative; navigation/search summaries | Full metadata inspector and original Infinity Shelf host acceptance |
| 23 Storage reports | Indexed counts/bytes/duration/free space; per-tape master/export/cache bytes; plugin deduplicates hardlinks | Complete dashboard, per-category totals/filters, archive savings and stale-state reconciliation UI |
| 24 Search/annotation | FTS titles/notes/projects/tracks/tags/markers/Ideas; debounced autosave/revision conflicts | Advanced filters, collection-name search, conflict resolution beyond reload |
| 25 Portability/recovery | Durable sidecars/collections, missing/relocated/duplicate tapes, missing/corrupt catalog rebuild | Orphan conversion cleanup, full fault injection, external-drive acceptance |
| 26 Threading | Callback unchanged; dedicated reader/query/job/status workers; documented lock order | Heavy-library throughput and pathological IO/host stress |
| 27 Build/deploy | Separate target/install script, ad hoc signing, AU IDs preserved | Notarization/sandbox/App Group production design |
| 28 Phases | Incremental buildable components and this checklist | All unchecked phase acceptance above |
| 29 Tests | Six original tests + library/media/Music double | Exhaustive requested test matrix and real host sessions |
| 30 End-to-end | See scenario matrix below | All host-dependent and unimplemented scenarios |
| 31 Standards | Dark native-style UI, accessible native controls, background work; no DAW/video expansion | Keyboard range selection, large-library performance and complete accessibility QA |
| 32 Documentation | Architecture/formats/build/permissions/recovery/tests/checklist added | Keep updated as remaining capabilities ship |
| 33 Delivery | Source/build/tests/report and explicit limitations delivered | Full completion report awaits remaining features/acceptance |
| 34 Vision | Working library/organization/lossless core | Complete requested experience still in progress |

## End-to-end scenarios

| Scenario | Verified now | Remaining acceptance |
| --- | --- | --- |
| A Normal recording | Recorder/processor regression and unchanged callback | New build in Logic, recording/storage UI, marker and drag |
| B Project browse | Persisted project UUID and default-checked filter covered in processor test | Two real Logic projects, rename/copy and multiple instances |
| C Standalone management | Actual app launch/relaunch, 47 existing tapes indexed, search/details/waveform controls visible; sidecar persistence/rebuild automated | Audition and annotation relaunch workflow on disposable user-session fixtures |
| D Lossless archive | Mono/stereo special float values, bit-exact full decode/seek/WAV, preserved marker/UUID, live-reader/writer refusal, cancellation | Long files, process-kill fault injection and Logic drag of restored WAV |
| E Destructive compression | Not implemented; AAC export preserves source | AAC current-master reader, irreversible confirmation/transaction/temporal validation |
| F My Banana playlist | Two-track automation double with ordered import, metadata, repeat-export deduplication | Ten actual Music imports and local playlist verification |
| G Personal album | Artist/album/album-artist/track numbering tested with double | Artwork/year/genre/per-track overrides and actual album grouping |
| H Index recovery | Deleted and corrupted catalog recovery, annotations/collection persistence, relocation/duplicate detection | Full copied library/external-drive recovery exercise |
| I Almost full | Existing recorder reserve tests retained; conversion preflight implemented | Physical/simulated threshold crossing across multiple active writers/jobs |
