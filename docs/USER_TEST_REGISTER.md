# User test register

Checks that automated tests, native UI scripting and throwaway-project receiver runs **cannot** prove. Each needs a person, real material, physical hardware or a specific setup. Keep entries until someone runs them and records the outcome here. Do not mark an item passed on automated evidence.

| ID | Milestone | What to test | Why automation can't prove it | How | Status |
|---|---|---|---|---|---|
| UT-M10-01 | M10 | Import SoundPlus FCPXML and OTIO into **free** DaVinci Resolve (File ▸ Import ▸ Timeline), then save, quit and reopen | Only Resolve Studio is installed; external scripting needs Studio | On a machine with free Resolve, import the files from "Resolve: Export timeline…". Check clip frames, online media, tracks (OTIO) and markers (OTIO) | Open |
| UT-M10-02 | M10 | Follow Resolve playhead on a real design | Native check only covered an empty design (playhead clamps to 0) | Link a design with content, enable Follow, scrub in Resolve. SoundPlus's playhead should follow within a frame while stopped | Open |
| UT-M10-03 | M10 | Editor workflow with real markers (moved, renamed, deleted, with and without custom data) | Merge rules are unit-tested; real editorial habits may differ | Import markers, change them in Resolve, re-import. Check the "changed/removed in Resolve" flags make sense | Open |
| UT-M12-01 | M12 | Picture vs sound sync **as seen and heard** | Measured drift (−0.07…+0.48 frame, settling to about 0.1) is the app's internal clock, not screen vs speaker | Play a real reel with a sync-pop/flash leader through the actual monitors. Judge or measure (camera, photodiode) the offset. If audio-device latency shows, decide on a user offset | Open |
| UT-M12-02 | M12 | Proxy render restores a **different** render format | The editor's format was already MOV/H.264 in the receiver run | In a project whose render settings are e.g. MXF/DNxHR or a custom preset, render a proxy, then check Deliver settings are exactly as before | Open |
| UT-M12-03 | M12 | Cut and hit detection on real footage | Only synthetic ground-truth reels were tested | On three trailers or real reels, compare proposals with Resolve's scene cuts and a human spot list. Target cut F1 ≥ 0.9; note hit usefulness. Tune thresholds | Open |
| UT-M12-04 | M12 | Picture window ergonomics (always-on-top, second display, resize, long sessions) | Not observable via Accessibility; screen capture is blocked | Use it for a real spotting session and note issues | Open |
| UT-M13-01 | M13 | Caption quality ("Sounds like…") on a real library | Captions need the installed AI model and real recordings; only the ranking rules are unit-tested | With the AI model on, index a known SFX library. For about 100 files, rate captions as right, partly right or wrong. Note bad terms to drop or retune (floor 0.22, margin 0.015) | Open |
| UT-M13-02 | M13 | Search by voice | Needs a real microphone and the macOS permission prompt, which scripting can't grant | Run ⌘K "Library: Search by voice", imitate a sound, and judge whether the top results are similar | Open |
| UT-M13-03 | M13 | Tagged copies in other tools | JUCE read-back is verified; third-party readers are not | Open copies in Soundminer/BaseHead, Resolve (Media Pool metadata) and Pro Tools. Check that description, keywords and Subject/category show up | Open |
| UT-M13-04 | M13 | Loudness against a certified meter on real program | Reference tones pass EBU 3341/3342; real mixes were not compared | Measure several mixes in SoundPlus and in a certified meter (e.g. Resolve/Fairlight loudness or Nugen VisLM). Expect ±0.1 LU and ±0.2 dBTP | Open |
| UT-M13-05 | M13 | Background measurement on a large library | Only small fixtures were measured | On about 10–100k files: check CPU and disk load while working, the time to finish, that pausing works, and that auditions aren't disturbed | Open |

## Earlier open qualification (from the E2E audit and M09)

- 399 M09 acceptance cases on a frozen candidate. Physical, listening and receiver sessions. VoiceOver (UX-05). Developer ID signing and notarization. See [E2E_AUDIT_REPORT.md](E2E_AUDIT_REPORT.md) and [IMPROVEMENT_CHECKLIST.md](IMPROVEMENT_CHECKLIST.md).
