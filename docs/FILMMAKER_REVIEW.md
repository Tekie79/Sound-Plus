# SoundPlus for filmmakers

**Product and native app review · 13 December 2026 · SoundPlus 0.1.0 (1)**

For design review before development. [What failed](#four-reproducible-failures) · [Interface proposal](#a-simpler-workspace) · [Workflow review](#workflow-review) · [Development order](#development-order) · [Evidence](#evidence-and-limits)

## Recommendation

**Make SoundPlus the fastest way to find the right moment in a sound, hear it against a shot and get it into the cut.** Keep the easy exit for someone who just needs a WAV. A project, picture, account and connected editor should all remain optional.

The most valuable change is to make picture timing trustworthy. In the native app I detected two cuts, slipped the picture by one frame, then accepted the suggestions. **Both cues landed one frame early.** Neither appeared on the multitrack ruler. Repeating detection left six spots for two cuts. Collecting the project for another editor then failed on the attached movie.

There is also a strong product here. With the optional model unavailable, I indexed eight files, found three matches for `door`, auditioned one with the keyboard, added it to Edit and rendered a WAV that matched its receipt. The app recovered the design on relaunch. Keep that local workflow and the professional controls behind it.

**The main interface problem is that an editor has to predict what an action will affect.** The same Library button took me to different workspaces. The Edit transfer default covered an entire track even when I had selected one clip. Deliver kept an older file selected after the mix changed. Show the target, timing and version at the point of action. That would do more for simplicity than a new color scheme.

### Three decisions for review

| Decision | My recommendation | Tradeoff |
|---|---|---|
| What should a new user see? | Open directly in Library with **Add folder**, **Open sound** and **Open video**. Restore the last workspace for returning users. | Generation and advanced setup move one step away. No welcome wizard to dismiss. |
| Where should film work live? | Keep **Library · Edit · Perform · Deliver**. Put **Picture & cues** in Edit and offer a direct entry from Library. | Edit needs a responsive layout. A fifth workspace would separate the picture from clip placement. |
| What should the first branch accomplish? | Fix cue timing, visibility, repeat detection and project collection, then make one complete door-slam workflow easy to follow. | Defer new providers, automatic sound placement and a wider mixer redesign until that workflow succeeds. |

I am assuming an early-career editor working alone on a laptop, often switching between an editor and a sound library. A sound designer building layered variations is the second audience. These are design assumptions to test with filmmakers. No interviews or preference study were conducted.

## Four reproducible failures

The first three use the same three-second test scene. A **proposal** is a suggested cut or hit. Accepting one creates a saved **spot**. The interface could call both *cues* and distinguish their status.

| Priority | Finding | Consequence |
|---|---|---|
| Fix first | F1 · Pending cuts keep their old timing after a picture slip | A user can commit a visibly mistimed cue. |
| Fix first | F2 · Accepted spots are missing from the multitrack ruler | The confirmation gives no visible point to inspect or line up with a transient. |
| Fix first | F3 · Repeating detection and acceptance adds duplicate spots | The cue list can grow each time an editor checks the same cut. |
| Fix first | F4 · Collect Project refuses an attached movie | An editor cannot reach the review step for handing off this design. |

### F1 · Timing changes between detection and acceptance

1. Start a 48 kHz multitrack design with a three-second audio clip. Open a 25 fps reference with one second each of black, white and black. The cuts are at video frames 25 and 50, counting from zero.
2. In **⌘K**, choose **Picture → Detect cuts and hits**. SoundPlus reports two cuts and zero hits. Choose **Slip picture later 1 frame**, then **Accept proposals as spots**.
3. Inspect the recovered design. At 25 fps one frame is 1,920 samples, or 40 ms. The picture offset was saved correctly. The spots still used the earlier positions.

| Design samples | First cut | Second cut |
|---|---:|---:|
| Expected with the new offset | 49,920 | 97,920 |
| Saved at revision 8 | 48,000 | 96,000 |
| Error | −1,920 | −1,920 |

[Detection](../src/PictureController.h#L174) converts to samples before review. [Slip](../src/PictureController.h#L246) changes the offset. [Acceptance](../src/PictureController.h#L218) copies the stored samples. The [frame clock](../src/PictureClock.h#L6) already supports the right calculation.

**Fix.** Keep the original video frame and picture identity with each suggestion. Recalculate pending positions when sync changes, or invalidate them with **Picture timing changed · Review again**. Refuse late results from a different document or picture. Show any proposed move to previously accepted or hand-adjusted cues separately and require approval. Until fixed, finish slipping first and clear and re-detect pending proposals before accepting them once.

### F2 · Spots disappear from the working timeline

The status said “2 proposals became spots”. Both times were inside the visible 0–4 s ruler. No diamonds or cue guides appeared, with the mixer and Effects open. The saved data contained both spots. [Edit selects the multitrack component](../src/DesignerView.cpp#L1360), whose [ruler paints ordinary markers](../src/MultitrackEditor.cpp#L599). The [older canvas draws spots and proposals](../src/DesignerCanvas.cpp#L495). [Marker navigation](../src/DesignSession.cpp#L384) already includes active spots.

**Fix.** Share one ruler implementation across both editor paths. Show proposed, accepted, changed, removed and conflicted cues with shape, text and accessible names. Make click, keyboard navigation and the timecode readout agree. Test at several zoom levels, with and without the mixer, and after reopening.

### F3 · Detecting again multiplies accepted cues

After F1, I ran **Detect → Accept** twice without changing timing. Both passes added spots at 49,920 and 97,920. Revision 10 contained **six distinct IDs**, including two pairs at identical times. This confirms duplicate local entries. I did not send them to Resolve.

**Fix.** Compare by source picture, event type and original video frame. Offer **2 already reviewed · 0 new** for an unchanged scan. Preserve manual notes, deliberate layers and editor-owned markers at the same time. Let users accept or skip individual events, undo a batch and see which cues would change before live sync runs. [Current append loop](../src/PictureController.h#L222) · [Spot model](../src/DesignModel.h#L532)

### F4 · A picture prevents project collection

Reopen the design with its local MOV still online. In **Edit → Project tools → Collect project**, choose a parent folder for the new package. The native status showed `Unrecognized file reference: …/CueTest.mov` before file approval. No package was created. The [picture record](../src/DesignModel.cpp#L905) has a path, size, modification time and frame metadata. The [collector](../src/ProjectPackage.cpp#L225) has no matching picture case in its file classification.

**Fix.** List the movie explicitly in the [collection review](../src/PackagePanel.cpp#L151). Default to **Leave picture referenced** and explain the relink needed on another Mac. Offer **Include approved proxy** as a separate choice. Never assume permission to copy a client’s cut. Verify identity before relink, retain offsets and cue IDs, and refuse an unrelated same-name movie. Test local MOV, Resolve proxy, missing picture and audio-only projects, with and without a selected render. Move the package and reopen it with the original media volume disconnected.

## A simpler workspace

A filmmaker cuts from a rainy street to a door slamming. They want to find a close impact, land its attack on the frame the latch catches, add a distant tail and send one sound back to the edit. That is the first experience I would design and test.

**Proposed Library after selecting a sound**

```text
SoundPlus           Library    Edit    Perform    Deliver           Commands ⌘K
──────────────────────────────────────────────────────────────────────────────
Sounds              [ door                                      ]  Filters
  All sounds        Door slam close      ▂▇▃▁▁▁▁▁▁▁   3.00 s   Mono   Selected
  Favorites         Door latch metal     ▁▅▂▃▁▁▁▁▁▁   2.00 s   Mono
  Scene 04          Door slam distant    ▁▁▄▆▄▃▂▁▁▁   5.00 s   Mono
  + Add folder
──────────────────────────────────────────────────────────────────────────────
Door slam close     IN 0.000 s     OUT 0.864 s     Selection 0.864 s
                    ├───▂▇▅▃▁────┤──────────────▂▅▃▁─────────────────────────
Play selection      Loop   Mark in   Mark out   Clear       [Add to Edit ▾]
                    Monitor 70%                      Drag selection   Send ▾
```

**Proposed Edit with a picture attached**

```text
Scene 04   Saved         Library    Edit    Perform    Deliver       Send ▾
──────────────────────────────────────────────────────────────────────────────
Sound browser       Picture · 25 fps · 01:00:01:00       Cues      1 of 2
[ door          ]   ┌─────────────────────────────┐     01:00:01:00   Door
Door slam close     │       Reference frame       │     01:00:02:00   Review
Door slam distant   └─────────────────────────────┘     [Place at cue]
                    Play scene   Loop cue   Guide off    Clip    FX    Routing
──────────────────────────────────────────────────────────────────────────────
                         01:00:00:00       ◆ Door        ◇ Cut
Door • Audio                            ░░░█▆▃▂▁
Room • Audio             ░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░░
──────────────────────────────────────────────────────────────────────────────
Selected clip · 0.864 s      Sync point at Door          Undo     Mixer
```

These are layout sketches. The waveforms and cue names illustrate a proposed scene. The preview, guide switch and cue list describe new work.

**How it should feel**

- **Start with the material.** On an empty Library, replace the empty table, metadata card and unused transport with a single drop area and three real actions. Say “Your files stay where they are.” Let the first sound play as soon as it is ready. Offer a dismissible, locally bundled practice scene only if its audio and picture are cleared for redistribution.
- **Give the scene the space.** Keep one project title, one save indicator and one clearly labeled transport owner. In Edit, show the timeline across the full width below the browser and picture. Let the user dock or float the picture and choose between cues and the inspector. Keep the audio-only timeline large when no picture is attached.
- **Make the primary action specific.** Use “Add to Edit”, “Place at Door” or “Export mix”. Put the icon and verb together for unfamiliar actions. Keep familiar Play, Stop, Undo and Zoom icons. Show a short hint on first use and keep the keyboard equivalent visible on focus.
- **Keep the visual language restrained.** Retain [Lucide](ICON_SYSTEM.md), [existing themes and semantic colors](../src/Theme.h#L30) and user accent choices. Try a neutral graphite work surface, one accent for the selected action, and color on clips for identification. Reserve red for recording, clipping and errors. Use position, text and shapes as well. Remove nested outlines when a heading and spacing already define a group.
- **Set a readable scale.** Prototype 14-point body text, 12–13-point secondary labels, 18-point section titles, aligned digits for timecode and 32–36-point control targets. Keep the existing subtle 10-point upper-corner fade handles and IN/OUT directions. Allow more generous hit areas without obscuring trim or gain gestures.
- **Design for a laptop first.** With both side panels open, 320 points of browser, 6 of divider and 350 of inspector leave 364 points at the 1,040-point minimum width, before margins and track labels. The current layout then allows roughly 166 points for timed content. This is a [source-based estimate](../src/DesignerView.cpp#L1637), using [shell sizing](../src/Workstation.h#L108) and the [track header](../src/MultitrackEditor.cpp#L280). Below 1,200 points, try one optional side panel at a time. Keep timecode, active selection and transport visible. Remember the user’s layout per workspace.

## Workflow review

### 1. First launch, Library and search

**Observed.** “Add your sounds” is an instruction in the middle of the window. The actual Add Folder action is a small icon under Collections, near similar folder icons. Generate SFX and Transform already have text buttons. With the model unavailable, the field still invites a description while separate messages explain the limitation. All Sounds and All sources look selected at once.

**Change.** Keep **Add folder** visible under Sources. Explain collection and source together in a single filter summary such as “Favorites in Scene 04 · Clear filters”. Give folder drops a clear indexing preview before registering a source. Offer a temporary, directly playable file for quick edits. Today a [single Library file drop](../src/LibraryView.cpp#L2633) becomes a similarity reference, while [Edit accepts multiple audio files](../src/DesignerView.cpp#L1829). Keep **Find sounds like this** as an explicit drop target.

Match the prompt to what is ready. Show **Search names and tags** first, then **Describe a sound** once analysis is usable. Keep current results while indexing. Surface useful filters such as *Short tail*, *Loopable* and *Mono* with removable chips backed by the [existing measurements and search syntax](M13_CHECKLIST.md). On zero results, offer **Clear filters**, **Search all sources** or optional local model setup according to the cause. Keep smart collections, metadata editing, tagged copies, duplicate review and advanced columns available in Details.

**Trust.** Keep measured properties distinct from inferred labels and user edits. Earlier [acoustic evaluation](verification/m08-1/REPORT.md) ranked one door creak as rain. Keep the existing excerpt preview and explicit **Apply / Reject** review close to each suggestion. Show **Local** for description and example search, **Uses microphone** for voice sketch, and provider, upload scope and billing status for [generation](verification/m01/REPORT.md) and [transformation](verification/m02/REPORT.md). Group paid actions under **Create**. Keep the consent screen and job history. Never retry a paid request automatically.

### 2. Audition, marking and adding sounds

**Observed.** The arrow keys and Space worked well. There are multiple play targets, two repeat controls, device and channel selectors, and a matching-moments control even for a whole recording. The quiet test tones looked nearly flat, especially under the clip gain line. The accessibility tree repeated each result as a nested row. Actual VoiceOver speech was not tested.

The strongest example of unclear behavior came from **Add marked region to Designer**. The first use opened Edit. After visiting Perform and returning to Library, I set OUT and used the same button again. Perform opened with all four corners unassigned. The autosave showed the new 0.864 s clip at sample zero on the **same track** as the first 3 s clip. Both names overlapped on the timeline. The [workspace choice](../src/Workstation.h#L115) follows the previous mode, while [adding the clip](../src/DesignSession.cpp#L1285) uses the playhead and requires an explicit slot for corner assignment.

**Change.** Make the duration, editable IN and exclusive OUT, keyboard hints and whole-file fallback visible beside the selection. Put the [existing event refinement](verification/m03/REPORT.md) beside a relevant hit. Offer display-only vertical waveform gain for quiet material. Label preview changes separately from gain printed to the file.

Make **Add to Edit** go to Edit every time. Its menu previews **Current audio track at playhead**, **New audio track**, **Place at cue** and **Assign to Pad A → corner**. Show a ghost clip and “Overlaps 1 clip · both will play” when applicable. Preserve intentional layering. Offer **Undo** and keyboard access to select either overlapping clip. Keep a direct drag/export route for editors who never build a design.

### 3. Picture, cues and Resolve

**Observed.** Searching ⌘K for `sync video` returned zero rows. `picture` returned nine. The [command filter](../src/WorkspaceCommands.h#L75) checks every word against the label. The [command list](../src/Workstation.h#L734) already contains picture, Resolve linking, marker sync, playhead and offline design tools. The [floating picture player](../src/PictureReference.mm#L314) is deliberately muted.

**Change.** Put **Open video** and **Link Resolve** beside the Edit time display. Add ordinary terms like *movie*, *sync video*, *add sound* and *export WAV* as command aliases. Explain missing prerequisites inline. Give each cue a timecode, name, source, review status and assigned sound. Let the user loop across a cut, compare two candidates against picture, then align a clip’s sync point to the cue in one undoable action. Preserve the sound’s lead-in. Explain any placement that would start before zero.

Show the linked project, timeline, frame rate, sync direction and conflicts before pushing markers or placing audio. Keep local markers, detected spots and imported markers distinct in storage. Make **Follow**, **Two-way** and **Live marker sync** visibly different modes. Keep [proxy checks and editor-marker protections](REVIEW_15500F5_FIXES.md). Add an optional guide track for dialogue context through the existing audio engine, muted by default and excluded from exports. Qualify its latency and seek behavior separately.

### 4. Editing, mixing, effects and recording

**Observed.** Edit has Save in both the shell and project row. The inspector shows Layer while the timeline has clips on tracks. In Effects I saw three **Add effect** actions for Clip source, Track and Master. The first two used the same WAV name. Meanwhile useful tools like **Align transients**, **Seamless loop** and **Reverse reverb** are in [command search](M16_CHECKLIST.md).

**Change.** Put clip gain, fades, trim, pitch and sync first. Name the processing target in the action, such as **Add clip effect**. Show the signal path on demand, including bus and master. Let **Build an impact**, **Extend ambience** and **Make a transition** open reversible previews using existing tools. Show whether a result changes a live insert or creates a rendered clip. Keep full plug-in editors and advanced routing one step away.

Use a recording strip that names the source and destination before capture. **Record audio** shows input, meter, arm and monitoring. **Record MIDI** names the instrument and device. **Record performance** describes the gestures captured. Show where to recover interrupted recordings and what Undo retains. Keep [audio](AUDIO_INPUT_RECORDING_CONTRACT.md) and [MIDI Instrument](MIDI_INSTRUMENT_CONTRACT.md) tracks distinct. Keep folder organization independent from Group Bus routing. Show which [automation](verification/m05/REPORT.md) parameter is displayed and which is armed, with a count of other curves playing. Retain one collapsed Volume-first lane per processable track.

### 5. Perform and variations

**Observed.** The first Perform screen showed **Blend off**, four unassigned corners, four macros with “No mapped targets”, Record, Save Snapshot, Live Design, Original and Render Take. The XY surface is visually prominent. It needs a better first action.

**Change.** Offer **Blend two sounds** and **Build a layered impact** alongside **Start empty**. Preview assignments before changing the document. Show which sounds remain audible outside the blend. Reveal mapped macros by useful names such as *Weight* and *Space* and collapse unused ones into **Map a control**. Add a short comparison strip for the last performance, a saved snapshot and alternative renders. Explain that a take captures timed controls and **Print to Edit** creates audio. Reuse [weighted source pools](../src/SourcePools.cpp#L301), existing variations and [live triggers](verification/m06/REPORT.md).

Keep the [four pads](PERFORM_MULTIPAD_CONTRACT.md) on one clock with independent assignments, mute, solo, overdubs and printing. Picking a pad must never solo it. Label the pad **Blend sources** and the [Edit surround control](SURROUND_XY_CONTRACT.md) **Position in room**. Give both keyboard and numeric alternatives.

### 6. Deliver, sharing and recovery

**Observed.** Deliver puts **Export** and **Exports** side by side. Rate, depth, split channels, start/end, fixed tail, BWF, AIFF, normalization and dither precede the first render. A 3 s design produced a 4 s file because of the 1 s default tail. After another clip was added, Deliver still showed the revision 3 WAV, “Rendered” and **Drag verified export** at revision 5. The earlier file was valid. It did not contain the new clip.

**Change.** Present **What**, **Where** and **Result** in that order. Show a plain summary, for example “Full mix · 3.00 s + 1.00 s tail · Stereo WAV · 48 kHz · 24-bit”. Use the current layout by default, retain deliberate mapping for surround, and let the user choose **Exact duration** with a tail warning. Put additional formats, split sets, BWF, dither and normalization under **Advanced**. Keep loudness measurements separate from delivery guarantees.

- Bring the same **Send** control to the same position in each workspace. State the actual [scope](../src/TransferControls.cpp#L289), including any remembered choice. Defaults vary between marked range or original, entire track and pad. Distinguish **Drag original**, **Prepare selected WAV**, **Export mix**, **Stems** and **Send to Resolve**. Display the destination and any copy before acting.
- Keep immutable history. Show **Earlier mix · 1 clip added since export** with **Render current mix** and **Use earlier WAV**. Compare sound-affecting content, take, scope and render settings. A metadata-only revision should not trigger a false warning. Name the play target so previewing a saved output cannot be confused with playing the live design.
- **Source-review risk.** [Deliver](../src/DeliveryWorkspace.h#L117) calls [outputFiles](../src/LayoutDesign.cpp#L5) and the [drag path](../src/UIComponents.h#L104) checks existence. Those checks alone do not rehash current bytes. Test same-path replacement and split-set tampering. Revalidate changed files against the receipt on a worker before making a verified drag available. I did not replace a file or observe a wrong delivery.
- Label the collection action **Collect project for sharing**. List included media, excluded plug-ins, picture policy and estimated size before approval. Explain that a [collected copy](verification/m07/REPORT.md) does not redirect files already used by Resolve. On reopen, distinguish a recovered draft from the named save and last export. Offer **Compare**, **Save as** and **Locate missing files** without guessing a replacement.

## Development order

| Order | Scope and relative effort | Exit condition |
|---|---|---|
| 1 | **Cue and package fixes** · Medium to large. Add failing tests for F1–F4 before changing behavior. | Correct samples or explicit invalidation, two visible cues after repeated scans, and an approved package that reopens with the intended reference policy. |
| 2 | **First sound through export** · Medium. New empty state, adaptive Library, explicit add targets, simplified transport and version-aware output summary. | A new editor can deliver the exact marked range without a project, account, external app or optional model. An older mix is clearly identified. |
| 3 | **Picture-led Edit** · Large. Cue review, sync-point placement, context audition, command aliases and visible Resolve status. Prototype the guide track separately. | An editor can compare and place two effects at a cue, undo, reopen and verify sync. Requalify real receiving apps before promising placement. |
| 4 | **Creative depth** · Medium. Guided Perform, clip tools, recording clarity and mixer refinements. | An experienced user can record a layered variation, compare it, print it and reopen it without losing existing mappings or routing. |

Effort is relative, with no staffing or delivery dates assumed. I would approve steps 1 and 2 first. Keep feature work on a new branch after review. Record each fix independently so workflow changes can be compared against the current interface.

### Engineering boundaries

Keep the native JUCE/C++ shell, shared catalog, designer session, isolated helpers and existing DSP. Centralize command names, aliases, availability reasons and shortcuts so buttons and ⌘K use the same actions. Share cue drawing and timing logic across both canvases. Keep preview state separate from committed edits. Run file checks, decoding, inference, plug-in construction and graph preparation outside the [device callback](../src/AudioEngine.cpp#L31).

Protect original media, reversible catalog organization, autosaves, recording journals, IRs, automation IDs, historical take recipes, channel order and latency compensation. Never silently reassign a changed reference. Preserve the [hosting rules](PLUGIN_HOSTING_CONTRACT.md), [automation bindings](HOSTED_AUTOMATION_CONTRACT.md) and [existing corrections](REVIEW_15500F5_FIXES.md). Earlier audit lists predate picture support, marker sync, catalog migration backups, AIFF, BWF and waveform cache controls. These capabilities already exist in the reviewed source.

### How to decide whether it is simpler

Run the same tasks on today's build and the proposed branch, alternating order with equivalent scenes. Start with five early-career filmmakers and three experienced sound editors. Include keyboard-only and assistive-technology use. These are proposed pilot targets, not measured outcomes.

| Task | Proposed acceptance |
|---|---|
| Find a latch, play it, mark the useful part and export | At least 4 of 5 newcomers finish unaided in 90 s with a small local folder. Zero wrong-range or wrong-file deliveries. |
| Align an impact to the second shot and compare alternatives | At least 4 of 5 find picture tools unaided. Check the saved sync point at 23.976, 25 and 29.97 DF, after slipping, re-detection, Undo and reopen. No extra spots. |
| Perform, revisit and print a variation | All 3 experienced users recover the take and identify what was printed. Record time, backtracking, wrong targets and missed actions. |
| Send, revise and hand off | Verify receiver import, placement, save, quit and reopen, including exact target, frame and online media. Exercise offline media, conflicting markers, changed files, cancelled work and project transfer to another Mac. |

Also test at 1040 × 680, 1360 × 860 and a larger display, across 100%, 115% and 130% interface settings and all themes. Check focus return, accessible row announcements, numeric controls, truncation and color-independent status. Benchmark search, audition latency and timeline responsiveness on the same large catalog before and after. Measure missed audio deadlines separately. Run focused regressions and the full unchanged-build qualification gate before any release decision.

## Evidence and limits

**Baseline.** Reviewed `feature/m08-1-acoustic-m09-prep` at `e4309a23082ee2fdc305b0a9158bcd8f40052ab9`. The only tracked difference from frozen source `626fe68d49a24e90e9623e8a4af4186f371047e7` was the release record. Native walkthrough on Apple Silicon, macOS 26.7.3, 1360 × 860 content, Midnight at 100%, with the [frozen pre-signing executable](RELEASE_0.1.0-1_SELF_SIGNED.md). SHA-256 before and after was `77ff4ce7e181ed4e2324104c9a188f67f81c8c12efa0402575e3934fcc63d077`. No rebuild or source edits.

**Method.** Followed the [product brief](Sound_Design_Workstation_Architecture_and_Requirements.pdf), especially UX-01 through UX-05. Reviewed the principal workflows, source paths and contracts, including the [post-production roadmap](POST_PRODUCTION_ROADMAP.md). Used native screens, the macOS accessibility tree, autosaves, a WAV receipt and independent media inspection. This is a product review with targeted runtime checks. It does not exhaust every code path, device, theme or plug-in.

**12 review checks · 7 passed · 4 failed · 1 inconclusive.** These are the observations from this review, separate from automated release suites. Product recommendations above are judgments unless accompanied by an observed failure.

| Check | Result | Evidence |
|---|---|---|
| Import folder | Pass | 8 of 8 generated mono 48 kHz, 16-bit WAVs showed ready. |
| Search without optional model | Pass | `door` returned exactly the three expected filenames. |
| Keyboard audition | Pass | Down selected the expected sound. Space changed Play to Stop and the waveform cursor advanced. |
| Mark OUT and add | Pass | The second clip retained source samples 0 through 41,471, or 0.864 s. See the placement issue above. |
| Default render | Pass | The first clip produced 192,000 stereo frames at 48 kHz, 24-bit PCM. Signal was present in the first 144,000. The last 48,000 were silent. SHA-256 matched the output record. |
| Recover design | Pass | Normal quit and reopen recovered the edits and retained the earlier export. |
| Picture and cut detection | Pass | 320 × 180 MOV, 75 frames at 25 fps. Player read 01:00:00:00 at frame zero. Native detection reported two cuts and zero hits. Independent decode located frames 25 and 50. |
| Accept after slip | Fail | F1. Both spots 40 ms early. |
| Multitrack ruler | Fail | F2. Neither accepted spot visible within the displayed interval. |
| Repeated acceptance | Fail | F3. Six IDs for two events after three passes. |
| Collect with local picture | Fail | F4. Rejected the existing MOV before review. |
| Pointer range marking | Inconclusive | The automated drag did not establish a short range. The first clip used all 144,000 frames. Retest with a physical pointer before classifying this as a bug. |

**Preservation.** Used a disposable `--data-dir`, an unavailable test model directory, generated media and an isolated render destination. The eight audio source hashes, picture hash and finalized WAV hash remained unchanged. A lookup by app name also opened the installed copy on its default catalog. I closed it normally without editing or using it for tests. Automatic writes on startup and quit were not audited. The existing local edit to `E2E_AUDIT_REPORT.md` was preserved.

**Qualification still open.** The [release record](RELEASE_0.1.0-1_SELF_SIGNED.md) reports 74 passed and 0 failed on the frozen build. No CTest suite or [399-case M09 run](acceptance/M09_PROGRAM.md) was executed here. The WAV check covers structure, signal presence, tail and receipt only. Human listening, perceived sync, real-footage accuracy, physical surround/DAC/MIDI/controller testing, installed vendor compatibility, paid providers, performance benchmarks, clean installation and receiving-app acceptance remain separate. No Resolve session, external send or cloud generation was initiated. See the [operator register](USER_TEST_REGISTER.md) for earlier evidence and open checks.
