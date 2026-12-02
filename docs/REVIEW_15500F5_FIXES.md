# Fixes for the independent review of 15500f5

Source review: [INDEPENDENT_ENGINEERING_REVIEW_15500f5.md](reviews/INDEPENDENT_ENGINEERING_REVIEW_15500f5.md). Baseline `2d408b8`. Human and receiver checks: [USER_TEST_REGISTER.md](USER_TEST_REGISTER.md) (UT-REV-01…04).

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
| Native UI | Not exercised for these fixes. The controller glue (background thread → `placeToolRender`) is covered at the session boundary only. Registered as UT-REV-01 |
| Live Resolve | Not run. Bridge behaviour verified against simulated receivers only. Registered as UT-REV-02/03 |
| Memory and long clips | Limits proven arithmetically. No large real job run. Registered as UT-REV-04 |
