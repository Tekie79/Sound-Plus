# SoundPlus Edit controls and transport · 15 December 2026

Baseline `80f842e` · `feature/filmmaker-workstation` · [Filmmaker requirements](FILMMAKER_REQUIREMENTS.md)

```text
		✓  Review      Check current branch, screenshots and shortcuts
		✓  Controls    Align moving fades and switch to M and S
		✓  Playback    Repair pause and resume across workspaces
		✓  Stretch     Add pitch-preserving edge drag
		✓  Verify      Test native workflows and the full build
		✓  Publish     Record results, commit and verify the push
```

## Execution record

- The latest request replaces fixed fade handles. The multitrack editor retains plain edge trim, Option-copy on the clip body, Shift-Option slip and Command snap override. Build 0.2.0 (4) used a fresh directory. The two pre-existing Markdown edits remained separate.

- Four focused tests passed on the rebuilt binaries. Both timelines share moving endpoint geometry and pointer targets. The 10-point two-tone handles keep their direction, and M/S retain full control names and active states.

- Five playback and session gates passed, including native helper position and advancement after pause, quick toggles, a seek still in preparation, and a Library loop. Play and Space share pause and resume for editable designs. Frozen takes still replay from frame zero.

- Both audio timelines offer Option-drag at the right edge. The focused tool, safety, multitrack, layer canvas and fade gates passed. Tests cover scaled fades, a second drag at the updated endpoint, Escape, pitch and duration at 0.25×, 1.3173×, 2× and 4×, source identity, stale job cleanup, Undo, Redo and a document round trip. A first multitrack pointer run exposed rounding of fractional pointer positions. The corrected test now passes using floating-point positions.

- The first isolated Mac preview reproduced an additional blocker in a generated two-audio-clip project with an imported, unassigned MIDI track. The helper refused the entire mix. The correction is scoped to interactive preview of mixed projects. Authoritative output and assigned source checks remain strict. A new helper regression covers startup, resume and the export guard.

- All 7 focused MIDI, transport and timeline gates passed after the additional fix. macOS Accessibility actions in a disposable preview reproduced and then cleared the mixed-project blocker. The shared clock advanced through Edit (0.4693 s), Perform (0.9387 s) and Deliver (1.3760 s). An independent Library pause/resume left Edit parked at 1.3760 s. Mute and Solo each toggled on and off. The preview was closed before starting the complete gate.

## How to use the changes

| Control | Result |
| --- | --- |
| Drag the triangle where a fade meets the top border | Fade-in grows to the right. Fade-out grows to the left. The triangle moves with the curve. Shift chooses OUT at an overlap. |
| M and S on a track | Mute or solo the track. Accessible names and on/off states stay available. |
| Play or Space | Pause or resume the live design. The Library audition, pinned reference and plug-in processing preview retain their own positions. Comparing the original and processed sound still starts at zero. |
| Option-drag the right audio edge, below the fade triangle | Preview the new duration and percentage. Command bypasses snap. Release to render and apply one edit. Escape before release cancels. Plain drags trim as before. |

Stretch changes the whole selected source range at a uniform ratio. This gesture does not add warp markers. It uses the existing offline tool limits of ten minutes of input, 25% to 400% duration, available memory and disk space, and a one-hour timeline. It targets an unlocked audio clip outside a source pool or recording. A derived WAV and JSON source record live in the output folder under **Design Tools**. The edit keeps clip and track IDs, placement, direction, linked rate, gain, routing, inserts and normalized fade shapes. Undo restores the previous media reference. Each new gesture uses the current clip, so undo before trying another ratio from the same original.

Live playback resumes from the last confirmed position or the latest pending seek. Effect history uses the ordinary live seek pre-roll. Use **Accurate audition** to rebuild long effect tails. Frozen takes retain their full-history start at zero. An unassigned MIDI track in an audio project now shows a prompt to load an instrument while the audio plays. The preview exception never applies to recording, frozen takes or export. It does not substitute missing samples or plug-ins.

## Native component snapshots

These 2× JUCE snapshots come from the multitrack pointer test in the signed build’s qualification run. The generated fixture omits waveform data to isolate the handles. The first image follows two independent drags on each triangle. The second shows the preview before release, from 1.000 to 1.500 seconds.

![Moving fade triangles, Mute and Solo](verification/edit-transport/moving-fades.png)

![Pitch-preserving 150 percent duration preview](verification/edit-transport/stretch-preview.png)

## Build and verification scope

- Release for macOS arm64, SoundPlus 0.2.0 (4), built in `build/edit-transport`. Ad hoc signing is for local testing.
- Main executable UUID `0287494A-C1D8-3F3E-BD14-10EAC703B4ED`. Release executable SHA-256 `37e9109e210a7fbcf16eaf555640aca2d0b7ca582fd42efec8d2f2ec9841f492`.
- The macOS preview used the same executable UUID with a separate bundle ID and signature. It opened a copy of a disposable QA profile, with eight generated WAV files and a test movie. Desktop checks used Accessibility button actions. Dragging was tested with JUCE pointer events on native components.
- Numerical pitch and duration checks use generated PCM. No human listening evaluation, physical MIDI controller, physical 5.1/DAC calibration, exhaustive vendor compatibility or receiving-app delivery round trip was performed in this pass.

## Regression evidence

Selected results from the complete Release run. The counts are assertions inside each gate. They include existing coverage and can vary with polling frequency.

| Gate | Passed checks | What it checks |
| --- | ---: | --- |
| `design_tools` | 27 | Length, pitch and output windows. The 2× test extended a two-second 440 Hz sine to four seconds and measured 440.037 Hz. |
| `design_tool_safety` | 51 | Source verification, limits, provenance, trim, reverse, linked rate, Undo, Redo and stale job cleanup. |
| `multitrack_automation` | 6,629 | Repeated moving-handle drags, cancellation, stretch placement, routing and automation. |
| `designer_canvas` | 1,575 | Layer view gestures, bounds, slip, trim and stretch preview. |
| `designer_fades` | 1,137 | Overlap, curve shapes and native/render parity. |
| `icon_system` | 1,249 | Button states and rendering at 1× and 2×. |
| `designer_transport` | 4,737 | Native helper seek, pause, resumed start sample, continuing clock, mixed MIDI and export guard. |
| `designer_session` | 314 | Quick pause, pending seeks, session lifetime and recovery. |
| `library_playback_search` | 63,275 | Loop boundaries, pause, resume, selection and repeat behavior. |
| `plugin_processing` | 157,718 | Plug-in audition pause and resume, pending cancellation, comparison from zero, transport ownership and eight bus layouts. |

## Final verification and publication

- The final signed Release gate passed 73/73 with zero failures in 546.68 seconds. All 29 bundle files matched their pre-test SHA-256 values. Deep strict signature and inventory checks passed. All nine generated source media files matched. Both pre-existing Markdown changes retained their starting Git blob IDs.

- Source and tests [6d0f971](https://github.com/Tekie79/Sound-Plus/commit/6d0f971df88e9963b38f6728ea71addd1d3b1490) were pushed to `origin/feature/filmmaker-workstation`. The remote branch matched the source commit before the documentation follow-up.
