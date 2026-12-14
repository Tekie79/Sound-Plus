# SoundPlus 0.2.0 development record

[Requirements](FILMMAKER_REQUIREMENTS.md) · Branch `feature/filmmaker-workstation` · Baseline `88f6f7f`

```text
		✓  Baseline    Check source, contracts and local edits
		✓  Plan        Create branch and detailed requirements
		✓  Picture     Fix cues, timing and project handoff
		✓  Library     Redesign first use, search and audition
		✓  Studio      Refine icons, buttons and shared tools
		✓  Verify      Build, test and inspect native workflows
		✓  Publish     Commit, push and verify the new branch
```

## Review this build

[Try a scene](FILMMAKER_GUIDE.md) · [Icons and buttons](ICON_SYSTEM.md) · [Original findings](FILMMAKER_REVIEW.md)

Use the [separate profile launch command](../README.md#build-and-launch) to try the app. This development build targets macOS on Apple Silicon. No installer was run. The test profile, catalog, movie, audio, generated exports and autosave folder are isolated from the working library. Two unrelated local Markdown edits are excluded from the commits.

## Work and verification

- The two pre-existing local edits to E2E_AUDIT_REPORT.md and FILMMAKER_REVIEW_CHECKLIST.md are outside this change. Use build/filmmaker and a disposable data directory. No in-place upgrade.

- Created the development branch from 88f6f7f, specified 0.2.0 outcomes, and started the first independent Release build.

- Expanded the interface brief to cover all workspaces and shared controls, using Krotos Studio as a visual reference. The isolated 0.2.0 baseline compiled.

- Picture and package changes built. CTest passed 4/4 with picture_reference, resolve_link, multitrack_automation and project_package. Covered 49,920 and 97,920 sample positions, repeated detections, distinct event kinds, package rights, changed and corrupt movie data. Native ruler inspection remains in verification.

- Library startup, folder drop, quick filters, duration parsing, waveform scaling and shared Midnight styling built. Passed 6/6 focused tests for search and characterization, themes, catalog metadata, collections, waveform previews and similarity integrity.

- Studio tools and delivery built. Initial Studio subset 13/14. performance_state caught edge pixels from the XY glow. Inset the highlight and corrected the take readout to use captured output frames and rate. Both performance_state and post_audit_improvements passed after correction. Early compile errors in clip lookup and the delivery button declaration were fixed before testing.

- Native workflow on 243a6aa used a new profile, eight generated WAV inputs and a synthetic 25 fps movie. Observed the saved cue offsets, no repeat, separate clip FX, a MIDI triad, new pad assignments and matching then stale mix feedback. Adjusted tiny waveform previews, overlapping clip access and Unicode labels after inspection. The rebuilt source passed 9/9 focused checks.

- 14 December, additional design direction. Revisit the icon language and button hierarchy, keeping Lucide. First full run at d2eea7c had 71/73 passes. The waveform grid broke the uniform selection pixel contract and multi_pad_device timed out during overlapping inspection work. Separate advanced_effects_asan passed 1/1. Re-run the final gate without competing native UI or sanitizer work. Reopen showed 1.0400 and 2.0400 seconds, the complete C4 to G4 chord, overlap badge and retained export receipt. Native collection reached review with both fixtures.

- Original Midnight blue restored by request. Added 29 Lucide assets at the existing pin. Checked all 101 mappings against their hashes and rendered icons at 1× and 2×. Replaced the duplicate Save and secondary gears, grouped workspace buttons and moved waveform ticks outside the selection body. The initial icon sheet exposed appended PNGs from old runs. Fixed the test writer, re-rendered and inspected the new sheet. Focused gate passed 7/7 including library_playback_search, designer_view_commands and icon_system.

## Evidence by workflow

The source baseline is `88f6f7f9b2d9834297de54fcdf109b4722cb4220`. The native candidate is `45b16ae93927ef98ad7edbb6e6d298d13c097160`. The following tests use local data. Changes after this candidate are documentation only.

| Area | Method and result |
| --- | --- |
| UI-01, UI-05, FIND | At `243a6aa`, a fresh catalog showed three entry actions. Added eight generated WAVs with the optional model absent. Used Command-K to open a synthetic movie. On the candidate, `door mono under 4s wav` returned Door latch metal (2.00 s) and Door slam close (3.00 s). The other six were excluded. |
| UI-06, UI-07 | Visually inspected Edit in Midnight at 1360 × 860 logical points on a Retina display, 100% interface scale. Verified one Save, marker diamonds, guide lines, the overlap badge, waveform detail, labeled workspaces and distinct track and snap icons. Switched all four workspaces and checked native accessibility labels. The 101 actions use distinct assets. Offscreen tests exercise six tones at two scales. |
| F1–F3 | The 25 fps test movie starts at 01:00:00:00. Detect found cuts at frames 25 and 50. Slip +1 frame before accepting added 1,920 samples at 48 kHz. The saved document had two distinct cues at 49,920 and 97,920 samples. Repeating the scan and acceptance added none. Navigation after recovery reached 1.0400 and 2.0400 s. |
| F4, PACK | The native review at `d2eea7c` reached the two-file rights checklist without confirming a copy. Repeated on `45b16ae` using keyboard activation. SoundPlus confirmed collection. Verified identical WAV and movie bytes, no original directory in Project.soundplus, a relative movie path and both sample positions. Copied the package elsewhere and opened it through Open collected project with a second fresh catalog. The Audio and MIDI Instrument tracks reappeared unarmed. Previous and Next navigated to 1.0400 and 2.0400 s. The automated project_package test separately exercises the copy and reopen paths with and without a movie, supplied rights, changed files and corrupt contents. |
| EDIT, FX | Added the three-second recording to Edit, duplicated it and selected Thin walls. The saved second clip contained a single filter with parameters 45, 920, 0, 0. The first clip, tracks and master remained free of inserts. The two overlapping clips and the indicator survived recovery. |
| MIDI, MIX | Added a MIDI Instrument track alongside the Audio track. Drew C4, built a minor triad, then undid and redid the action. The saved three distinct notes were 60, 63 and 67 on channel 1 at tick 2,400,000, velocity 100. Both tracks reopened unarmed with collapsed lanes. |
| PLAY | Quick blend assigned two different clip IDs to the upper slots on empty Pad A. Reopened with X = 0.5 and Y = 0. The shared-clock device fixture passed 6,406 checks and reported maximum live/frozen sample error 0.0. |
| OUT | Set a disposable render folder. A three-second design plus one second of tail rendered 192,000 stereo frames, 48 kHz, 24-bit PCM. The original render at revision 6 matched its saved receipt. The edited document at revision 15 produced a different-mix warning while retaining the valid file comparison. Rechecked both labels on the candidate. |

The saved scene was created through the native app on `243a6aa`, reopened on `d2eea7c` and recovered on the candidate. An independent read of its JSON and WAV confirmed the cue positions, note IDs and values, split ownership of inserts, pad assignments and export digest. The absolute integer PCM peak was 72,580. WAV SHA-256 was `623c1406a5a039ce6768266e798ca19dc7712df3311664db3f6970e21f9c9a07`. This is numerical evidence. Listening quality remains open.

### MIDI timing observations

The virtual CoreMIDI test used 36 cases of 200 events across three rates, three buffers, two load levels and two scheduling policies. The timing assertions compare the independent journal and the production worker's metrics. They passed. At 48 kHz with 128-frame callbacks, measured 95th-percentile scheduling time for the buffer-aware policy was 16.58 ms idle and 17.19 ms under four-worker load. These figures exclude keyboard and DAC latency.

Two of 36 cases each recorded one underrun, at 96 kHz with a 1,024-frame buffer while idle, one for each policy. The other 34 reported zero. Preserve this result for follow-up under sustained hardware load. An independent standalone repeat on the same executable passed all timing assertions for another 7,200 events. The repeat recorded one underrun in the 96 kHz, 1,024-frame buffer-aware case under four-worker load. The rate and buffer size recurred across runs. The cause remains undetermined. Check this combination on a physical interface before relying on it for recording.

### What still needs qualification

- The full native scale, theme, accessibility and filmmaker usability matrix remains open. The generated fixture checks do not establish a 90-second first-export result. Optional model relevance on a large real catalog, dialogue intelligibility and performance against real footage still need evaluation.
- Inspect Transfer options before sending. The original default and remembered scope behavior is preserved. A selected clip alone does not narrow a whole-track transfer. The scope is visible inside that panel. Persistent inline scope, a dedicated monitor-only guide track and a one-click exact-duration mode remain design follow-ups.
- No live provider requests, new installed vendor compatibility claims, listening judgments or physical keyboard, controller, DAC or discrete surround sign-off. The device helpers, virtual MIDI input and test plug-ins exercise distinct automated paths.
- No receiving-editor import, placement, save, quit and reopen was qualified on this build. The full M09 acceptance program, distribution signing and release approval remain separate.

## Candidate verification · 14 December 2026

| Check | Result |
| --- | --- |
| Build | SoundPlus 0.2.0 (1), arm64 Release, macOS 26.7.3, deployment target 12.0, CMake 3.31.6 and Ninja. The application is at `build/filmmaker/SoundPlus_artefacts/Release/SoundPlus.app`. |
| Source | `45b16ae93927ef98ad7edbb6e6d298d13c097160`. The code, tests and embedded assets were unchanged throughout the run. |
| Main executable SHA-256 | `7058fd022f1d4fee7a4f1f61e921ec3b3d65403c9e273c8a441bf0a88948eaee` |
| Full Release suite | **73 passed, 0 failed, 0 skipped** in 533.63 seconds. Serial CTest with the interactive app closed and idle sleep inhibited. `multi_pad_device` passed in 4.33 s and `library_playback_search` in 2.94 s. No test timeout or assertion was relaxed. |
| Additional checks | `advanced_effects_asan` passed 1/1 in 6.89 seconds in the separate sanitizer tree. Standalone MIDI timing repeat passed 1/1 with the underrun noted above. |
| Preservation | Compared sorted SHA-256 lists before and after CTest. All 27 app bundle files matched. All eight WAV inputs and the reference movie retained their initial hashes. Both unrelated working-tree documents retained their original Git blob IDs. |

Local run records under `build/filmmaker` include `initial-gate.log`, `full.log`, `pre-final.sha256`, `post-final.sha256`, `midi-responsiveness/latest.json`, `midi-standalone/latest.json` and `sanity.log`. Build and QA output directories are excluded from Git.

## Publication

Created [feature/filmmaker-workstation](https://github.com/Tekie79/Sound-Plus/tree/feature/filmmaker-workstation) on the configured origin. The remote branch matched the local source, guide and verification commit `2c6e693cdd9316841338d49310bac3ae266cb5f8`. The subsequent checklist commit changes this record only. The build remains local. No merge, release or installation was performed.
