# SoundPlus independent engineering review

Reviewed application baseline `15500f53a9610fa583f4f7c9b2fd9b47f2c87b1c` on December 2, 2026.

> Fix status: SP-01…SP-06 are addressed in [REVIEW_15500F5_FIXES.md](../REVIEW_15500F5_FIXES.md) (automated retests pass; native, live-Resolve and large-job retests are registered as UT-REV-01…04).

## Assessment

SoundPlus has a substantial native editing and sound-design foundation. The inspected application separates device I/O, hosted plugins, and AI into helpers. Its regression suite exercises the shared timeline, mixer, recovery, media transfer, and Library against generated fixtures. The latest Design Tools integration bypasses source-identity checks already present in the render pipeline and splits a single user action across two edits. Resolve sync also has gaps where reports of success can diverge from receiver state.

Fix the two High findings before qualifying Design Tools for production projects. Include the Library and Resolve findings in the next candidate's acceptance cases. For each fix below, the retest describes the observable result to verify.

| ID | Severity | Finding | Evidence |
| --- | --- | --- | --- |
| SP-01 | High | Design Tools accepts changed audio at a saved source path | Controller and PCM reproduction |
| SP-02 | High | A failed Design Tools insertion can mute the source and report success | Injected import refusal and Undo reproduction |
| SP-03 | Medium | `duplicates:exact` groups different PCM | Native UI and digest reproductions |
| SP-04 | Medium | Proxy staleness can report a match for the wrong Resolve timeline or a changed picture | Bridge reproduction with a simulated receiver and caller inspection |
| SP-05 | Medium | Marker sync can drop its own marker on a frame conflict and ignore note or colour edits | Bridge reproduction with a simulated receiver |
| SP-06 | Medium | Loop rendering accepts inputs that exceed frame and memory bounds | Checked arithmetic from supported parameters |

### SP-01 · Design Tools bypasses source identity

The controller captures the clip's path, sample range, and saved rate. It reopens the path without checking the saved file stamp, reader rate, channel count, or bounds against the saved asset. The ordinary design renderer checks size, modification time and inode and rejects changed sources. Design Tools can instead create a plausible WAV and provenance record for a different recording. The path-only provenance also omits the second input of cross-synthesis. [Tool source snapshot and reader](../../src/DesignToolController.h#L168-L214) · [Provenance](../../src/DesignToolController.h#L239-L252) · [Existing render source check](../../src/DesignAudio.cpp#L28-L35)

**Reproduction.** Select a one-second 48 kHz source containing 440 Hz. Replace the file at that path with an 880 Hz tone of the same format and length after capturing the asset identity. Run Ring modulation at 0% mix. The controller reports success and inserts a WAV with 880 positive zero crossings in one second. A changed or missing input should stop the operation and leave the selected clip available.

**Fix and retest.** Carry asset and region identity through the job. Revalidate the source at the reader and both inputs for cross-synthesis. Record the verified input identities in provenance. Test same-path replacement, deletion, and a valid mixed-rate design using controlled files while checking the original clip and output directory after refusal.

### SP-02 · Design Tools can mute a clip before insertion succeeds

