# SoundPlus release preparation · 15 December 2026

Baseline `8e14e8d` · `feature/filmmaker-workstation` · [Filmmaker requirements](FILMMAKER_REQUIREMENTS.md)

```text
		✓  Review      Check screenshots, branch and release rules
		✓  Stretch     Sync the inspector and clip edge
		✓  Interface   Add menus and fix picker and playhead
		✓  Playback    Trace crackle and buffer interruptions
		✓  Verify      Run checks without building the app
		✓  Deliver     Record release gaps and push source
```

## Execution record

- Work is limited to source, regression coverage, and checks that do not build the application. Keep the Release bundle for 0.2.0 (4) untouched. Its prior test run covers different code. Preserve the two pre-existing working-tree edits and all live session data.

- The inspector now shares an absolute 25–400% pitch-preserving duration value with both edge gestures, including drag preview, async pending state and reset. The original linked playback rate remains independent. A verified input range is stored only on newly stretched clips. Previously rendered files without that information start at 100%. Clang syntax-only parsing passed for all 9 files checked in this stage, including new regression assertions. Native execution remains open.

- Seven interface translation units passed syntax-only checks. The Mac menu bar uses existing commands and protects focused text edits. Automation labels now prioritize effect and parameter with clip and slot numbers for duplicates. The playhead draws over child controls. Added native checks for labels and continuous overlay pixels, still awaiting execution.

- Playback source changes address the fixed 1,536-frame ceiling, exclusive borrow requests on stock-only edits, monitor discontinuity at partial reads and repeated meter assembly. New regression cases cover large callbacks and starvation recovery. Six syntax-only checks passed including the new compile-time buffer assertions. The failure modes were identified from code. Audible improvement needs a new candidate and a listening test.

- Final no-build review covered 157 project and test translation units, with zero syntax errors. Four JUCE legacy parameter-ID warnings remain. The menu check matched all 21 named action references. All 47 Python tests passed. A new inspector regression initially referenced an incomplete nested canvas type. It now checks the viewed component through its public base type and passes syntax checking. All 29 previous bundle files match by path and SHA-256, with no additions. Native runs remain pending.

- Committed source and regressions as `f7ccf14b0976efcb2cb78aaf79c4f3b1968bb761`. The branch tip on `origin/feature/filmmaker-workstation` was independently queried after pushing and matched the local source commit. This six-step checklist covers the requested source work. Distribution gates below are separate.

## Release decision

**HOLD for public release.** No candidate was built, launched, signed, packaged or distributed in this pass, as requested. Playback crackle remains the highest priority to verify. Source inspection identified failure mechanisms but cannot establish the cause of every audible glitch on the reported device.

- The baseline is `8e14e8d7a4da11a440da05dd5ab08024ee3d850f`. The code under review is `f7ccf14b0976efcb2cb78aaf79c4f3b1968bb761`. A documentation-only follow-up contains this record. Freeze the exact intended release commit and record its full SHA when a build is authorized.
- Target SoundPlus 0.2.0 on macOS arm64. The prior configuration targets macOS 12.0. Use the next available build number greater than 4. No new binary digest or installer exists.
- The retained 0.2.0 (4) executable from the [previous pass](EDIT_TRANSPORT_QA.md) has SHA-256 `37e9109e210a7fbcf16eaf555640aca2d0b7ca582fd42efec8d2f2ec9841f492`. The bundle inventory matched `build/edit-transport/post-final.sha256`. Its historical tests cannot qualify the new code.
- The working session, preferences, database, original recordings, journals, impulse responses, takes and renders were left alone. No running app was closed or replaced. Pre-existing edits to `E2E_AUDIT_REPORT.md` and `FILMMAKER_REVIEW_CHECKLIST.md` retain their original working-copy hashes and are excluded from these commits.
- The [macOS release procedure](MACOS_RELEASE.md), [M09 program](acceptance/M09_PROGRAM.md) and [case registry](acceptance/m09-cases.json) at the source SHA govern qualification. The release owner must approve the exact candidate and distribution channel. No human acceptance decision or waiver was obtained.

## Evidence from 15 December 2026

