# Fixes for the independent review of 15500f5

Source review: [INDEPENDENT_ENGINEERING_REVIEW_15500f5.md](reviews/INDEPENDENT_ENGINEERING_REVIEW_15500f5.md). Baseline `2d408b8`. Human and receiver checks: [USER_TEST_REGISTER.md](USER_TEST_REGISTER.md) (UT-REV-01…04, all passed live on 2026-12-02; see Live retest).

```text
		✓  Review      Confirm SP-01..06 against current source
		✓  Tools       SP-01 identity, SP-02 single verified edit, SP-06 preflight + streamed loops
		✓  Library     SP-03 full-length native-precision digest (pcm2:), legacy re-measure
		✓  Resolve     SP-04 target-bound signature + coverage, SP-05 check-before-delete + read-back
		✓  Verify      Targeted suites (8) and adjacent suites (18) pass
		✓  Deliver     Checklist, register, commit and push
```

## Findings and fixes

| ID | Fix | Regression |
|---|---|---|
| SP-01 | New `DesignToolJob` boundary. `readToolInput` refuses a missing source or one whose size, mtime or inode differ from the saved asset, checked before and after the read. It also refuses a source whose reader rate, channel count or length differ, or a range outside the file. Every input, including the cross-synthesis modulator, is recorded in provenance v2 (`inputs[]` with path, asset id, stamp, rate, channels, frames, range). Align uses the same checks. | `design_tool_safety`: same-path replacement, deletion, channel mismatch, out-of-range clip, valid 44.1 kHz source in a 48 kHz design, identity in provenance |
| SP-02 | `DesignSession::placeToolRender` inspects the rendered file off the message thread, then re-checks document, variation, take, track and the source clip snapshot (path, stamp, region, placement, track, reverse). Only then does it insert the render and mute the source in **one** undoable edit. `done` runs exactly once: on queue refusal, bad media, context change, or a design replaced while inspecting. Refused output (WAV + JSON) is deleted, so the output folder is left as it was. `enqueue` now reports refusal. | `design_tool_safety`: accepted (one Undo restores the audible original, one Redo reapplies), queue refusal, bad media, document switch, variation switch, moved, trimmed and deleted source, removed track, design replaced mid-inspection; refused cases leave the document and undo depth unchanged |
| SP-03 | Digest v2 (`pcm2:` + SHA-256) covers the whole file, beyond the 30-minute measurement cap. It hashes the reader's native representation (left-justified 32-bit integers or float bits) with a header of frame count, exact rate, channel count/order and sample kind. Exact-duplicate search and the details count accept only `pcm2:` digests on current revisions. Records with older digests are queued for re-measurement, and captions and descriptors carry over. | `acoustic_features`: 24-bit WAV vs AIFF match; one 24-bit LSB, a frame shorter, swapped channels and an altered tail after 30 min do not. `library_intelligence`: legacy digests do not group, are re-measured, group again with v2, and keep their caption |
| SP-04 | `timeline.signature` now requires the linked project + timeline IDs (`same_target`) and hashes identity, timeline resolution/rate, track enable, clip enable, item properties (transform, crop, composite, opacity, retime), grade version, node count, node LUTs and Fusion comp count. Replies list what is `covers`ed and what is `misses`ed, and "Check proxy" shows what it cannot detect. The proxy cache is keyed by project and timeline IDs. A cache hit is only possible after the target check. Attach is bound to the requesting design and link, and the range and signature are recorded in the same edit. | `resolve_transfer_script`: another project or another timeline refused; track-enable and ZoomX changes alter the signature; coverage lists present |
| SP-05 | `markers.sync` plans before mutating: destinations held by editor markers, or by SoundPlus markers that must stay, are conflicts. In that case the existing marker is left in place (the plan iterates until stable). Name, note and colour are all compared, and same-frame metadata changes are applied. A failed re-add restores the previous marker. Counts come from read-back, and `complete` is false while conflicts or failures remain. The live loop records its hash only on a complete reply, retries, and reports a changed problem set once. | `resolve_transfer_script`: editor-marker conflict keeps both, conflict chain, note/colour persist then show as unchanged, failure restores and stays visible until a retry completes. `resolve_link`: completeness reporting |
| SP-06 | `estimateTool` computes output and intermediate frames and the peak working set with checked 64-bit arithmetic for every tool. It refuses anything above 2,147,483,647 frames. A process-wide reservation shares a budget (¼ of RAM, 512 MiB–4 GiB) across concurrent jobs. Loop beds hold one cycle in memory and stream repeats to disk, with a free-space check first. `seamlessLoop` uses 64-bit length math and `nextPow2` guards overflow. | `design_tool_safety`: review case 600 s × 48 kHz × 32 accepted (streamed, about input + one cycle), 192 kHz × 32 refused, near-limit output accepted, one frame above the limit refused, stretch over the range refused, shared budget refusal and release, streamed repeats bit-exact, in-memory bed overflow refused |

Also from the review's release notes:
- The bundle no longer ships `Contents/Resources/__pycache__`; post-build removes it.
- README now states 73 registered suites, not 26.

