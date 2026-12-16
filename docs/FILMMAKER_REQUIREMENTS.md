# SoundPlus 0.2 · Filmmaker workstation requirements

**Product specification · 13 December 2026 · UI direction updated 14 December**
Baseline `88f6f7f` on Apple Silicon macOS. See the [native review](FILMMAKER_REVIEW.md) for observed failures and [build record](FILMMAKER_BUILD.md) for actual implementation and qualification. Requirements here describe desired behavior. An item requires evidence before it can be called verified.

## Product outcome

A filmmaker should be able to audition a sound from a folder without setup, mark a short part, hear it against a cut, shape its tone, and leave with the intended file. A composer can play the same material as an instrument. An editor can reopen the scene later, inspect the timing and understand which file was sent. Preserve the speed of the keyboard workflow and the depth of the existing multitrack engine.

**Reference scene.** At 25 fps a cut from rain to a close-up happens at 01:00:01:00. The editor finds a door slam, marks its attack, aligns it with the cut, tries a shorter tail, adds a low MIDI accent, then exports. A second cut at 01:00:02:00 is left untouched. No local model, cloud key or running editor is a prerequisite. Repeat with a real short and an experienced sound editor before release.

## Interaction model

Keep Library, Edit, Perform and Deliver on the same native session. The global header provides workspace navigation, picture access, creation, commands and settings. Give each view one obvious next action. Use explicit scope nouns such as clip, track, pad, mix and saved WAV. Reuse Lucide, accent and semantic theme tokens. Controls should remain identifiable in Graphite, Midnight, Daylight, High Contrast and system appearance. Never encode recording, errors or cue state by hue alone.

| ID | Required behavior | Acceptance example |
|---|---|---|
| UI-01 | First use offers Add folder, Open sound and Open video where the empty results would be. Keep indexing, optional model setup and audio configuration out of the critical path. | Before indexing, all three actions are keyboard reachable. Cancel leaves the session intact. A sound can be opened as an external clip without indexing its parent. |
| UI-02 | Put paid creation and transformation together and expose ordinary editing tools directly. Use one shared implementation per action. | Existing consent, preview, credentials and explicit publication remain. No paid retry or hidden upload. Opening a command cannot submit a paid request. |
| UI-03 | Make the local browser and inspector usable on a laptop. Preserve time controls, search and transport. | Inspect 1040 × 680, 1360 × 860 and larger windows at 100, 115 and 130 percent. Avoid clipping and overlapping active controls. Keep visible keyboard focus and usable text at supported scales. |
| UI-04 | Use a small set of consistent headings, spacing and targets. Keep quiet waveform detail readable. | A display-only zoom never alters gain, channel interpretation or printed samples. Use subtle 10-point two-tone triangles at the top ends of both fades. Keep their pointer targets aligned throughout a drag and expose Mute and Solo as M and S. |
| UI-05 | Let users find actions in their own words. Avoid a blank list on a failed command query. | “sync video”, “movie”, “add sound”, “export WAV”, “piano roll” and “effects” lead to relevant actions or actionable prerequisites. Return invokes the highlighted action. Escape dismisses search. |

### Studio visual direction · UI-06