| Check | Outcome | What it establishes |
|---|---|---|
| Clang syntax only | 157/157 passed, zero errors | 151 C++ and 6 Objective-C++ files under `src` and `tests`, using the existing Release compilation flags and `-fsyntax-only`. No link or binary output. Four deprecated `getParameterID` calls remain in plug-in compatibility checks. Preserve saved ID matching until a migration is independently tested. |
| Menu reference audit | 21/21 matched | Named actions have corresponding workstation command titles. This checks strings only. |
| Python test discovery | 47/47 passed, zero failures or skips | 13 macOS release-policy cases, 8 acceptance-tool cases and 26 Resolve transfer-script cases. These use local fixtures. |
| Prior bundle integrity | 29/29 paths and hashes matched | No changes or additions to the prior app. |
| Native CTest suite | 0/73 run | Count only from the existing CTest registration. Re-enumerate on the frozen candidate. No native or PCM pass is claimed. |
| Candidate acceptance | 0/399 run | Registry contains 399 unique cases. No current candidate, acceptance run or sign-off. |

## Focused retest before general acceptance

| Reported issue | Change and risk | Required evidence on the new build |
|---|---|---|
| Stretch mismatch | Both timelines and the inspector now preview the same absolute percentage. Rendering uses a verified clean range. Older rendered-only clips start at 100%. | Run `design_tools`, `design_tool_safety` and `designer_view_commands`. On generated mixed-rate audio, test 100 → 150 → 125 → 100%, trim, split, reverse, linked rate, reset, Escape, Undo, Redo and reopen. Move the original aside in QA and verify that a new edit fails safely while the last render remains playable. Compare duration, pitch and source hashes. |
| Missing Mac menus | File, Edit, View, Track, Transport, Effects and Picture share the workstation commands. | Open each in Library, Edit, Perform and Deliver. Try focused text edits, Save, MIDI import, a locked clip, recording, preview pause and resume, and quit with a dirty QA project. Check native dialogs and shutdown. |
| Automation picker | Effect and parameter precede clip and slot numbers. The search list contains real targets only. | Run `multitrack_automation`. Use a long filename, two identical effects and an installed hosted plug-in. Verify keyboard search, read-only reasons, slot reordering, target IDs after reopen, and playback of hidden read curves. |
| Playhead disappears | Both timelines draw the outlined playhead after their child controls. | Inspect frame zero at 700 and 703 logical pixels, bright selected clips and expanded automation. Check the cursor through the selector to the master, then scroll, zoom and seek. Verify all controls remain clickable and popovers stay in front. |
| Crackles and stutters | A 2,048-frame callback previously exceeded a 1,536-frame target by 512 frames. Preparation and refill now account for device blocks. A partial read ramps to silence and back in the monitor path. Stock-only edits keep playing during preparation. Hosted graph changes still require exclusive access and can interrupt playback. | Run `library_playback_search`, `designer_transport`, `midi_responsiveness` and the device suites. Reproduce the original MP3 workflow and a generated WAV workload with and without plug-ins. Exercise rapid pause, seek, looping, structural edits and indexing across workspaces. Compare pre-monitor PCM, source-frame progression, edit delay, producer time and underrun deltas across supported sample rates and buffers. Confirm a deliberate starvation test reports its gap. Normal playback should add zero underruns. |

## Outstanding release gates

| Gate | Responsible role | Required evidence before release |
|---|---|---|
| Candidate and full regression | Release engineering | Protect the latest working session. Use a clean detached checkout, isolated QA data, pinned dependencies, and a fresh M09 freeze. Identify the SDK, JUCE, source, helpers and app hashes. Run the complete unfiltered suite on the unchanged build and verify the inventory again. |
| Audible playback and real devices | Listening and hardware QA | Record subjective listening separately from numerical PCM. Cover the reported device, DAC, surround channel identity and latency, real MIDI controller, capture, device interruption and reconnect. Record exact buffer and sample rates. |
| External integrations | Plug-in, provider and Resolve operators | Test installed AU/VST3 effects and instruments, preset persistence and live-editor transitions. Qualify any enabled provider claims separately. Verify receiving-app import, exact placement, save, quit, reopen and online media using isolated projects, including both 5.1 layouts. |
| Packaging and trust | Release owner | Review exact corresponding source, AGPL route, third-party notices and authorization. Sign and verify the selected artifact under the approved channel. Retain package digest and applicable notarization and Gatekeeper evidence. |
| Upgrade and recovery | Release QA | Verify first use and quarantine on a clean account, backup integrity, upgrade, uninstall, reinstall, relocation, missing media and rollback. Attach evidence to the candidate and close all applicable priority cases. |

Stop release on a reproducible dropout, clock jump, binding mismatch, missing media, recovery failure, changed binary hash, or unresolved critical acceptance case. Keep the previous app available. With all processes closed, snapshot the complete QA catalog including SQLite sidecars, journals, media references and outputs. Test rollback on a copy first. If the prior version cannot read upgraded data, restore the verified pre-upgrade backup to a separate location and retain the newer state for recovery. Record the result before approving a rollout.
