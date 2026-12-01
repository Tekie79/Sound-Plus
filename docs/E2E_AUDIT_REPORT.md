# SoundPlus end-to-end release-readiness audit

**Verdict: not ready for release.** The development build is technically strong: it builds cleanly, passes every automated suite and handled every fault I injected without losing data. It still can't be released for three reasons:

1. None of the 399 M09 acceptance cases has a recorded result on any candidate.
2. Several Core V1 requirements in the v1.0 specification are missing or only partly built.
3. There is no Developer ID signing or notarization, so distribution stays No-Go.

The audit found and fixed three defects. Two of them could put wrong data in front of a user or a receiving application.

Audit date 2026-12-01. Baseline `cef66e4` on `feature/m08-1-acoustic-m09-prep` (clean tree). Host: macOS 26.3.2 (25D2150), arm64, built-in speakers and microphone only. [Checklist](E2E_AUDIT_CHECKLIST.md)

## Evidence by category

| Category | Result on this audit |
|---|---|
| Release build of baseline `cef66e4` | 254/254 steps. The 34 warnings are all benign (deprecated `Font`, missing field initializers, one ctor reorder with no field dependency, one sign-compare that fails safe) |
| Full unfiltered CTest, baseline | **64/64 passed**, 524.7 s, including `advanced_effects_asan` |
| Python suites not registered in CTest | `test_resolve_transfer.py` 3/3, `test_release_macos.py` 9/9 passed |
| Full unfiltered CTest, final build with fixes | Three runs: 63/64, 63/64, **64/64**. Each failure was a different intermittent suite that passed alone; see "Final gate" |
| Native UI (driven through the macOS Accessibility API on an isolated `--data-dir`) | Import, search fuzzing, selection, audition, error surfacing, drag preparation, rename/offline/reconnect, external modification, audio-helper SIGKILL, app SIGKILL, quit/reopen, duplicate-instance launch. Screen capture was blocked by OS permission, so this evidence is the AX tree plus catalog state, not screenshots |
| Numerical checks | Delivery-receipt SHA-256 compared against the source bytes. Physical frame counts computed independently for each fixture. Drop-frame timecode conversion in `resources/resolve/transfer.py` compared against an independent SMPTE reference: 0 mismatches across 29.97/59.94 DF, hours 0/1/23 and every minute boundary |
| Static review | Real-time callback path (`AudioEngine` → `AuditionCore::render` → `PcmStream::read` → `InputRecordingService::monitor`), IPC framing, SQL construction, design save/publish, ElevenLabs provider and Keychain handling, Resolve bridge |
| **Not exercised** | Human listening, physical 5.1/MIDI/controller/external interface, the Resolve receiver's Save/Quit/Reopen, in-app vendor VST3/AU, paid provider calls, VoiceOver, the 30-minute underrun soak, the 100k-file benchmark, signing/notarization/Gatekeeper. Each of these remains open |

## Defects found and fixed

### F1. Truncated WAV/AIFF files were shown as Ready with their full header duration and delivered with a "verified" receipt. Severity: High (data integrity)

- **Reproduce.** Index a WAV whose `data` chunk declares more bytes than the file holds, for example an interrupted copy.
- **Observed.** On the baseline, a 1,000-byte file showed `1.000 s · 96000 frames · 1000 bytes · Ready`. It auditioned as silence with no warning. *Prepare audio to drag* wrote a receipt with `samples: 96000` and `processing: "verified-source"`, but the file holds 159 frames. The same happened for files holding 826 and 16,000 frames.
- **Cause.** The scanner trusted `AudioFormatReader::lengthInSamples`. JUCE's WAV reader takes `dataLength` from the chunk header and silently zero-fills reads past EOF.
- **Fix.** `availablePcmFrames()` ([Catalog.cpp](../src/Catalog.cpp)) opens a memory-mapped reader. JUCE clips the map to the real file size. When the physical extent is shorter than the declared length, the header reader ([LibraryService.cpp](../src/LibraryService.cpp)) marks the asset failed with *"Incomplete audio: the header declares N frames but the file holds M. Repair or re-export it, then Rescan."* Compressed formats keep their decoder checks.
- **Verified.** On a fresh catalog in the rebuilt app, all three truncated fixtures report their exact physical frame counts. Every complete fixture is still Ready: 1-frame, 6-channel, 96 kHz/24-bit, AIFF, ALAC CAF, Unicode name and silent file. A regression was added to `library_and_audio`.
- **Upgrade note.** A catalog that already holds a truncated file re-evaluates it only after the file changes or its header is re-read.

