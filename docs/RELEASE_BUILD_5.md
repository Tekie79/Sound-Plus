# SoundPlus 0.2.0 · macOS build 5 qualification

Baseline `95045be` on `feature/filmmaker-workstation` · [Prior review](RELEASE_PREP_QA.md)

```text
		✓  Review      Check the branch and running app
		✓  Prepare     Isolate the candidate and verify numbering
		✓  Build       Compile the arm64 Release app and tests
		✓  Test        Run native UI and playback checks
		✓  Qualify     Verify the full suite and package
		✓  Deliver     Record release evidence and push fixes
```

## Decision on 15 December 2026

**Private QA candidate available. Hold public distribution.** The ZIP uses the project’s pinned self-signed identity. Both quarantined archive checks returned Gatekeeper exit 3. No usable Developer ID Application identity was available. No notarization, trust change, installation, distribution approval, external upload of the package or live catalog upgrade took place. The [macOS procedure](MACOS_RELEASE.md) and [M09 program](acceptance/M09_PROGRAM.md) govern promotion.

| Identifier | Value |
|---|---|
| Frozen source | `d294ab31f39800b6b0453e09a9ae8acb778fc73d` on `feature/filmmaker-workstation` |
| [Freeze manifest](verification/build-5/evidence/candidate.json) SHA-256 | `8f7461e8cbfd5fe8fbde436401a898092da5e0e7d9b7a4fdaeaf8e2709095a48` |
| Main executable before signing | `9884304005122f95f87509fe58ec6c92822e1046ff91ee3219056c30ab4f5bec` |
| Main executable after signing | `4b58a384cd12586f39a29db9b9183e293bf02dd0241b052e0c62b41e73d5fdcf` |
| ZIP SHA-256 | `7dc03b3a8c0208261d165a21444ef43e4dd141801f602309637a3ab1c8bf9155` |
| Local archive | `build/private-release/soundplus-0.2.0-5/SoundPlus-0.2.0-5-arm64.zip` |
| Environment | Apple Silicon, macOS 26.7.3, SDK 27.2, Apple Clang 21, Release arm64. Deployment targets are macOS 12.0 for the main app and 13.3 for the optional AI helper. Only this host was tested. |

The candidate script now accepts a build number from 1 through 9999 and checks it against the bundle throughout qualification. Earlier manifests default to build 1. No application source changed after the freeze. The [signing manifest](verification/build-5/evidence/manifest.json) binds the QA ZIP to that exact build.

## Verification by layer

These checks overlap. Each count describes its own test method.

| Check | Result and boundary |
|---|---|
| [Release CTest](verification/build-5/evidence/ctest.txt) | 74/74 passed, 0 failures, 0 CTest skips in 531.24 s. Includes AddressSanitizer for advanced effects. The freeze checked unchanged dependencies, source and bundle. Python discovery separately passed 48/48. Installed vendor automation defaults to a no-op and was explicitly run below. |
| [Menus](verification/build-5/menus.json) | Opened File, Edit, View, Track, Transport, Effects and Picture in a separate running copy. Edit → Stretch Clip revealed the inspector. Direct macOS accessibility value entry returned −25200. Desktop capture was unavailable. Full assistive-technology and mouse operation remain open. |
| [JUCE component checks](verification/build-5/ui-checks.txt) | 42/42 passed using a separate local driver linked to the Release objects. Checked repeated filter targets, numeric stretch, undo/redo, parked-sample resume in Edit, Perform, Deliver, MP3 preview, workspace checkmarks and the MIDI track command. The first windowless test driver lacked an accessibility peer. Reruns with a JUCE peer used the component’s own value interface. |
| [PCM](verification/build-5/pcm.json) | Independent FFmpeg decode at 48 kHz. A generated 10 s tone became 720,000 frames at 150% and 600,000 at 125%. Reset gave 480,000 frames with zero maximum sample difference. Pitch stayed within 0.001 Hz of 220 Hz on this fixture. |
| [Device transport](verification/build-5/transport.json) | MacBook Pro speakers at 48 kHz and 512 frames. Zero new underruns and zero timecoded capture error. For 228 measured edits the median input-to-callback time was 46.14 ms, p95 was 54.45 ms and maximum was 59.04 ms under concurrent search/index work. This measures callback timing. Human listening and acoustic latency are open. |
| [MIDI](verification/build-5/evidence/midi-log.txt) | 1,049 sequencing/sampler checks and 8,910 instrument checks passed. [Virtual CoreMIDI results](verification/build-5/evidence/midi.json) show 0 underruns across 18 buffer-aware runs and 1 in the 18 legacy fixed-buffer comparisons. The source pool and session tests each logged JUCE CoreMIDI line 372 status `ffffffce` on disconnect. Those tests remove a virtual source and passed trigger and mapping checks. Recheck on physical hardware. |
| [Packaged app](verification/build-5/evidence/signed-effects.json) | Launched the extracted signed app twice with AI off, generated designs and separate catalogs. Stereo and 16-channel internal buses took 451 and 452 gesture inputs respectively over the built-in 13 s scenarios. The graph and helper stayed stable with zero underruns. Both used a stereo device. |
| [Packaged helpers](verification/build-5/evidence/signed-checks.json) | 6/6 suites passed against the extracted bundle. View commands, playback/search, designer transport, designer workflow, audio recovery and installed automation. The crash, watchdog and reconnect scenarios preserved the session recipe, saved design and 960,000-frame finalized file. OldSkoolVerb 2.14, LV50A 1.0.0 and AUDelay 1.6.0 passed all six mono/stereo parameter scheduling comparisons with zero maximum sample error against direct scheduling. Vendor editor and wider compatibility coverage remain open. |
| [ZIP verification](verification/build-5/evidence/archive.json) | Verified secure timestamps, hardened runtime, entitlements, pinned signatures, strict nested codesign and all 29 extracted file hashes after tests. All [536 archived source files](verification/build-5/evidence/source-check.json) matched the checkout. A [CycloneDX SBOM](verification/build-5/evidence/sbom.cdx.json) accompanies the private package. Legal and vulnerability review remain open. |

