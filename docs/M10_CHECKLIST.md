# M10 — Resolve two-way link and timeline interchange

Plan: [POST_PRODUCTION_ROADMAP.md § M10](POST_PRODUCTION_ROADMAP.md#m10--resolve-two-way-link-and-timeline-interchange). Baseline `f0a55a7`. Spike evidence: [verification/m10/resolve-api.json](verification/m10/resolve-api.json).

```text
		✓  Spike     Live 21.1.2 read-only probe recorded; DF timecode round-trip exact
		✓  Bridge    Persistent serve mode (Python) + ResolveSession (C++), tested
		✓  Spots     Link/anchor, marker→spot merge, follow/send playhead, ruler lane
		✓  Files     FCPXML 1.10 + OTIO writers, OTIO reader, import/export ops
		✓  Replace   Versioned replace through the transfer pipeline, read-back verified
		✓  Verify    Targeted suites + receiver sessions at 23.976, 25, 29.97 DF
```

## Implemented

- **M10.1 Bridge v2.**
  - **Bridge script:** `resources/resolve/transfer.py --serve` reads one JSON request per line and answers with the same `id`. The one-shot mode is unchanged.
  - **New operations:** `capabilities`, `timeline.read`, `playhead.get`, `playhead.set`, `timeline.export` (OTIO), `timeline.import` (FCPXML/OTIO as a **new** timeline; the name must not already exist; clip count verified) and `replace`.
  - **C++ session:** `src/ResolveSession.{h,cpp}` spawns ResolvePython with pipes.
    - Requests carry ids; concurrent callers are matched to their own replies.
    - A timeout restarts the bridge, so a late reply is never misattributed.
    - Restarts after the bridge exits; stops after 60 s idle.
    - Writes use `F_SETNOSIGPIPE`, so a dead bridge never raises a process-wide SIGPIPE.
    - Cancelled replies are dropped.
- **M10.2 Spots.**
  - **Model:** `ResolveLink` and `DesignSpot` in the design JSON, written only when used, so existing documents are byte-identical. Up to 2 048 spots.
  - **Mapping:** exact 128-bit rational conversion in `src/ResolveSpots.{h,cpp}`. A frame maps to its first sample, so frame → sample → frame round-trips exactly at 23.976, 24, 25, 29.97 and 59.94 fps, at 44.1, 48 and 96 kHz.
  - **Merge rules:**
    - Custom data is the identity: `soundplus:<spotId>` maps back to the same spot; markers without custom data match by original frame and name.
    - A marker changed in Resolve updates its spot and flags it.
    - A marker deleted in Resolve flags its spot and keeps it.
    - Markers before the anchor are skipped and reported.
  - **Follow playhead:** polls at 10 Hz only while SoundPlus is stopped; never from the audio thread.
  - **Send playhead:** drop-frame-aware timecode, verified by read-back.
  - **Display and navigation:** spots are drawn as diamonds in Resolve's marker colours. Hollow means removed in Resolve; a dot means changed in Resolve. Previous/next marker navigation includes spots.
- **M10.3 Timeline files.** `src/TimelineInterchange.{h,cpp}`:
  - **FCPXML 1.10:** exact rational times, a gap whose local time starts at `tcStart`, audio lanes as negative lanes, markers, XML-escaped names.
  - **OTIO:** `Timeline.1`; gaps on the timeline clock, source ranges in samples.
  - **OTIO reader:** returns occupied audio ranges.
  - **Validation:** missing files and same-track overlaps are refused.
  - **Design export:** only plain source placements are exported (rate 1, forward, no inserts, pools or split history). Everything else is listed as "needs rendering".
- **M10.4 Versioned replace.**
  - `TransferRequest.replaceItem` makes the existing render → verify → receipt pipeline call `replace`.
  - The bridge repoints the item's media (`MediaPoolItem.ReplaceClip`) and requires the item's start, end and track to be unchanged, and the new path to be the one Resolve references, all by read-back. The previous version's file is kept.
  - Receipts chain through the `replaces` field.
- **UI (command palette, ⌘K):**
  - Resolve: Link design to timeline start
  - Resolve: Link design at Resolve playhead
  - Resolve: Import markers as spots
  - Resolve: Follow playhead / Stop following
  - Resolve: Send playhead
  - Resolve: Export timeline (FCPXML)… / (OTIO)…
  - Resolve: Replace last placement with new version
- **Fixed along the way:** `DesignSession::seek` and `dragSeek` called `std::clamp(x, 0, -1)` on an empty design, which is undefined behaviour.

## Evidence

| Category | Result |
|---|---|
| Targeted suites (build app `5c7fea65…`, tests `52ec21f1…`) | `resolve_link`, `resolve_transfer_script`, `designer_view_commands`, `designer_transport`, `designer_canvas`, `designer_session`: 6/6 pass (21 s). `--workspace-transfer` (not in CTest) run directly: pass. **Full unfiltered gate not run, by owner's choice.** |
| Automated (C++) | `resolve_link`: 1 562 checks (mapping, merge, JSON, FCPXML/OTIO, session protocol against a fake bridge: ids, concurrency, timeout restart, exit restart, idle stop, missing Resolve) |
| Automated (Python) | `resolve_transfer_script`: 13 tests, including DF timecode round-trip, `timeline.read`, playhead set and verification, refused-move detection, replace position guard, import name collision, serve id echo |
| Live, read-only (Resolve Studio 21.1.2.10) | Capability probe recorded. `timeline.read` and `playhead.get` through the C++ session: median 1.4 ms, p95 3.3 ms |
| Native UI (isolated data, AX) | ⌘K "Link design to timeline start" shows `Linked to "M00 receiver" at 01:00:00:00`; the link is saved in the design. "Follow playhead" starts; on an empty design the playhead stays at 0 (clamped to the design length). Quitting leaves no bridge process |
| Receiver, mutating (throwaway projects "SoundPlus M10 QA 20261202-003831 23.976 / 25 / 29.97DF") | All checks pass at every rate: editor markers to spots (3 added, then 3 unchanged); playhead set and read back at +100, +1800 and +17982 frames (DF labels 00:01:00;02 and 00:10:00;00); FCPXML and OTIO imported as new timelines with exact offsets and media online; replace of shared media refused; SoundPlus-style placement replaced (position and track kept). After closing and reopening each project: markers, imported clips and the replaced version persist, and the imported timelines are untouched. [receiver.json](verification/m10/receiver.json) |
| Native UI on the 23.976 QA timeline | ⌘K Link → `Linked to "M10 receiver" at 00:00:00:00`; Import markers → `3 added`, then `3 unchanged`; Send playhead → `Resolve playhead at 00:00:00:00`; saved spots at the exact 23.976 samples (frame 48 → 96 096) |
| Restore | Original project, timeline and page reopened (SoundPlus M00 QA … 24 / M00 receiver / Fairlight). The QA projects are kept in the project list. |

## Receiver findings and fixes

- **FCPXML tracks and markers.** Resolve 21.1.2's FCPXML import keeps exact positions but puts non-overlapping connected audio on A1 and drops gap markers. Tried: lanes, per-lane audio roles and per-lane secondary storylines. OTIO keeps both. **Change:** OTIO is labelled as the route that keeps tracks and spots, and FCPXML exports warn when they have more than one track or any spots.
- **Replace scope (bug found and fixed).** `MediaPoolItem.ReplaceClip` repoints every use of the pool item, and in the first run an unrelated imported timeline changed too. **Fix:** replace counts every use of the media across all timelines in the project and refuses unless the target item is the only use. A regression test covers it.
- **Lengths.** The FCPXML importer clamps clip length to the media (a 1.000 s file is 23 frames at 23.976); OTIO rounds up to 24. Positions are identical.

## Open

- [ ] Free-Resolve FCPXML/OTIO import (File ▸ Import ▸ Timeline) on a machine with free Resolve.
- [ ] Optional "adopt markers": stamp `soundplus:` custom data onto editor markers, so identity survives moves. This mutates Resolve, so it would be opt-in.

## Sync improvements (2026-12-02)

- **Sync modes** (⌘K):
  - **Follow Resolve:** follows locates and the stop position.
  - **Two-way sync:** also pushes SoundPlus stops and locates to Resolve's playhead, with echo suppression.
  - **Sync off.**
  
  The pure state machine is `src/ResolveChase.h`. A playback-lock branch (start, drift re-seek, stop) engages only if Resolve reports a moving playhead, and is latency-led by the device's `outputLatencySamples`.
- **Live marker sync:**
  - Editor markers are re-imported every 2 s when they change.
  - SoundPlus-owned spots (origin soundplus/detected) are published as markers with `soundplus:<id>` through `markers.sync`.
  - Editor markers are never added, moved, removed or overwritten.
  - Owned spots are compared against their own position, so they are not falsely flagged.
- **Send design at its linked position:** places at the design's anchor-mapped frame (`place` with `atFrame`), regardless of the editor's playhead.
- **Receiver finding (Resolve Studio 21.1.2):** during real playback `GetCurrentTimecode` keeps returning the start frame and reports only the stop frame afterwards, and polls slow to about 5/s. Live playback lock through scripting is therefore not possible. For frame-accurate playback, play from SoundPlus with the M12 picture window (Resolve proxy), where SoundPlus is the clock.

| Evidence | Result |
|---|---|
| Unit | `resolve_link` 1 579 checks, including chase: locate parks, single steps settle then park, sustained motion starts with latency lead, drift re-seek, stop parks, no echo; owned-spot merge rule |
| Bridge | `resolve_transfer_script` 19 tests, including `markers.sync` ownership (editor markers untouched, no overwrite at a clashing frame) and signature change detection |
| Receiver (throwaway "SoundPlus M10b QA 20261202-025820 24") | markers.sync add 2, then move 1 / remove 1, editor marker untouched; signature stable, then changed after an edit; place at linked frame +200 while the playhead was at +5 (new track A2); app Follow mode parked SoundPlus at the real Resolve stop frame (228). [sync-receiver.json](verification/m10/sync-receiver.json) |
| Diagnostics | `SOUNDPLUS_CHASE_LOG=<file>` logs every chase observation |
