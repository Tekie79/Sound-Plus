# SoundPlus UI regression and repair record · 14 December 2026

Baseline `7aa524b` · `feature/filmmaker-workstation` · [Filmmaker requirements](FILMMAKER_REQUIREMENTS.md)

```text
		✓  Review      Check screenshots, source and open sessions
		✓  Reproduce   Test renaming, dropdowns and plug-ins
		✓  Repair      Fix focus, selection and edit persistence
		◉  Interface   Modernize menus and effect controls
		○  Verify      Retest native workflows and regressions
		○  Publish     Record evidence, commit and verify push
```

## Execution record

- Confirmed the earlier development app, audio helper and AI helper are live. Keep those processes and their bundle unchanged. Use a separate build/ui-repair tree, a uniquely identified QA copy, disposable data and synthetic recordings. The two pre-existing Markdown edits stay outside the commits.

- Baseline native test (temporary app ID, generated 25 fps scene, disposable catalog) reproduced loss of focus after double-clicking a track name. The accessibility focus returned to the timeline. The compact All Sounds control did not expose usable choices after click and keyboard navigation. Add effect opens a full menu whose title is sized to the entire track filename, as in the supplied screenshot.

- Added a failing UI regression for transport ticks overwriting a pending rename. First run failed 0/1 on the baseline. Fixed the header, Save and related label refresh paths, separated context menu presentation from sidebar children and fixed clearing a collection-only scope. Rebuilt in build/ui-repair. Focused CTest passed 5/5 (designer_view_commands, multitrack_automation, library_collections, performance_state and designer_session). Final native recheck is in Verify.