## Evidence (app `ea358306…`, tests `09312715…`, bridge `8abc9fb3…`; targeted only)

| Category | Result |
|---|---|
| Automated, changed areas | design_tool_safety (41 checks), design_tools, acoustic_features, library_intelligence, resolve_link, resolve_transfer_script (25 tests), picture_reference, designer_session: **8/8 pass** |
| Automated, adjacent suites | catalog_metadata, library_collections, pool_corrections, source_pools, library_playback_search, take_integrity, recorded_takes, library_stability, designer_view_commands, library_and_audio, library_selection_audition, library_semantic_integrity, library_similar_integrity, designer_transport, designer_canvas, designer_workflow, designer_fades, hosted_touch_session: **18/18 pass** |
| Not run | Full 73-suite gate (per standing instruction: changed areas only) |
| Native UI, live Resolve, large jobs | See Live retest below |

## Live retest (UT-REV-01…04), 2026-12-02

Native runs used the Release app with `--data-dir` QA folders and `--disable-ai`. Resolve Studio 21.1.2.10 ran in throwaway projects; afterwards Resolve was returned to its prior state (Untitled Project, Media page, then quit, as before the run) and the QA projects were deleted. Renders written to the default `~/Music/SoundPlus/Renders/Design Tools` (6.4 GB, created by this run) were removed.

| Check | Result |
|---|---|
| UT-REV-01 design tools in the app | "Design: Pitch shift…" inserted the render and muted the source as one edit (revision 2→3), with provenance v2 listing the verified inode. One Undo restored one audible clip; one Redo reapplied it. Overwriting the source in place (same inode and size, new mtime) → "Source changed on disk … the clip was not changed", design revision and Design Tools file count unchanged. Moving the source away → "Source missing …", nothing changed |
| UT-REV-04 large jobs | 192 kHz 10-min stereo ×6 → `RF64`, 5,529,508,624 bytes, 691,188,480 frames (3599.94 s per Core Audio). Every cycle start and the tail are bit-identical to the cycle. Peak app RSS 1.93 GB (input 0.92 GB + one cycle 0.92 GB), not the 5.5 GB output. One Undo restored. 192 kHz ×32 → refused before work (frame range). 48 kHz ×32 → refused up front: "would end at 5:20:00, past the design's 1-hour limit; at most 6 repeats fit here" (no memory growth, no file) |
| UT-REV-02 proxy check | Check: match. V1 disabled: stale. Re-render (V1 off): new proxy, Resolve returned to Edit, check matches. V1 re-enabled: stale. Render again: the first cached proxy reused (cache folder named `<projectId>-<timelineId>`). Twin project with an identically named "REV sync" timeline and the same media: check and render both refused, no proxy created or reused. Each reply lists what cannot be detected |
| UT-REV-03 marker sync | 20 detected spots published as owned markers; editor marker at 60 untouched. Editor marker added at 35, then re-link at +20: 19 owned markers moved, the spot destined for 35 kept its old marker at 15, and the editor marker stayed. "1 spot(s) not placed: frame occupied in Resolve (35) … Retrying." showed on all 12 one-second polls, and the spot kept its SoundPlus position. When the editor removed the marker at 35, the spot was placed at 35. Bridge against live Resolve: add, occupied destination (both kept, `complete=false`), note+colour change persisted (`updated=1`), free move, removal and another-timeline signature refusal: 6/6 pass |

### Found and fixed during the live retest

| Finding | Fix | Regression |
|---|---|---|
| Design-tool prompts opened with no field focused, so typing was ignored until a field was clicked | First field focused; every field selects its text on focus | Native run (values 0.01 / 32 / 6 reached the tool) |
| A 10-min ×32 loop rendered 7.4 GB for minutes, then could never be placed: designs are at most 1 hour ("Invalid design timing") | `checkDesignFit` refuses before any work and names the repeat count that fits; counts placement and the reverse-reverb offset | `design_tool_safety` (+4 checks) and native refusal |
| `render.proxy` left Resolve on the Deliver page; every later sync and check then failed with "Open the Resolve Edit, Cut or Fairlight page" | The bridge reopens the page the editor was on (`pageRestored`) | `resolve_transfer_script` (26 tests) and live re-render returning to Edit |
| During live sync, the read-back took SoundPlus's own stuck marker for an editor move, so a conflicted spot moved silently and the conflict vanished within 2 s | `keepConflictedSpots` keeps the SoundPlus position of spots in the last reply's conflicts/failures; the merge re-runs while conflicts remain | `resolve_link` and the live conflict above |
| Proxy refusals in another project said "changed after Send" and suggested checking render settings when nothing had rendered | Clearer target-mismatch text; the render-settings hint only appears after a render was attempted | Live twin-project check |

Final build: app `17df7da1…`, tests `1a4973de…`, bridge `e7492495…` (bundle copy identical). Targeted suites on it: 10/10 pass. UT-REV-02 ran before the last two fixes (marker conflicts, messages); UT-REV-03's conflict run and the bridge checks ran on the final build.

Still open (not covered here): listening quality of the tools (UT-M16-01), surround monitoring (UT-M16-02), and the full 73-suite gate.