### Visual evidence

JUCE component snapshots captured during the checks show the [inspector at 125%](verification/build-5/Stretch-125.png), [edge stretch preview](verification/build-5/stretch-preview.png), [moving fades](verification/build-5/moving-fades.png), [Edit playhead and insert controls](verification/build-5/Edit-workspace.png), [automation picker](verification/build-5/LowPass.png) and [MIDI import](verification/build-5/imported-score.png). Individual snapshots can precede background waveform generation. These are component renders from generated fixtures.

## Release gates and recovery

The [candidate-bound acceptance register](verification/build-5/run.json) and [identity](verification/build-5/run.identity.json) validated with **2 pass, 1 fail, 5 partial, 1 blocked and 390 unrun** across 399 cases. Only M09-11 (helper failure) and M09-13 (full gate) have complete evidence here. M09-05 failed local Gatekeeper assessment and M09-04 is blocked on public signing. The five partial observations cover clean bootstrap, licensing, signing, device input and offline use. No waivers or release-owner decisions were inferred from automation.

1. Release owner and packaging QA must confirm the distribution scope, corresponding source, licenses, security review and approved identity. Sign the exact candidate for the public channel, notarize and staple as applicable. Reverify the resulting artifact on a clean account with quarantine, install, upgrade, relocation and rollback. Requalify any changed candidate.
2. Audio QA must listen for interruptions across pause, seek, end-of-clip and workspace switches, then verify microphone/controller reconnection, MIDI-to-DAC latency, calibrated 5.1 mapping, outputs and an extended session on supported hardware. The measured short runs cannot rule out audible crackles.
3. Accessibility and workflow QA must recheck macOS slider entry and native pointer interactions, plug-in editors and the external tester journey. Complete applicable P0/P1 cases including real provider consent and billing with an authorized account. A Resolve operator must import, place, save, quit, reopen and verify online channel identities in the receiving app. No provider transaction or receiving-app acceptance is claimed.
4. Before rollout, preserve the latest session, complete catalog and sidecars, preferences, journals, sources, IRs, takes and outputs. Rehearse on a copy. Stop promotion on any wrong binding, missing media, invalid signature, corrupt save, false finalized output or repeatable playback interruption. Preserve new work and restore a compatible prior app against a separate pre-upgrade catalog copy. Never overwrite the current catalog with an older snapshot.

The original 0.2.0 (4) app remained open. All 29 prior bundle hashes matched. The live catalog and unsaved session were excluded from tests, so save/reopen of that session remains unverified. The existing edits in `E2E_AUDIT_REPORT.md` and `FILMMAKER_REVIEW_CHECKLIST.md` kept their original working-copy hashes. Four legacy JUCE parameter-ID call sites still emit deprecation warnings. Preserve parameter identity when migrating them.

## Execution log

- Build 4 is running from build/edit-transport. Keep it open and use a clean separate checkout and catalog. Retain the two pre-existing document edits. Both the local and remote branches initially pointed to 95045be. The M09 tooling originally pinned build 1.

- 48/48 Python checks passed including build-number validation. Created clean detached checkout build/rc5 at d294ab31f39800b6b0453e09a9ae8acb778fc73d with local copies of JUCE 8.0.6 and ONNX Runtime 1.22.1. Build 4 remains open on its original path.

- Initial build 5 completed 725 Ninja actions on Apple Silicon macOS 26.7.3 with SDK 27.2. The candidate freezer validated the bundle inventory and source marker and started all 74 registered tests. Main SHA-256 9884304005122f95f87509fe58ec6c92822e1046ff91ee3219056c30ab4f5bec. The safety suite including stretch reset passed on this build.

- The isolated app exposed all seven top-level menus. The JUCE component run passed 42/42 checks covering automation parameter selection, stretch controls, undo and redo, transport and MP3 resume. Independent 48 kHz PCM measurements confirmed the frame counts and a sample-exact reset. Direct macOS Accessibility slider entry failed at the OS interface, so numeric edits used JUCE’s own accessibility interface.

- All 74 CTest entries passed on the frozen build in 531.24 seconds, including the ASan test. The signed ZIP round trip, strict signature verification and separate mono/stereo scheduling checks passed for OldSkoolVerb, LV50A and AUDelay. Gatekeeper rejected this self-signed candidate with exit 3. Public distribution remains on hold.

- The source push to origin/feature/filmmaker-workstation was independently verified at d294ab3. The extracted executable passed both native effects workloads. Six post-package suites passed and all 29 extracted files still match the signing inventory. Verified the retained 399-case registry and attachments.

- Validated all 25 report links, the frozen manifest and the release register. Rechecked 48/48 Python tests and the original bundle and document hashes. The six tasks cover local preparation, testing, evidence and the source push. Approval for external release is still pending.