`addExternal` enqueues inspection and insertion. The controller immediately mutes the source in a separate edit and reports success. The job also remembers a track ID and position, then writes into the active design on completion without validating the originating design, variation, or clip revision. The existing session operation stamps and live-command barriers show how to scope delayed completions to a specific context. [Tool completion and placement](../../src/DesignToolController.h#L153-L163) · [Mute edit](../../src/DesignToolController.h#L259-L268) · [Queued external import](../../src/DesignSession.cpp#L1371-L1416) · [Session stamps](../../src/DesignSession.cpp#L241-L257) · [Context check](../../src/DesignSession.cpp#L655-L678)

**Reproduction.** Render a valid selected clip with the session's import executor configured to refuse the queue submission. The controller reports success, writes one WAV, and leaves one muted clip with zero replacements. With an accepted import, one Undo removes the new clip while the original remains muted. Replacing a clip should commit as one Undoable edit after the destination is verified.

**Fix and retest.** Inspect the finished file first. Use one session edit to insert the result and mute the source after verifying the original document, variation, track, and clip context. Report success after commit. Define how a rejected or cancelled job retains or cleans up its output. Simulate queue refusal, bad media, a document or variation switch, and a moved or deleted source. Verify one Undo restores the original audible state and one Redo reapplies the replacement.

### SP-03 · Exact duplicates can differ in PCM

Acoustic measurement hashes samples after quantising to 16-bit integers. It stops after 30 minutes and still publishes a digest for partial measurements. The query and details count accept that digest as exact. This can hide important differences between alternate takes or long recordings. The Library's duplicates command groups results without deleting files. [Sample cap and quantisation](../../src/AcousticFeatures.cpp#L152-L212) · [Digest finalisation](../../src/AcousticFeatures.cpp#L247-L251) · [Search](../../src/CatalogMetadata.inc#L277-L286) · [Details count](../../src/Catalog.cpp#L291-L313)

**Reproduction.** Index two one-second 24-bit WAVs differing by one least significant bit in their final sample. Both returned from the native query `duplicates:exact` with the same digest. Two 30-minute-and-one-second 16-bit WAVs with identical first 30 minutes and different final seconds also produced equal digests. Both feature records in the second probe were marked partial.

**Fix and retest.** Version a full-length, precision-preserving PCM digest with frame count, sample rate and channel order. Migrate or invalidate earlier exact-match groups. Keep the existing measurement cap separate from duplicate validation. Verify identical WAV and AIFF renderings still match and that low-bit differences, different lengths, altered tails and distinct channel orders do not match.

### SP-04 · Proxy verification can use the wrong timeline

The C++ proxy check captures a linked target and sends only the frame range. The bridge hashes whatever timeline is active. Its digest covers item geometry, media IDs, names and source offsets. It omits track enable state and other picture-affecting properties such as colour or transform. A cache hit attaches before the target check used by the actual render request. [Proxy cache and target](../../src/PictureController.h#L86-L136) · [Signature check](../../src/PictureController.h#L245-L278) · [Signature request](../../src/PictureController.h#L337-L344) · [Bridge signature](../../resources/resolve/transfer.py#L604-L623)

**Reproduction.** Against a simulated receiver, request the signature for project P and timeline T, then make project Q and timeline T2 active with the same item geometry and media ID. Both replies report success and carry identical digests. Toggling the simulated track enable state also leaves the digest unchanged. These checks establish the input gap in the bridge. The current application and an actual Resolve session were not paired for this probe.

**Fix and retest.** Require the linked project and timeline IDs for both the signature query and cache key. Bind the asynchronous receipt to the requesting SoundPlus design. Add supported render-affecting settings to the signature and make its coverage explicit in the UI. Verify that an identically named timeline in a different project is refused, a supported picture change invalidates the cache, and switching designs during a render leaves the new document untouched.

### SP-05 · Marker sync can discard a moved marker or skip edits silently

The receiver deletes SoundPlus-owned markers before checking whether the destination frame is occupied. A conflict preserves the editor's marker and leaves the old SoundPlus marker deleted. The receiver can report one move and one skip in the same reply. Changes to note or colour at the same frame and name are treated as unchanged. The live controller records the payload hash after any successful reply, including partial success. [Receiver reconciliation](../../resources/resolve/transfer.py#L566-L601) · [Live hash and read-back](../../src/ResolveLinkController.h#L308-L350)

**Reproduction.** In a simulated receiver, move a SoundPlus marker from frame 20 to frame 40, already occupied by an editor marker. The reply reports `moved=1` and `skipped=1`. Frame 20 is empty and frame 40 still contains the editor's marker. A note and colour change at frame 20, with the same name, returns success without changing either field.

**Fix and retest.** Compare all published fields and check destinations before deleting or moving markers. Count verified changes from the receiver read-back and expose unresolved conflicts for retry. Verify an occupied frame leaves both markers intact, same-frame metadata changes persist, and a partial failure remains visible after another sync.

### SP-06 · Loop output size needs a preflight limit

The controller limits input duration to ten minutes and allows up to 32 repeats. The DSP allocates the repeated output in memory and multiplies `length * repeats` as signed `int`. A 600-second 48 kHz stereo clip with the shortest accepted crossfade and 32 repeats requires about 6.87 GiB for the result buffer alone. With 192 kHz input, the requested output is 3,686,338,560 frames, beyond the signed `int` frame range. These are computed bounds. No memory-exhaustion job was run. [Supported parameters](../../src/DesignToolController.h#L32-L44) · [Input limit](../../src/DesignToolController.h#L200-L214) · [Repeat allocation](../../src/DesignTools.cpp#L268-L292)

**Fix and retest.** Compute frames and memory using checked 64-bit arithmetic before preparing a job. Set a budget across simultaneous jobs and stream repeated output in blocks where practical. Exercise a short fixture, the largest supported output, and one frame above the limit. Confirm a refused job leaves the session and output directory intact.

## Architecture and release evidence

- **Device boundary.** CMake builds separate audio, AI, and plugin processes. The inspected output callback delegates to the playback engine and input monitoring. The review covered those call sites and the suites below. A host-wide real-time allocation trace was outside this run. [Helper targets](../../CMakeLists.txt#L48-L75) · [Callback](../../src/AudioEngine.cpp#L31-L37)
- **Protected workflows.** Automated coverage includes multitrack automation, fades, mixer routing, common-clock Perform pads, project packaging, take integrity, audio recovery, and generated-fixture AU/VST3 handling. The pre-existing M10 record covers Resolve Studio and records the FCPXML track and marker limitations and the corresponding OTIO behavior. [M10 receiver evidence](../M10_CHECKLIST.md#evidence)
- **Qualification controls.** The 399-case M09 program binds observations to a frozen source and artifact. The repository carries scripted evidence integrity checks, separate release packaging, and an open user test register. The README still describes 26 registered suites. The local Release configuration registered 72. Align the README count and define a required clean-candidate gate with explicit host-dependent exclusions. [Test instructions](../../README.md#repeatable-tests) · [M09 program](../acceptance/M09_PROGRAM.md) · [User test register](../USER_TEST_REGISTER.md)

## Independent execution

Review scope covered the Library, Designer Edit and Perform, Deliver, and their shared persistence, device, and Resolve boundaries. The source walk concentrated on design tools at `15500f5`, Resolve sync at `080239d`, Library intelligence at `9404375`, and the shared paths they call. Tests ran on Apple Silicon, macOS 26.3.2, with CTest 3.31.6, against pre-existing Release build outputs `0.1.0 (1)`. The app and test executable hashes matched the M16 milestone record. The bundled Resolve Python script was byte-identical to its tracked source. The build was reused and has no embedded acceptance-candidate commit stamp. [M16 build record](../M16_CHECKLIST.md#evidence-app-a1b5b5be-tests-3e78dee4-targeted-suites-only) · [Candidate build option](../../CMakeLists.txt#L78-L87)

| Artifact | SHA-256 |
| --- | --- |
| App executable | `a1b5b5bec0e93f3771bdaffe0824c21705ac55f7c6f06e2d67ab329241f2302a` |
| Test executable | `3e78dee40e4c427066f8ff7fbdbdc38dc0da6491420db182c650fb9dfcf9372e` |
| Resolve bridge script | `f6800939efe8474a2d441f14698fe312a3c7ae85bcf0ea731ca2f607f249236d` |

The CTest run redirected generated fixture output into a fresh directory and used its normal source fixtures and binary paths. Five suites were excluded. `sfx_generation` writes to Keychain even with its QA identity. `hosted_vendor_automation`, `plugin_processing`, and `plugin_correctness` can load installed third-party plugins. `advanced_effects_asan` needs a separately verified instrumented artifact. The Asset Library test input comprised two generated mono WAVs. Every native launch used a copied app and a dedicated `--data-dir` with `--disable-ai`. The default catalog, working projects, preferences, original media, and Resolve project were outside the accessed QA paths. The application source and existing build executables were left untouched.

| Evidence category | Result |
| --- | --- |
| CTest | **67 passed, 0 failed, 5 of 72 registered suites excluded.** Elapsed time was 443.03 seconds. The suite output recorded 21 Design Tools checks, 35 Library intelligence checks, 16 acoustic-feature checks, 1,579 Resolve link checks, and 1,983 picture checks. The M09 test validates evidence integrity for the acceptance harness. |
| Native macOS UI and persistence | Opened Library, Edit, Perform and Deliver via Accessibility. The QA catalog indexed two generated WAVs. The exact-duplicate result reproduced SP-03 after quit and relaunch with no import arguments. SQLite `quick_check` returned `ok`, both records persisted, and both fixture SHA-256 hashes matched their generated inputs. |
| Numerical / controller probes | Reproduced changed-source rendering, import refusal and split Undo, and both digest collisions. These probes used the local core build and exercised the current tool controller. |
| Receiver simulation | Reproduced SP-04 and SP-05 against the production bridge code with simulated timeline and marker state. |
| Local distribution structure | The original bundle was rejected because `Contents/Resources/__pycache__` was present. A separate copy without that directory passed ZIP round-trip and strict ad hoc signature verification. Gatekeeper returned exit 3 for the quarantined archive. The ZIP SHA-256 was `050f6f4d9e5b399559cac8d82c390ac64298503a7ce82db9888eda8e5ca3eada`. |
| Human listening, physical hardware and real-world performance | Open. This review did not measure perceived audio quality, physical 5.1/DAC/MIDI/controller behavior, screen-to-speaker sync, or long-clip/large-library performance. Device-facing automated tests provide separate evidence. |
| Current cross-application and vendor qualification | Open. No new import, placement, save, quit and reopen cycle ran in Resolve or another receiving app. Prior Studio evidence remains tied to its prior build. Free Resolve, installed vendor combinations, and third-party metadata read-back require their own runs. |
| Distribution and workflow acceptance | Open. Developer ID, Apple notarization, clean-account acceptance, and the 399-case M09 program require a frozen candidate. |

Local raw evidence is under `build/independent-review-15500f5/`. It includes the CTest log and JUnit result, generated-fixture probe outputs, Accessibility snapshots, and the ZIP dry-run manifest. The repository report carries the reproducible cases and artifact identities.

## Review checklist

```text
		✓  Baseline   Identify the checkout and applicable contracts
		✓  Inspect    Trace application workflows and test isolation
		✓  Verify     Run independent checks against the reviewed revision
		✓  Document   Rank findings and record qualification gaps
		✓  Deliver    Commit and verify publication of the report
```

The report was published in `0a46e8e1003b6e4352c4d3d9ce3c69486cd6503a`. The remote ref `origin/feature/m08-1-acoustic-m09-prep` was verified at that commit before recording delivery here.