### F2. AppleDouble `._*.wav` sidecars were indexed as failed recordings. Severity: Medium

- **Observed.** macOS writes a `._name` sidecar beside every file on FAT, exFAT and SMB volumes. On the baseline, the sidecar was row 1 of the Library and ranked #1 for "click", above the real recordings. Its label read "0 channels, STEREO, failed". On a real external drive this doubles the item count and adds one failure per sound.
- **Cause.** The scanner skips dot-directories but not dot-files. `supportedExtension()` accepted any name with an audio extension.
- **Fix.** `supportedExtension()` rejects the `._` prefix. That one function gates the scanner, the FSEvents filter, drag-drop, source pools and project collection.
- **Verified.** The sidecar is absent from a fresh catalog. The regression asserts both the predicate and that the FTS result count is unchanged.
- **Upgrade note.** Sidecars already in a catalog become offline records rather than disappearing.

### F3. The single-writer catalog guard could be bypassed by any path alias. Severity: Medium (data integrity)

- **Observed.** With one instance running, a second launch with `--data-dir /tmp/…/e2e-data` (the alias of `/private/tmp/…`) opened the same `library.sqlite` writable. Both windows ran live scanners and autosave against one catalog. Letter case and `..` aliases behave the same way.
- **Cause.** The lock name was `hashCode64()` of the spelled path.
- **Fix.** [Main.cpp](../src/Main.cpp) also takes a non-blocking BSD `flock` on `library.lock` inside the data folder. The kernel resolves that lock per inode, so every spelling of one folder contends for it. The legacy name lock is kept, so an older running build is still detected. If a volume doesn't support `flock`, the legacy behaviour remains.
- **Verified.** In the native app, a second launch through the `/tmp` alias with an upper-case folder name was refused. Only the first process held the catalog.

## Open defects and risks (not changed)

| ID | Severity | Finding | Recommendation |
|---|---|---|---|
| O1 | Medium (QA procedure) | `build/semantic/model-pack` is missing `text_model_quantized.onnx`. The documented M09 reopen command in [m09-prep/REPORT.md](verification/m09-prep/REPORT.md) points at it, so AI search shows "Model unavailable" and M08/SRCH cases can't be run as written. The installed pack under Application Support is complete; all eight hashes match. | Repoint the command or reinstall the pack. Name the missing file in the model status (AI-04 "actionable model status") |
| O2 | Medium (spec PRJ-04, OPS-08) | No catalog backup is taken before schema migrations. Migrations are transactional, but no pre-migration snapshot exists for restore or rollback | Use `sqlite3_backup` to a versioned file before any `user_version` bump, and offer a restore |
| O3 | Low–Medium | Durability uses `fsync()` without `F_FULLFSYNC`, and SQLite runs `synchronous=FULL` without `PRAGMA fullfsync`. On macOS that doesn't flush the drive cache, so atomic rename stays correct but the newest save can be lost on power failure | Add `fcntl(F_FULLFSYNC)` on design, journal and receipt publication, and `PRAGMA fullfsync=ON` for the catalog |
| O4 | Low | Float WAVs containing NaN/Inf are indexed as Ready. Audition then fails safely with "Nonfinite audio samples; replace or repair" | Flag at analysis time, as F1 now does for truncation |
| O5 | Low (UX) | You can't save over an existing design file whose checksum is corrupt: `saveDesign` reloads the target before backing it up and throws. Data is preserved, but the user must use Save As | Back up the corrupt target as `.corrupt` and continue |
| O6 | Low (UX) | "Audio process restarted. Select a sound to audition again." stays visible after a new sound is selected | Clear it on the next successful audition |
| O7 | Low (a11y) | Each Library result is exposed as a row nested inside an identically labelled row, which double-announces in VoiceOver. A failed 0-channel row reads "STEREO" | Expose one row and omit the layout for 0 channels |
| O8 | Low (process) | `tests/test_resolve_transfer.py` and `tests/test_release_macos.py` are not registered in CTest | Add them so the unfiltered gate covers them |
| O10 | Medium (reliability) | `hosted_instrument_automation_au` failed once in the full gate after 3.4 s, against a normal ~12.6 s, with *"Live insert owner closed; no output is certified"*. It passed 3/3 in isolation. The cause is in `HostedRackClient`: it borrows any `endpoint.json` whose rack, rate, layout and slots match, even when that owner is already shutting down (`exchange->closing`). The borrowing call then fails instead of waiting for the next owner generation. The product fails safe, with no uncertified output, but the operation aborts. The harness message also reports "0 checks" from `Tests.cpp`'s own counter, not the suite's, which hides where the failure happened. The same mechanism exists without this audit's changes | Skip endpoints whose exchange is `closing` and keep polling within the existing 20 s window. Report the suite's own check count |
| O11 | Low–Medium (test reliability) | `surround_xy_device` failed once in the full gate with *"Stop closes retained paired motion"*. It passed 3/3 in isolation. The check needs at least one Touch point captured in a fixed 105 ms `pump()` window against the real Core Audio device, so it is timing-sensitive under machine load | Wait on a condition (first point acknowledged) rather than a fixed window. Until O10 and O11 are fixed, the unfiltered gate is not reliably deterministic |
| O9 | Info | Some catalog SQL uses escaped literals rather than bound parameters. Every case reviewed escapes correctly, and FTS fuzzing (quotes, `NEAR(`, `' OR 1=1 --`, `^`, `:`, CJK, a 200-character token) produced no errors | Prefer binding as a hardening step |

