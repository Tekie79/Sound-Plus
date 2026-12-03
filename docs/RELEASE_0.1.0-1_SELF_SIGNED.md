# SoundPlus 0.1.0 (1): self-signed release candidate

Response to [RELEASE_READINESS_a6d8499.md](reviews/RELEASE_READINESS_a6d8499.md). Baseline `e2a59a5`. Route: [self-signed release](MACOS_RELEASE.md#self-signed-release-no-developer-id) (no Apple Developer ID, not notarized).

```text
		✓  Signing     Self-signed identity in its own keychain; Hardened Runtime and timestamp tested
		✓  Packaging   Icon in inventory, plist reference checked, real-bundle CTest, ZIP dry run passes
		✓  Self-signed Pinned-certificate signing, ZIP/DMG, download verification, launch check
		◉  Freeze      Source-stamped candidate with the full CTest gate
		○  Candidate   Sign, package and verify the frozen build; launch check
		○  Deliver     Release record, register, commit and push
```

## Review findings

| Review gate | Change |
|---|---|
| Packaging rejects the app icon | `Contents/Resources/Icon.icns` is in the release inventory. The main Info.plist must name it, the plug-in editor must name none, and the file must be a complete `icns`. Unknown files are still refused. The new `release_bundle_inventory` CTest checks the real built bundle, so CMake output the unit fixture cannot see is covered. On the real bundle it caught JUCE's empty `CFBundleIconFile` in the editor. |
| Signed distribution | New `self-signed` mode (no Developer ID available). See the release procedure. |
| Source-stamped candidate and full gate | Run on the committed source; see Evidence. |

## Evidence

Filled in as the milestones complete.
