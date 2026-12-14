# SoundPlus 0.2.0 development record

[Requirements](FILMMAKER_REQUIREMENTS.md) · Branch `feature/filmmaker-workstation` · Baseline `88f6f7f`

```text
		✓  Baseline    Check source, contracts and local edits
		✓  Plan        Create branch and detailed requirements
		✓  Picture     Fix cues, timing and project handoff
		✓  Library     Redesign first use, search and audition
		✓  Studio      Unify the UI and improve creative tools
		◉  Verify      Build, test and inspect native workflows
		○  Publish     Commit, push and verify the new branch
```

## Work and verification

- The two pre-existing local edits to E2E_AUDIT_REPORT.md and FILMMAKER_REVIEW_CHECKLIST.md are outside this change. Use build/filmmaker and a disposable data directory. No in-place upgrade.

- Created the development branch from 88f6f7f, specified 0.2.0 outcomes, and started the first independent Release build.

- Expanded the interface brief to cover all workspaces and shared controls, using Krotos Studio as a visual reference. The isolated 0.2.0 baseline compiled.

- Picture and package changes built. CTest passed 4/4 with picture_reference, resolve_link, multitrack_automation and project_package. Covered 49,920 and 97,920 sample positions, repeated detections, distinct event kinds, package rights, changed and corrupt movie data. Native ruler inspection remains in verification.

- Library startup, folder drop, quick filters, duration parsing, waveform scaling and shared Midnight styling built. Passed 6/6 focused tests for search and characterization, themes, catalog metadata, collections, waveform previews and similarity integrity.

- Studio tools and delivery built. Initial Studio subset 13/14. performance_state caught edge pixels from the XY glow. Inset the highlight and corrected the take readout to use captured output frames and rate. Both performance_state and post_audit_improvements passed after correction. Early compile errors in clip lookup and the delivery button declaration were fixed before testing.

- Native workflow on 243a6aa used a new profile, eight generated WAV inputs and a synthetic 25 fps movie. Observed the saved cue offsets, no repeat, separate clip FX, a MIDI triad, new pad assignments and matching then stale mix feedback. Adjusted tiny waveform previews, overlapping clip access and Unicode labels after inspection. The rebuilt source passed 9/9 focused checks.
