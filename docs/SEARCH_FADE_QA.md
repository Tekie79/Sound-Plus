# Search relevance and clip fades · build 6

Baseline `1a85109` on `feature/filmmaker-workstation`. [Previous build](RELEASE_BUILD_5.md)

```text
		✓  Review      Check branch, working files and UI rules
		✓  Search      Reproduce and correct unrelated matches
		✓  Fades       Stabilize both handles during edits
		✓  Verify      Build separately and run regression tests
		✓  Deliver     Record results and push the fixes
```

## Work log

- Keep the existing bundles, catalog and two pre-existing document edits untouched. Check both the filename and AI paths, then exercise the shared fade geometry in the native editors.

- Both regressions failed before the fixes in a generated test library. The old list placed Plan SFZ.wav first and included Rain.wav and Planet wind.wav. With controlled model scores and the revised search, all 9 focused library suites passed. The result now starts with plane.wav, then Plane landing.wav and Airplane cabin.wav. The user catalog was never opened.

- Corrected both fade triangles to use one fixed mirrored shape. They follow the edit from the first pixel up to the far corner. There a thin endpoint cue tracks any remaining movement inside the clip. All 3 focused native suites passed. Reviewed the 2× multitrack image showing both grips aligned at the top.

- Build 6 passed 27/27 selected CTest suites and 48/48 Python checks. The native app tested 12 searches on six generated filenames and 21 sound descriptions on 43 QA recordings. All expected first results and all three short events in long recordings were found. The no-match prompt returned no results. Seven lower-ranked suggestions fell outside the evaluation labels.

- Verified origin/feature/filmmaker-workstation at source commit e459c19 including 3e29dfc. Preserved both working-copy document hashes, all 29 build 4 files and the build 5 ZIP.

## What changed

**Library search · `3e29dfc`**. A keyword could match the relative directory, a token prefix or a catalog field. The optional model then contributed its nearest recordings even with weak scores. Exact priority previously required the extension. The generated regression placed `Plan SFZ.wav` under a folder named `Plane library` and supplied controlled scores. Its old five results included that file, rain and a planet sound, with the intended exact stem fourth. This establishes a reproducible mechanism. The original user's recording and its metadata were never inspected.

- The main Library and compact browser now rank a full filename and a matching stem first. Ordinary filename matching excludes parent directories. Use `path:plane` to include relative paths. Prefix search remains available while typing. The whole-word spelling group for plane includes plurals, airplane and aeroplane. Quoting keeps a literal phrase.
- Single keywords stay focused on names and catalog data, including when combined with duration or channel filters. Choose **Filters → Include related sounds** with the local model ready to expand the search. The visible modifier is `related:yes`. Clear filters removes it. Unmatched multiword descriptions may find unnamed sounds automatically. Find Similar retains its own reference cutoff.
- Text suggestions use a cosine floor of 0.35 for the pinned local model. A trial cutoff relative to the best match removed two useful moments. The fixed floor restored both. This is a heuristic evaluated on a small set of recordings. It can miss faint sounds or return tangential suggestions.
- An initial native search run stalled on a filter-only request. The search worker now reports completion when no model work is needed. A first benchmark attempt also combined initial indexing with a check for reuse. Separate prepare and reopen runs verified both phases.

**Fade handles · `e459c19`**. During the first 20 logical points of travel, the old triangle base moved half as fast as its tip and changed orientation. Both canvases now translate fixed mirrored triangles, use the same bounds for drawing and interaction, and preserve the 10-point size where the clip fits it. At the far corner, a thin marker follows the remaining distance while the triangle stays on the clip. Shift selects OUT at an overlap. The fade law and session format are unchanged.

![Two fade handles aligned with their curves](verification/search-fades/moving-fades.png)

## Verification · 15 December 2026

- Native arm64 Release 0.2.0 (6) at `build/search-fades/SoundPlus_artefacts/Release/SoundPlus.app`. Source `e459c1997ef0a51d25149dd562399adfcb7d83ba`. Main executable SHA-256 `1dea578e34163c805dfddff47d8b40c9e0f8b577d5482e877c77d1b3572663e0`.
- [27 selected CTest suites](verification/search-fades/ctest.txt) passed with zero failures, including 63,418 playback/search checks, 1,855 canvas checks, 7,117 multitrack checks and 1,137 fade checks. Separate Python discovery passed 48/48. JUCE pointer tests covered each of the first 70 pixels in both directions and short back-and-forth edits. The image is a 2× JUCE component capture.
- [Native results](verification/search-fades/native-search.json) include 12/12 query checks with generated filenames. The installed model files were copied and checked against all eight pinned hashes. Both isolated catalogs reopened with headers and embeddings reused. On 43 anonymous recordings with 74 regions, the expected file ranked first for 20/20 positive descriptions, all three five-second target events overlapped a returned range, and the negative query returned zero rows. Seven of 51 returned results fell outside the expected annotation lists. This is an automated label comparison. Human listening remains open.
- This is a local development build with focused verification. The prior full release gate, signing and installation checks do not qualify this binary. No user catalog migration, physical device, vendor editor or receiving-app acceptance was performed. Public distribution remains on hold.
