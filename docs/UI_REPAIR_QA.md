# SoundPlus UI regression and repair record · 14 December 2026

Baseline `7aa524b` · `feature/filmmaker-workstation` · [Filmmaker requirements](FILMMAKER_REQUIREMENTS.md)

```text
		✓  Review      Check screenshots, source and open sessions
		✓  Reproduce   Test renaming, dropdowns and plug-ins
		✓  Repair      Fix focus, selection and edit persistence
		✓  Interface   Modernize menus and effect controls
		✓  Verify      Retest native workflows and regressions
		✓  Publish     Record evidence, commit and verify push
```

## Execution record

- Confirmed the earlier development app, audio helper and AI helper are live. Keep those processes and their bundle unchanged. Use a separate build/ui-repair tree, a uniquely identified QA copy, disposable data and synthetic recordings. The two pre-existing Markdown edits stay outside the commits.

- Baseline native test (temporary app ID, generated 25 fps scene, disposable catalog) reproduced loss of focus after double-clicking a track name. The accessibility focus returned to the timeline. The compact All Sounds control did not expose usable choices after click and keyboard navigation. Add effect opens a full menu whose title is sized to the entire track filename, as in the supplied screenshot.

- Added a failing UI regression for transport ticks overwriting a pending rename. First run failed 0/1 on the baseline. Fixed the header, Save and related label refresh paths, separated context menu presentation from sidebar children and fixed clearing a collection-only scope. Rebuilt in build/ui-repair. Focused CTest passed 5/5 (designer_view_commands, multitrack_automation, library_collections, performance_state and designer_session). Final native recheck is in Verify.

- First UI build passed 8/8 focused checks. In a temporary native app copy, a direct pointer double-click on a track, Return, Undo, Redo and MIDI rename cancellation worked. A first automated double-click on an inactive window only selected the row. Added F2 and kept reorder gestures out of the second name click. The collection chooser accepted two Down keys and Return for Recently Used, a pointer click for Favorites, then Clear. Searching for `muffled` inserted a Filter on the named audio track. In the separate processing window, the channel layout list changed from MONO to STEREO via keyboard. No conversion or render was requested. Native checks exposed a missing hint while a search field was focused and incorrect encoding in the parameter label. Corrected both before final qualification.

- Added the compact searchable pickers, a keyboard-friendly plug-in browser, improved processing controls and themed detached menus. After the second build, three of four checks passed. A new screenshot assertion had sampled a header glyph. Moved the probe to a blank point after drawing and reran icon_system successfully (1/1). Inspected the resulting four-theme menu sheet and the two-class VST3 browser capture. These are component snapshots. The separate live checks are recorded above.

## What changed

| Reproduction | Cause and repair | How to recheck |
| --- | --- | --- |
| Double-click a track name, wait, then type | Each transport refresh reset the JUCE label and dismissed its editor. Refresh now preserves the edit. A second click on the text no longer begins a reorder gesture. | Select a track and press F2, double-click the name or use Track options → Rename track. Return commits, Escape cancels, and blank names revert. Undo and Redo should change one name at a time. |
| Open the collection selector in Edit | The compact Library repeatedly hid child components outside its persistent control list. The picker now opens in its own callout. Clear also works when only a collection is active. | Find a collection or source, use arrow keys and Return or click a result. Clear the scope and confirm the text query remains. The separate actions menu still manages the collection. |
| Open Add effect on a long file name | The old section heading set the width of the whole menu. The new picker uses a single truncated line with a full tooltip, scrollable results, a search field and a separate plug-in action. | Search for `muffled`, press Return and verify the Filter is on the intended track. Escape should make no change. |
| Open a detached menu | Floating menus could fall back to JUCE's stock palette. Detached controls now share the workstation theme. Items show focus, checkmarks, shortcuts, disabled states and submenus. | Compare a track menu and a settings dropdown after changing themes. Midnight keeps the original cool blue. |
| Search installed effects or instruments | The browser used much of its height for raw diagnostics and could leave no usable selection after a search. Results now identify vendor and format, keep the destination visible and move diagnostics behind Details. An explicit search may highlight a match. A background rescan must preserve identity or clear selection. | Search by vendor and format in either order. Check Details and Needs attention. A missing class must never activate its sibling. |
| Process a recording with a plug-in | The panel gave little guidance when empty and lacked a clear next action. Preparation and preview now indicate the available step. Search covers vendor, format and category. The finite effect list excludes instruments. | Prepare a disposable input with a compatible layout, find an effect, inspect its parameters and render a preview. The plug-in's own vendor editor remains under vendor control. |

