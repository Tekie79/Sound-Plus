# SoundPlus correction retest and release readiness

December 2, 2026. Reviewed source `a6d8499845c7a26c8a072bb820dece71274d7481` and corrections to the independent review of `15500f5`. [Original review](INDEPENDENT_ENGINEERING_REVIEW_15500f5.md) · [Correction record](../REVIEW_15500F5_FIXES.md)

## Decision

**No-go for external distribution.** The six corrections passed the targeted retest. The current macOS bundle fails required packaging preflight, and the current revision lacks frozen-candidate and signed-install qualification. Supported release claims still require the sign-offs in the release procedure. [macOS release policy](../MACOS_RELEASE.md) · [M09 decision criteria](../acceptance/M09_PROGRAM.md#execution-order)

### Release blocker · Packaging rejects the app icon

The icon change at `23d2e5b` adds the generated `Contents/Resources/Icon.icns`, and the built app's `CFBundleIconFile` points to it. The strict release inventory omits that file. A ZIP dry run against the unmodified development bundle returned exit 1 with `SoundPlus release blocked: Unexpected bundle files: ['Contents/Resources/Icon.icns']`. It produced no package. The earlier stray `__pycache__` directory is absent. [Icon build input](../../CMakeLists.txt#L48-L52) · [Bundle inventory](../../scripts/release_macos.py#L45-L51) · [Strict validation](../../scripts/release_macos.py#L89-L111)

The same inventory drives the package payload and is called by the M09 freeze before its full test run. The packaging unit suite passed because it creates the expected file set from the same inventory, so its fixture cannot expose an omitted CMake output. Add the expected outer app icon to the inventory, validate its plist reference, and test against a real built bundle through structural packaging and frozen-candidate preflight. Keep the unknown-file rejection in place. [Unit fixture](../../tests/test_release_macos.py#L46-L65) · [ZIP payload](../../scripts/release_macos.py#L276-L287) · [M09 inventory and gate](../../scripts/m09_candidate.py#L93-L114)

## Correction retest

| Finding | Independent result | Previously reported live evidence |
| --- | --- | --- |
| SP-01 · Source identity | Pass. The safety suite refused same-path replacement, missing media, channel mismatch and an out-of-range clip. A valid mixed-rate clip retained its original source identity in provenance. | Isolated native app refused an in-place overwrite and a missing file without changing the clip or output count. |
| SP-02 · Atomic placement and Undo | Pass. Queue refusal left the original unmuted. An accepted tool render inserted and muted together, one Undo restored the original, and context changes cancelled placement. | Native Pitch shift applied as one edit. Undo and Redo restored the expected clip states. |
| SP-03 · Exact PCM duplicates | Pass. The native search returned two results from three indexed fixtures. SQLite confirmed matching `pcm2:` digests for the identical pair and a different digest for the one-bit change. The automated tests covered a difference beyond the 30-minute measurement cap and legacy remeasurement. | This review independently drove the native query. |
| SP-04 · Resolve proxy identity and staleness | Pass in the automated bridge tests. Wrong project or timeline was refused, and track enable and supported transform changes changed the signature. | Studio proxy staleness and wrong-project refusal were reported before the final marker-conflict and messaging changes. |
| SP-05 · Resolve marker conflicts | Pass in the automated bridge and link suites. Occupied destinations preserve both markers, note and colour updates persist, and conflicts remain visible until resolved. | Studio conflict, resolution and bridge metadata checks were reported on the final local build. |
| SP-06 · Loop bounds | Pass. The safety suite covered checked frame and placement limits, concurrent memory budget and bit-exact streamed repeats. | The correction record reports a 5.53 GB RF64 render using 1.93 GB peak RSS. It also records refusal of both original 32-repeat stress cases. |

Previously reported native and Studio results above come from the correction record. This review reran the native Library search and the local simulated bridge suite. [Supplied live retests](../REVIEW_15500F5_FIXES.md#live-retest-ut-rev-0104-2026-12-02)

## Candidate and qualification ledger

The local build is SoundPlus `0.1.0 (1)` on Apple Silicon running macOS 26.3.2. Its executable and test hashes match the final correction record, and the bundled bridge matches the checked-in script byte for byte. The executable is ad hoc signed and lacks an embedded M09 source stamp. [Correction build record](../REVIEW_15500F5_FIXES.md)

| Artifact | SHA-256 |
| --- | --- |
| App executable | `17df7da1ac10ee54d8f6f375ab7554b9e714fb2d477f425f88ef369b9327485a` |
| Test executable | `1a4973de85688fa1640a38a92503f2e4d4ecb92ae72dac98bcbd9f6b14888d14` |
| Resolve bridge | `e74924958108adab7de4e993a792327104d0af35dc615cee3d18370439c1a418` |

| Gate | State | Observed evidence or remaining requirement |
| --- | --- | --- |
| Focused correction and adjacent CTest | PASS | **14 passed, 0 failed, 59 of 73 registered suites outside the selection** in 16.15 seconds. The safety suite ran 45 checks, acoustic features 22, Library intelligence 42, and the Python bridge 26. The selection also covered picture, Resolve link, the Designer workflow, project packaging, the M09 harness and the release script's unit tests. |
| Native exact-duplicate correction | PASS | One isolated native run. Three generated mono 48 kHz/24-bit WAVs, two query results, SQLite `quick_check` returned `ok`, and all three source hashes matched after quit. |
| Application bundle and packaging | FAIL | One actual ZIP dry-run attempt failed at the icon inventory check. A passing script unit suite does not satisfy this gate. |
| Source-stamped candidate and full unchanged gate | BLOCKED | The icon check is a prerequisite in the documented freeze command. No current-candidate manifest was found in the tracked evidence. The stored 64/64 pass is tied to `3be7178`, and the selected development run leaves 59 suites unexecuted. [Historical candidate](../verification/m09-prep/REPORT.md) |
| M09 workflow acceptance | OPEN | The stored receipt contains 399 `Not Run` observations for the older candidate. The targeted fixes and harness integrity checks do not close current-candidate acceptance. [M09 program](../acceptance/M09_PROGRAM.md) |
| Listening and physical devices | OPEN | Human listening, real 5.1 and DAC routing, MIDI and controller hardware, and physical picture-to-audio sync need current-candidate evidence. [User test register](../USER_TEST_REGISTER.md) |
| Receiver and installed vendor qualification | OPEN | The correction record supplies narrow Resolve Studio evidence. Release-artifact placement, save, quit and reopen, free Resolve where claimed, and installed plug-in acceptance still require candidate-specific evidence. [Receiver and device gates](../acceptance/M09_PROGRAM.md#execution-order) |
| Signed distribution and release approval | OPEN | Developer ID signing, notarization and stapling, quarantined clean-account install, upgrade and rollback, and owner approval for the exact artifact and scope are outstanding in the reviewed evidence. [Distribution and clean-account procedure](../MACOS_RELEASE.md#authorized-release-candidate) |

Evidence is retained locally under `build/release-readiness-a6d8499/`. Fixtures and catalogs were generated for this review, the native launch used a copied bundle and `--data-dir`, and packaging ran as a private dry run. The working catalog, designs, media, preferences and Resolve projects were outside the review's write paths. Application source and the original bundle were preserved.

## Review checklist

```text
		✓  Baseline   Identify the correction commits and release policy
		✓  Retest     Verify SP-01 through SP-06 on the current build
		✓  Package    Check the current macOS bundle and release evidence
		✓  Assess     Record the release decision and open gates
		✓  Deliver    Verify and publish the review record
```

The review was published in `e14e081d654a3e93cff6a5540055199ed7546bf8` and verified on `origin/feature/m08-1-acoustic-m09-prep` before recording completion.
