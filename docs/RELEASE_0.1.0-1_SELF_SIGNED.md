# SoundPlus 0.1.0 (1): self-signed release candidate

Response to [RELEASE_READINESS_a6d8499.md](reviews/RELEASE_READINESS_a6d8499.md). Baseline `e2a59a5`. Route: [self-signed release](MACOS_RELEASE.md#self-signed-release-no-developer-id) (no Apple Developer ID, not notarized).

```text
		✓  Signing     Self-signed identity in its own keychain; Hardened Runtime and timestamp tested
		✓  Packaging   Icon in inventory, plist reference checked, real-bundle CTest, ZIP dry run passes
		✓  Self-signed Pinned-certificate signing, ZIP/DMG, download verification, launch check
		✓  Freeze      626fe68 source-stamped; full CTest gate 74/74, bundle unchanged
		✓  Candidate   Frozen bundle signed, ZIP verified under quarantine, launch check
		✓  Deliver     Release record, register, commit and push
```

## Review findings

| Review gate | Change |
|---|---|
| Packaging rejects the app icon | `Contents/Resources/Icon.icns` is in the release inventory. The main Info.plist must name it, the plug-in editor must name none, and the file must be a complete `icns`. Unknown files are still refused. The new `release_bundle_inventory` CTest checks the real built bundle, so CMake output the unit fixture cannot see is covered. On the real bundle it caught JUCE's empty `CFBundleIconFile` in the editor. |
| Signed distribution | New `self-signed` mode (no Developer ID available). See the release procedure. |
| Source-stamped candidate and full gate | Run on the committed source; see Evidence. |

## Decision

**Ready for invitation-only, self-signed distribution once the owner signs off (UT-REL-05).** The packaging blocker is fixed, and the source-stamped candidate passed the complete gate unchanged. The exact frozen bundle was signed, packaged and re-verified. The candidate is not notarized, and recipients must approve it once with Open Anyway. This is not a production-readiness claim: the listening, physical-device, receiver, clean-account and M09 workflow qualifications below remain open.

## Candidate

| Item | Value |
|---|---|
| Source | `626fe68d49a24e90e9623e8a4af4186f371047e7`, tree `1026b1e92ac03db59bcff5a9f18c8784647f4021` |
| Frozen checkout | Detached worktree `build/candidate-626fe68` (kept for re-verification and approval restaging) |
| Freeze manifest SHA-256 | `55c8531a8d13a98d734eeca0748e2841e7e08c55a9684b09b94329f1d976f103` |
| Frozen executable SHA-256 (pre-signing) | `77ff4ce7e181ed4e2324104c9a188f67f81c8c12efa0402575e3934fcc63d077`, contains `SOUNDPLUS-CANDIDATE:626fe68…` |
| Artifact | `SoundPlus-0.1.0-1-arm64.zip`, 35,501,977 bytes, SHA-256 `41763bfff47eb77510ded96e1e1df79c7ab4a99de285f5ad1d704d236b88bbe1` |
| Certificate | SoundPlus Self-Signed Code Signing, SHA-1 `E273FF76E542F941089F8CD645288EE86A11500B`, SHA-256 `52BB0B4A1A7840C5AF4A2A6542E41FB4C713CA874CF43622554F091239AFD376`, valid to 2036 |
| Corresponding source tar SHA-256 | `896f6148ff4c6e0376e87deb0df808747905ab842416c4b16b8deae7f5fdf98e` |
| Release manifest SHA-256 | `02bf211736996d1fe46ea3ffd34d4a8205503df2fbe6c1755a495c4e9014cda7` (`distributionApproved: false`) |
| Output (private, untracked) | `build/private-release/self-signed-001/`: archive, INSTALL.txt, certificate, source tar, SBOM, manifest |

## Evidence

| Category | Result |
|---|---|
| Automated, release script | `release_packaging_script` 13 tests and `release_bundle_inventory` on the real development bundle: pass |
| Structural packaging | ZIP dry run on the unmodified development bundle, the run that failed in the review: exit 0. Ad hoc Gatekeeper exit 3, as expected |
| Full unchanged gate | `m09_candidate.py` freeze on a clean detached worktree: **74 passed, 0 failed**, none skipped or not run, 544 s. Bundle inventory, dependency trees and source identical before and after |
| Self-signed signing | All six code objects signed by the pinned certificate alone, no Team ID, Hardened Runtime, Apple secure timestamp, expected entitlements. Each designated requirement is `identifier … and certificate root = H"e273ff76…"`. A trial ad hoc re-sign of one helper was refused. ZIP and DMG trials both verified |
| Download verification | Run by the stage and again with `verify-download` against the manifest: SHA match, quarantine applied, strict deep signature, pinned identity verified. Gatekeeper exit 3 (rejected; not notarized), as expected until Open Anyway |
| Native launch (unpacked candidate, isolated `--data-dir`, not quarantined) | App started its audio and AI helpers. The AI helper loads ONNX Runtime under the Hardened Runtime; without the AI exception, dyld refused it (Team ID mismatch), found and fixed before the freeze. Clean shutdown, no processes left |
| Keychain | Signing identity in its own keychain; the user's keychain search list was the same before and after every signing run |

## Open before wider distribution

- UT-REL-05: owner approval of corresponding source, notices and scope. Then restage with `--approval` from the kept frozen worktree.
- UT-REL-01…04, 06: clean-account install with Open Anyway, microphone, third-party plug-ins, upgrade/rollback, optional AI ([register](USER_TEST_REGISTER.md)).
- From the review, unchanged: the M09 workflow acceptance (399 cases), human listening and physical 5.1/DAC/MIDI/controller tests, release-artifact receiver placement in Resolve, and installed vendor qualification.
- Not available on this route: notarization and Gatekeeper acceptance without user approval (requires an Apple Developer ID).