### Rendered controls

These are native JUCE component renders from the tests, using controlled plug-in classes. The palette strip shows Midnight, Daylight, High Contrast and Graphite, in that order.

![Menu states across all four themes](screenshots/ui-repair/menus-2x.png)

![Plug-in browser showing two fixture classes](screenshots/ui-repair/plugin-browser.png)

## Intermediate build and investigation

- The source changed from `7aa524b` through the edit fixes in `2696548` to `c84a15923296cc856e80b38262de0ce370186e5f`. Build 0.2.0 (2) is an arm64 Release build in `build/ui-repair`. The original active app remains in `build/filmmaker`.
- On this first complete run CTest targeted the unsealed CMake app. Its executable SHA-256 was `51db2158dc5638553abc42e29ccf4dce92b590db4c2233ecd562d80ac90f05da`. CMake's linker signature does not seal the app resources. A deep strict signature check fails on that raw output.
- The intermediate local preview in `build/ui-repair/Preview/SoundPlus.app` has a distinct application ID and an ad hoc signature on both the embedded editor and main app. Deep strict verification passed. Its executable SHA-256 is `0fe6ffba188c68dbd6f66961191d075ea74d9493edccf201395f9e7a6626663c`. The two executables share Mach-O UUID `A86C7569-D9F7-3234-B420-98A55A4D1FC3`. This preview is for local use and has no Developer ID signature or notarization.
- The prior QA copy recovered the long audio track name after quitting. An independent read of the disposable autosave found the new Filter with parameters 45, 920, 0, 0 on the first audio track. The earlier clip Filter remained a separate slot.
- During a second recovery check, an automation handle reactivated an older QA copy without the test arguments. The active catalog lock rejected it. No prompt to override the lock was used. The inactive test window subsequently stopped accepting automated keys while the native suite was also running. A one-second stack sample showed an active macOS event loop. Only that temporary process was terminated, after checking the PID, binary and temporary data path. This episode alone does not establish its cause.
- The intermediate controlled CoreMIDI test recorded one underrun each in two of 36 cases, both at 96 kHz with a 1,024-frame buffer under the buffer-aware policy, one idle and one loaded. The other 34 cases recorded zero. These counters warrant follow-up on physical equipment.

- First complete pass on `c84a159` was 73/73, 0 failures and 0 skipped in 524.10 seconds. All 27 bundle files matched between the pre-run and post-run SHA-256 manifests. The controlled four-pad test produced 6,406 passing checks, with maximum live versus frozen numerical error 0.0. This is an intermediate build.

- Foreground testing resumed after the suite in the locally signed preview, using a disposable copy of the same design. Switched Perform → Edit. Searched and cleared the Scene 04 source. Verified the recovered Filter, renamed Audio via F2 and MIDI Instrument via a direct double-click, then opened Add effect → Browse plug-ins for that MIDI track. Searching `Apple Delay` listed AUDelay and AUSampleDelay as AUv2, and Down moved to the second row. In the processing panel, prepared 96,000 mono frames, opened the compatible list from the search field with Return, selected Apple AUDelay, inspected its four controls and rendered a temporary preview. The preview reported Ready and quit normally. A residual fragment of the focused search hint and an unrelated scan error on the active plug-in tooltip justified another change and a fresh full run.

## Final build and verification

The last two fixes repaint the whole search field when input changes and put unrelated scan failures on Retry. The regression combines a usable VST3 with a different failed registration. The focused rerun passed 4/4, including plug-in processing, plug-in correctness, icon rendering and Designer view commands.

