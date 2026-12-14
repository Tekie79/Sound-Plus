# SoundPlus Insert controls and MIDI record · 14 December 2026

Baseline `0b9b5c7` · `feature/filmmaker-workstation` · [Filmmaker requirements](FILMMAKER_REQUIREMENTS.md)

```text
		✓  Review      Check the screenshot, contracts and live session
		✓  Inserts     Simplify rows and move plug-in actions
		✓  MIDI        Test loading and piano-roll editing
		✓  Verify      Check native workflows and the full suite
		✓  Publish     Record results, commit and verify the push
```

## Execution record

- Starting at `0b9b5c7`. The live `build/ui-repair` app, audio and AI helpers and plug-in editor stay untouched. Use `build/rack-midi` for 0.2.0 (3) and disposable profiles. Keep the two existing Markdown edits separate. The new request supersedes the older overflow-menu layout.

- Insert pass. Replaced both overflow menus with a right-edge trash button and expanded panel controls. Added a live editor toolbar and generation-checked, slot-specific actions. The first pass caught a tooltip being counted as a toolbar control. After correcting it, 5/5 focused cases passed in build 3 (plugin_processing, plugin_live, icon_system, designer_view_commands and ordered_corrections). Test coverage includes unselected deletion, undo and narrow-window layout. The MIDI importer and piano roll need independent checks.

- MIDI pass. 3/3 focused tests passed (midi_sequencing, midi_instruments and designer_view_commands). Generated type 0 and 1 scores, drop routing, file preservation, sampler identity, low-note hit testing, duplicate prevention, undo/redo, project round trip, corrupt input and a real fixture VST3 load, cancel and failed replacement were exercised. The browser now lives past popup dismissal and swaps instruments only after preparation succeeds.

- First macOS preview (main executable UUID FE7A81E4-74ED-3AE0-B323-3795D070F599). After desktop automation timed out, used macOS Accessibility against dedicated preview bundle IDs. Removing Parametric EQ kept Filter and Undo restored both. The MIDI track menu opened a system file picker and Cancel dismissed it. The effect browser loaded Apple AUBandpass. The editor and trash buttons were 28 × 28 points with a two-point gap. In the separate 500-point editor, Move earlier changed the correct row, Save preset opened a dialog and Copy to Master created a separate slot. Removing both slots succeeded. The host dialog and the always-on-top editor could overlap. The next build lowers that editor for host dialogs.

## Using the changes

- In an insert row, click the trash can to remove that specific insert. Undo restores it. The button immediately to its left opens a hosted editor. The live window has Save preset, Load preset, Copy / move and reorder controls. A single-slot MIDI instrument only has preset actions. Narrow windows use icons with tooltips. The expanded Plug-in controls panel also offers these actions. Effect controls opens stock parameters, lock, reset and transfer, plus presets on compatible effects.
- In Edit, choose **Project tools → Import MIDI file…** or use the MIDI track options, piano-roll open button or command search. The chooser places notes at the playhead. A drop uses its timeline position. Selecting or dropping onto a MIDI instrument keeps its sound. With no MIDI destination the import creates one new MIDI instrument track. Choose a sample or instrument to hear a new track.
- Import reads one type 0 or type 1 PPQ file up to 2 MiB. It merges the musical parts into one editable clip and preserves MIDI channels, note and release velocities, controller messages, pitch bend and program changes. The existing one-hour and 8,192-event project limits apply. Tempo and meter remain those of the project. Metadata, SysEx and pressure do not become events. Type 2 and SMPTE time divisions are unsupported. The source file stays untouched.
- **Fit MIDI notes** returns to the note range. A large range starts around the first sounding pitch. Scroll vertically for other pitches, horizontally or with Shift for time, and use Command-scroll for zoom. Selection-only velocity, transpose and quantize commands leave the score alone when nothing is selected.

## Native component renders

These are final test fixture renders at 2× scale. The selected stock effect is expanded beneath a hosted effect. The second image shows a single imported bass note in a 350-point piano roll.

![Hosted editor and delete controls with the stock Gain panel open](verification/insert-midi/ordered-inserts.png)

![Compact piano roll showing an imported low note](verification/insert-midi/imported-score.png)

## Final qualification

- Build 0.2.0 (3), macOS arm64 Release. Local app at `build/rack-midi/SoundPlus_artefacts/Release/SoundPlus.app`. Ad hoc signatures and the 29-file release inventory passed inspection. The app and separate preview share Mach-O UUID `3D6B7147-BFC8-3E1F-BB15-430924759C06`. Signing distinct identifiers produces distinct executable hashes. Release executable SHA-256 `d280819874625454c2ccb2fb5c9cb32690ecd3a7b54f58f418617a9a8953eb3a`.
- Native preview, Apple AUBandpass. Opened through Add effect. The editor’s Move earlier changed row three to row two. The macOS save panel then appeared above the editor. Saved an isolated preset, loaded it back and observed Preset restored. Plug-in controls revealed the secondary actions and normalized sliders. The far-right trash button removed the hosted row.
- Native preview, MIDI. Used Project tools and the macOS file picker to import an eight-note score into a new instrument track. Draw, 1/8 snap, Pitch bend and Select all worked in the piano roll. Octave higher changed the selected range from D♯1–E2 to D♯2–E3. Fit, Undo and Redo retained all eight notes and restored the expected ranges. The instrument browser loaded Apple AUMIDISynth, opened its two-action preset bar and kept the same instrument when a replacement was cancelled. Closed the piano roll and quit only the preview.
- Controlled CoreMIDI responsiveness run. All 36 test cases reported zero underruns. This benchmark uses a virtual source, a production worker and controlled callbacks. No human listening, physical MIDI keyboard, surround array, DAC latency, Youlean-specific or cross-application acceptance claim.
- Preservation. The original app and three helpers stayed running. Native preview and test data used separate directories. SHA-256 verification matched the eight generated WAVs, reference movie and MIDI score. The imported copy also matched the original. Existing edits to E2E_AUDIT_REPORT.md and FILMMAKER_REVIEW_CHECKLIST.md stay outside these commits.

- Full CTest qualification on the signed app passed 73/73 with zero failures in 539.06 seconds. This includes 1,049 sequencing/sampler assertions and 8,910 instrument assertions. The additional installed-AU run passed 18,517 assertions with SOUNDPLUS_QUALIFY_AU enabled. Apple AUMIDISynth returned a peak of 0.323773, retained state and program across save and reopen, and produced finite PCM on both fresh graphs. All 29 bundle files retained their pre-test SHA-256 hashes. Both app guards and deep signature verification passed after the tests.

- Source and regressions in `442cde116f2c3179ff25daff63a71d116aa5c969` on `origin/feature/filmmaker-workstation`. The GitHub branch head matched the pushed source commit before this evidence-only follow-up. The active user session still runs the earlier build.