Reviewed and found sound: the audio callback is lock-free and allocation-free on the reviewed path. IPC frames are ASCII-escaped, which survives split `recv()` reads. Unknown-outcome provider failures go to Review and halt the batch, with no silent re-billing. The Keychain item uses `WhenUnlockedThisDeviceOnly`. Redirects are disabled and responses are capped at 32 MB. Design saves stage, verify, fsync, back up and then atomically publish. After an app SIGKILL, the helpers exit and leave no orphans, `integrity_check` passes, and the catalog is identical after reopen. After an audio-helper SIGKILL, a supervised restart happens with a clear message. A rename keeps the asset ID, offline records survive, reconnect restores the same IDs, and an external byte change advances the revision.

## Gaps against the v1.0 requirements (Core V1)

| Requirement | Status in source |
|---|---|
| EXP-01 AIFF export, 16/24/32f | WAV only: 16-bit, 24-bit and 32-bit float. No AIFF writer found |
| EXP-04 BWF `TimeReference` and timing manifest | Not written. Only the `bext` description is set |
| LIB-08 back up and restore organization with asset IDs | Not found |
| Rebuildable cache size totals, quota and eviction | Not found |
| SMP-02 weighted random and no-immediate-repeat pools | Seeded hash choice (`pool-fnv1a64-smix-v1`). Weighted selection and the no-repeat rule were not found |
| SRCH-05 local relevance feedback | Not found. Reciprocal-rank fusion (k=60) is implemented |
| DVR-01/02 Resolve Workflow-Integration panel and marker publication | Delivery uses a local `ResolvePython` bridge for placement. No marker publication (`AddMarker`/`GetMarkers` absent). Allowed after core per spec M5 |
| CUE-* spotting and reference picture | Absent. Integration milestone (M4) |
| OPS-05 signed, notarized installer | No-Go: no Developer ID identity or notary profile on this Mac |
| UX-05 usability gate, OPS-08 screen reader | No recorded sessions |

## Acceptance and release status

- The M09 registry has 399 cases: 181 P0, 214 P1 and 4 P2. **All 399 are Not Run** on run `fbd8a3e5-e147-4fed-a583-f983d5b112db`. The historical M00 record has 65 passes and 186 unfinished cases.
- A release needs at least four more things:
  - The P0/P1 cases and the 7 journeys executed on a frozen candidate.
  - Physical stereo/5.1, MIDI and microphone sessions, plus human listening.
  - A real Resolve Save/Quit/Reopen.
  - Developer ID signing, notarization and a quarantined clean-install/upgrade/rollback, with owner sign-off.
- Passing automated tests does not establish production readiness.

## Final gate

Final build: app SHA-256 `c158662b…68e4`, test executable `a4a643c1…ae04`. Both hashes matched before and after every run. The complete unfiltered CTest was run three times on this unchanged build:

| Run | Result | Failure |
|---|---|---|
| 1 | 63/64, 521.2 s | `hosted_instrument_automation_au` (O10). Passed 3/3 when rerun alone |
| 2 | 63/64, 537.5 s | `surround_xy_device` (O11). Passed 3/3 when rerun alone |
| 3 | **64/64, 539.0 s**, including ASan | None |

The two failures were different suites in different runs. Both are timing or IPC races on code paths this change doesn't touch. Running the gate three times is not a fix; O10 and O11 remain open.

## User state

Every launch used isolated `--data-dir` catalogs and generated fixtures in the session scratchpad. No file under `~/Library/Application Support/SoundPlus` changed during the audit. The only access there was a read-only hash check of the installed model pack. The development bundle in `build/` was rebuilt only while no SoundPlus process was running.
