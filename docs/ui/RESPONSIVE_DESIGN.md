# Responsive design

## Navigation

- **Desktop Library / AU companion web shell:** primary pages are **Record** (browse + capture context) and **Search**. Settings is tertiary.
- **iOS (Phase 8):** the same two pages in SwiftUI; width drives layout, not `isPad`.

## Text size

Exactly one control: Settings → Text size slider, 75%–200%. Stored in `localStorage` key `sketchtape.textSize` on Mac (device-local). Does not sync via CloudKit. Changing the slider must not stop playback or recording.

## Reflow

- Narrow (&lt;900px): sidebar stacks above the browser; controls wrap.
- Wide: sidebar + grid; richer metadata on cards.
- Essential actions remain reachable; overflow uses menus/dialogs.

## State preservation

Resize, text-scale, sort, and filter changes keep query, selection, and preview cursor where semantics allow.
