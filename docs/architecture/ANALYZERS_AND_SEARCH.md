# Analyzers and search

## Analyzers

| ID | Status | Notes |
| --- | --- | --- |
| `dsp.v1` | Implemented | Peak/RMS prefix metrics (`shared/analyzers/DspAnalyzer.cpp`) |
| `soundanalysis.v1` | Stub / unavailable | Adapter interface ready; requires SoundAnalysis + capability check |
| `musicunderstanding.v1` | Stub / unavailable | Requires Music Understanding SDK; optional on macOS 13 deploy target |

Jobs persist in `analysis_jobs`. Observations store provenance (`analyzer_id`, `model_version`, `source_kind`). User tags/notes are never overwritten.

## Search

One `SearchService` / `searchLibrary` path for all UIs.

1. Grammar fallback `parseQuery` extracts key/instrument/acoustic/relative-date hints without LLM SQL.
2. FTS5 lexical candidates from titles, notes, tags, markers.
3. Structured filters (project, favorites, dates, tag IDs).
4. Optional Foundation Models query interpretation when available (Phase 7 partial — not required for Free offline use).
5. Ranking prefers user tags, then title, then weak acoustic hints; evidence strings are grounded.

Evaluation fixture seeds: guitar riffs, metallic grinding SFX, emoji `🔥`, relative dates, AI-disabled path.