| Item | Evidence |
| --- | --- |
| Source | `2c2bee7c7c671ee8d614adb68af187b21520d14a` on `feature/filmmaker-workstation`, starting from `7aa524b` |
| App for local use and full CTest | `build/ui-repair/SoundPlus_artefacts/Release/SoundPlus.app` · arm64 Release 0.2.0 (2) · executable SHA-256 `d1979661fb527d757d82743032571b433e263f5d0a466f9d3f249331a72039f6` |
| Native UI copy | `build/ui-repair/Preview/SoundPlus.app` · distinct ID to avoid operating the live app · executable SHA-256 `9eb980fc5f70d59e108bea81d80df4271f98f59bb675852b0613961da4cd120b` |
| Code comparison | Both have Mach-O UUID `7BF38798-59A7-36AF-8E55-B22D469D3735` and identical dumps of the executable code section. Only the top-level Info.plist and the signed main executable differ between the two bundles. |
| Local signatures | Both bundles and the embedded editor were ad hoc signed. The macOS deep strict checks passed before and during the run. One restricted-shell check reported a validation error on the ONNX library. An unsandboxed repeat passed with identical on-disk hashes. The release script inspected 29 files. Developer ID signing, notarization and distribution remain open. |
| Native session | Reopened the temporary design and confirmed the previously renamed audio and MIDI tracks. Double-clicked the first track, typed Scene 04 Atmosphere and committed it. The arm button and rack followed the name. Added Parametric EQ by search, toggled only its bypass and used Undo. After normal quit, the recovered document contained Filter then Parametric EQ, both enabled. The MIDI insert list was empty and the original clip source records were unchanged. |
| Collection dropdown | Created AI Generated in the test catalog and opened its compact selector. The focused field showed a search hint. The current row carried a checkmark, Manage collection was available and selecting All Sounds restored the recordings. |
| Hosted browser | Opened Browse plug-ins for MIDI Strings. The two-word Apple Delay search returned the two available AUv2 results. The hint cleared cleanly, the layout and owner were correct, and Details expanded after the scan. |
| Processing | Prepared the generated mono clip. Unrelated failures appeared on Retry. Searching AUDelay Apple, then Return, Down and Return selected AUDelay with the correct Apple and AUv2 tooltip. Preview reached Ready. No processed copy was sent to the user's library. |
| Numerical evidence | The four-pad device fixture passed 6,406 checks and reported a maximum live/frozen difference of 0.0. The final virtual CoreMIDI run recorded one underrun in 36 cases, at 96 kHz and 1,024 frames with the buffer-aware policy and four CPU workers. The other 35 recorded zero. |
| Scope | Verification used generated fixtures, production JUCE components, isolated native app sessions, test VST3 classes and Apple Audio Units. The earlier inactive-window automation stall did not recur during the successful foreground workflows. Background activation, all possible menus, screen readers and every combination of scale and theme remain incompletely exercised. No human listening, physical controller, physical MIDI, DAC, discrete surround, general third-party vendor compatibility or receiving-editor acceptance is claimed. |

### Local review

Save your current design and quit the earlier app before opening the signed app for local use. Both default to the same catalog, which allows a single active owner. The UI test copy was launched with an explicit disposable data directory. The new code does not change source paths, audio routing, DSP recipes or vendor-drawn editor windows.

- Final signed build `2c2bee7` passed all 73 registered CTest tests in 529.89 seconds, with zero failures and zero skips. Before and after, all 29 file hashes matched. Both local bundles passed deep strict signature verification again after testing. The SHA-256 of `build/ui-repair/full.log` is `5e8dc96fed94913d6d08a8c4036871e09124c119cf9a712102528a40ae969a8f`. The matching pre/post manifest digest is `7b85b0dd8cc42779ff385d79d353a81972ad275b2f684e989c5b5ca410fc9cd4`.

- Final preservation check passed for all eight generated WAVs and the synthetic movie. The original app executable digest was unchanged. The original app, its audio helper and AI helper remained running. Both QA bundles were closed. The two pre-existing Markdown files retained their baseline working-tree hashes and were excluded from publication.

- Published through `36438c26ccf3b574355cc52967f3476889252fd8` on `origin/feature/filmmaker-workstation`. The remote branch hash matched the local commit containing the fixes, tests, report and screenshots. The final checklist update changes documentation only.
