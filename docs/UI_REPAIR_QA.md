# SoundPlus UI regression and repair record · 14 December 2026

Baseline `7aa524b` · `feature/filmmaker-workstation` · [Filmmaker requirements](FILMMAKER_REQUIREMENTS.md)

```text
		✓  Review      Check screenshots, source and open sessions
		✓  Reproduce   Test renaming, dropdowns and plug-ins
		✓  Repair      Fix focus, selection and edit persistence
		✓  Interface   Modernize menus and effect controls
		◉  Verify      Retest native workflows and regressions
		○  Publish     Record evidence, commit and verify push
```

## Execution record

- Confirmed the earlier development app, audio helper and AI helper are live. Keep those processes and their bundle unchanged. Use a separate build/ui-repair tree, a uniquely identified QA copy, disposable data and synthetic recordings. The two pre-existing Markdown edits stay outside the commits.

- Baseline native test (temporary app ID, generated 25 fps scene, disposable catalog) reproduced loss of focus after double-clicking a track name. The accessibility focus returned to the timeline. The compact All Sounds control did not expose usable choices after click and keyboard navigation. Add effect opens a full menu whose title is sized to the entire track filename, as in the supplied screenshot.

- Added a failing UI regression for transport ticks overwriting a pending rename. First run failed 0/1 on the baseline. Fixed the header, Save and related label refresh paths, separated context menu presentation from sidebar children and fixed clearing a collection-only scope. Rebuilt in build/ui-repair. Focused CTest passed 5/5 (designer_view_commands, multitrack_automation, library_collections, performance_state and designer_session). Final native recheck is in Verify.

- First UI build passed 8/8 focused checks. In a temporary native app copy, a direct pointer double-click on a track, Return, Undo, Redo and MIDI rename cancellation worked. A first automated double-click on an inactive window only selected the row. Added F2 and kept reorder gestures out of the second name click. The collection chooser accepted two Down keys and Return for Recently Used, a pointer click for Favorites, then Clear. Searching for `muffled` inserted a Filter on the named audio track. In the separate processing window, the channel layout list changed from MONO to STEREO via keyboard. No conversion or render was requested. Native checks exposed a missing hint while a search field was focused and incorrect encoding in the parameter label. Corrected both before final qualification.

- Added the compact searchable pickers, a keyboard-friendly plug-in browser, improved processing controls and themed detached menus. After the second build, three of four checks passed. A new screenshot assertion had sampled a header glyph. Moved the probe to a blank point after drawing and reran icon_system successfully (1/1). Inspected the resulting four-theme menu sheet and the two-class VST3 browser capture. These are component snapshots. The separate live checks are recorded above.