Use the [Krotos Studio performance and editing interface](https://www.krotosaudio.com/krotos-studio-pro-released/) as a reference for a tactile instrument, clear assignment areas and immediate performance feedback. Give SoundPlus its own visual identity. Use near-black layers, the original cool blue accent (`#83AEE0`) on Midnight, subtle instrument scales, restrained highlights, and high-contrast labels. Keep the waveform and the XY surface visually dominant. Reserve strong fills for a next action, an active control or a recording state.

Apply the shared drawing system to Library, Edit, Perform, Deliver, the MIDI roll, insert racks, settings, commands, menus, dialogs and secondary tools. Preserve OS file choosers and vendor-provided editor surfaces. Check idle, hover, pressed, selected, disabled, keyboard focus, error and recording states. Recheck alternative themes and accent choices live. Avoid always-on animations. All visual response must come from UI or metering state.

### Icon and button language · UI-07

- Group Library, Edit, Perform and Deliver into one switch with a different symbol and a visible label per workspace. Keep Create, Picture and Tools visually quieter. Preserve a single Save in the workspace header and Command-S in Edit.
- Reserve the gear for global settings. Distinguish inputs, tracks, grid, pad actions, macro assignment, instruments and routing. Keep repeated instances of the same action consistent. A file, rendered output and prepared drag must be distinguishable.
- Use the existing licensed Lucide family and SoundPlus audio symbols. Check every registered asset at 1× and 2× in all six tones. Do not parse assets during paint. Keep the circular play control distinct from labeled primary actions. Verify pointer, keyboard and accessibility names separately.

### Release preparation · 15 December 2026

The [release checklist](RELEASE_PREP_QA.md) distinguishes source checks from acceptance on the next build.

| ID | Required behavior | Acceptance example |
|---|---|---|
| UI-08 | Provide native Mac menus for File, Edit, View, Track, Transport, Effects and Picture. Use the existing session and commands. | Invoke from each workspace. Check text undo while renaming, workspace checkmarks, recording restrictions and Library preview ownership. |
| UI-09 | Draw a continuous, high-contrast playhead across waveform and automation controls. Keep pointer targets usable. | Inspect frame zero at fractional header widths and seek over a bright clip, expanded selector, curve and master. |
| EDIT-05 | Keep inspector and Option-drag pitch-preserving duration synchronized in both directions. Retain the separate linked speed control. | Change 100% to 150%, then 125%. Save, reopen, trim and reset. Verify absolute proportions, source identity, independent rate, stale-job cancellation and unchanged source bytes. |
| FX-03 | Show the effect and parameter first in automation search. Use concise slot and clip numbers to distinguish duplicates. | On a track with a long clip name and duplicate filters, select each cutoff, reorder and reopen. The intended curves must remain attached by ID. |
| PLAY-02 | Fill complete output callbacks, keep the clock continuous across built-in edits and handle interrupted monitoring without changing captured PCM. | Exercise 128–4,096 samples at 44.1, 48, 96 and 192 kHz where supported. Log underruns, discontinuities and scheduling latency, then listen on the target hardware. |

## Discovery and audition

| ID | Required behavior | Acceptance example |
|---|---|---|
| FIND-01 | Match the prompt to actual model readiness. Support local names, catalog metadata, plain terms and structured filters without a model. | Index eight files. Searching door finds three names. A disabled model never blocks audition. Previously supported filters, saved searches, exclusions and similar-sound ranking remain usable. |
| FIND-02 | Make common sound characteristics discoverable without learning field syntax. Combine them with the user's query. Provide a single way back to unfiltered results. | Choose mono, short tail and a filename. Remove one constraint while preserving the rest. A no-match state offers recovery. Do not infer a property for an unmeasured recording. |
| FIND-03 | Support practical language for duration and format, including combinations with source and collection scope. | Find short stereo recordings or effects under two seconds. Reject malformed numbers safely, including negative lengths and nonfinite input. Use original frames and sample rate, avoiding rounded duration comparisons. |
| FIND-04 | Retain stable result identity while indexing. Differentiate measured properties, personal tags and unverified model suggestions. | Stale asynchronous results cannot replace the active query. Rejected suggestions stay rejected. Offline assets remain visible with their references and actions that require audio unavailable. |
| FIND-05 | Let users drag in sound folders and deliberately select temporary audio or a similarity reference. Make scope and duration visible. | No source is moved. The original, a marked range and an audition with context remain different actions. The OUT sample is exclusive. Pressing I and O, editing the numeric range and using a pointer produce consistent intervals. |

## Picture, cues and portable projects

| ID | Required behavior | Acceptance example |
|---|---|---|
| CUE-01 · F1 | Bind pending detections to the requesting session, picture revision and original video frame. Map to the current offset at acceptance. Reject stale completions after replacement or cancellation. | At 48 kHz a one-frame slip at 25 fps followed by acceptance gives 49,920 and 97,920 samples. Test negative slip, Undo, 23.976 and 29.97 drop-frame too. |
| CUE-02 · F2 | Draw detections and saved spots on both timeline rulers using the same shapes and time conversion. Distinguish changes and removals. | Two cues within the visible interval remain visible on a multitrack design with effects and mixer open. Verify after zoom, scroll, save and reopen. Navigation skips removed cues. |
| CUE-03 · F3 | Repeated analysis must never silently multiply accepted events. Preserve IDs, manual edits and editor-owned markers. | Two identical passes keep two spots. A different event kind on that frame remains eligible. No duplicate Undo step for a no-op. Do not move accepted cues without review. |
| CUE-04 | Make open, show, slip, detect, review and navigation reachable from Edit. Support selective placement by clip sync point. | Audition a clip and place its sync point on a chosen cue in one undoable operation. Refuse placement before zero. Do not push markers until explicitly requested or live sync is enabled. |
| PACK-01 · F4 | Collecting a project with a reference movie must offer an explicit inclusion policy. Protect private picture by default. | With picture omitted, audio and spots reopen without an absolute path leak. With explicit rights approval, copy and verify the referenced media or proxy, use package-relative paths and preserve timecode and offset. Missing or changed picture must never bind to an unrelated file. |
| PACK-02 | Keep historical take integrity, plug-in fingerprints, source hashes, IRs, sample assignments and recording provenance. | A moved collection reopens with valid references. Tampered or escaping paths fail safely. Cancel does not publish a partial package. Original media remains identical. |

## Edit, effects and performance

| ID | Required behavior | Acceptance example |
|---|---|---|
| EDIT-01 | Add to Edit always opens the timeline. Name the active source, destination, duration and placement. Offer an explicit new audio track and independent pad assignment. | Returning from Perform and adding a range goes to Edit. Keep the current target if compatible. Never put audio on an instrument track. Independent overlapping clips continue to sum. |
| EDIT-02 | Allow precise clip movement, split, duplication, reversal and alignment without changing the source file. | Move the focused clip one picture frame, meet a cut with its source sync point and Undo. Preserve fades, trims, source identity and surrounding clips. Warn about overlaps and make them selectable. |
| EDIT-03 | Fit audio to picture by Option-dragging the right edge with pitch preserved. | Show time and percentage before release. Keep normal trim and body shortcuts. Verify cancellation, snap override, linked rate, scaled fades, source preservation, stale result rejection and one-step Undo. |
| EDIT-04 | Resume an audition at its parked position across editing views. | Test Space and Play, a pause during seek preparation, Library range and loop boundaries, and unassigned MIDI in an audio mix. Preserve recording ownership and full-history take playback. |
| FX-01 | Distinguish clip, track, group and master insert ownership. Let users find effects by name or creative task and try a useful starting preset in one action. | Select a clip, add a tonal or space effect, bypass, reorder and Undo. Verify the intended owner alone changes. Preserve native parameters, hosted state, latency, tail and routing. |
| FX-02 | Expose offline creative tools next to editing. Explain when a tool prints new audio, leaves the original muted or needs two clips. | A user can locate pass-by, loop, reverse swell and transient alignment without knowing the command names. Errors provide a next action. Offline work leaves Undo and the original available. |
| MIX-01 | Keep distinct audio and MIDI recording paths, monitor levels and input recovery. Represent automation without adding lanes. | Each processable owner starts with one collapsed Volume lane. Switching the display leaves all other read-enabled curves running. Folders never silently reroute a group. Verify monitor changes do not affect renders. |
| PLAY-01 | Explain blend mode, empty slots, gesture capture and the distinction between take and print. Offer a quick two-source setup without losing existing assignments. | Blend two compatible unassigned sources on an empty pad, then Undo. Selecting A–D does not solo or reset the shared clock. Independent assignments and overdubs remain intact. Square Surround remains a separate spatial tool. |

## MIDI for scoring to picture

A creator should be able to turn a short sample into a musical accent, add or correct notes on a laptop and hear the result on the same timeline. Retain the [MIDI contract](MIDI_INSTRUMENT_CONTRACT.md) and stable clip, note and controller identities.

| ID | Required behavior | Acceptance example |
|---|---|---|
| MIDI-01 | Make instrument creation and opening the relevant piano roll discoverable from Edit. Explain when a clip or instrument is missing. | Create a MIDI Instrument track without a keyboard. Draw a note and edit its velocity. Keep a typed audio track separate. Capture and monitoring reopen off. |
| MIDI-02 | Give selected notes a clear summary, pitch names and selectable musical divisions. Provide batch actions for common scoring tasks. | Select all notes, transpose an octave, set a common velocity or fit lengths to the grid. Only selected notes change. Clamp to MIDI pitch, velocity and clip bounds. Preserve controllers and nonselected events. One Undo per action. |
| MIDI-03 | Enable chord and timing work without tedious re-entry. Preserve the current channel and note start when building harmony. | Add a major or minor triad to a root, avoiding duplicate voices or pitches outside 0–127. New notes have unique IDs. Quantize with strength zero makes no timing change. Avoid exceeding event budgets. |
| MIDI-04 | Preserve deterministic MIDI playback and editing history. | Verify save/reopen, sampler output, sustain, bends, loop boundaries, tempo, PDC and functioning historical takes. Test a physical controller and installed instruments separately before making support claims. |

## Delivery, integrity and quality

| ID | Required behavior | Acceptance example |
|---|---|---|
| OUT-01 | Separate current mix actions from saved output. Summarize duration, tail, channels, format, folder and actual transfer scope. | For a three-second mix and one-second tail, show four seconds. Exact duration can disable the tail with an explanation. Current design playback is clearly distinguished from playing a saved file. |
| OUT-02 | Identify an older mix after a sound-affecting edit, preserve immutable history and handle unavailable files safely. | Render, add a clip, return to Deliver. Warn that the previous mix differs. A rename alone should not invalidate an otherwise identical mix. Legacy output without a comparison record must not be certified current. Check bytes against receipts before enabling verified drag. |
| OUT-03 | Separate a prepared file, a received placement and a durable edit. | Verify native drag with the actual receiver, target track, exact frame, save, quit and reopen before claiming success. File-only use works independently. Keep Resolve timeline identity and conflict checks. |
| SAFE-01 | Preserve session recovery and real-time boundaries. | No SQL, file access, JSON processing, allocation, plug-in instantiation or waits added in the device callback. Preserve the latest user session, indexing state, journal, original media, finalized files and older document compatibility. |
| QA-01 | Deliver a reproducible native build, focused regressions, unchanged full suite and actual UI checks. | Record commit, executable digest, explicit pass/fail counts and any skipped tests. Use generated fixtures and isolated application data. Keep human listening, device tests, vendor testing, benchmarks and cross-application evidence separate. |

## Validation and rollout

1. Exercise the four failure cases on synthetic media and inspect the resulting project records and package contents. Include Undo, stale completions and moved files.
2. Exercise file discovery without a model, a selected range, clip editing, FX, MIDI harmony, Perform and delivery. Compare underlying frames and saved identities. Test app reopen with the same disposable profile.
3. Run the registered regression suite against the final unchanged executable. Stop the isolated bundle before rebuilding. Record failures even if retries succeed. Keep the previously qualified release intact.
4. For a pilot, compare the original and this build on equivalent scenes with five early-career filmmakers and three experienced editors. Target four newcomers completing first export in 90 seconds without assistance, zero wrong files, and three experienced editors able to reopen and identify a printed take. Track time, errors and requests for help.
5. Qualify the optional monitor-only picture guide, large-catalog throughput, physical devices, listening, paid providers, installed plug-ins, receiving editors, accessibility and distribution under the existing [acceptance program](acceptance/M09_PROGRAM.md) and [operator register](USER_TEST_REGISTER.md). Keep unqualified results explicit. A development build does not authorize distribution.
