# SoundPlus improvement plan (post-E2E audit)

Baseline `dc36f6b` on `feature/m08-1-acoustic-m09-prep`. Inputs: [E2E audit report](E2E_AUDIT_REPORT.md) (findings F1–F3 fixed, O1–O11 open, spec gaps), Theme/UI source survey 2026-12-01. Status: **P0–P4 implemented; P5 not started (needs mockup approval); P6 owner-led.** Item-by-item status, deviations and evidence: [IMPROVEMENT_CHECKLIST.md](IMPROVEMENT_CHECKLIST.md).

```text
		✓  P0  Gate      Stabilize the qualification gate
		✓  P1  Safety    Protect catalog, designs and imports
		✓  P2  UX        Fix confusing states and accessibility
		✓  P3  Themes    Token theme system, current Dark stays default
		✓  P4  Spec      Close Core V1 functional gaps
		○  P5  Design    Blocked: needs approved mockups first
		○  P6  Release   Blocked: owner sessions, Developer ID
```

## Sequencing rule

The M09 run binds every observation to a frozen source and bundle digest. Any source change after a freeze invalidates that candidate's evidence. Therefore: **land P0–P4 (and P5 if approved) first, freeze one new candidate, then run the 399 cases once.** Do not start M09 operator sessions on `dc36f6b`.

Each phase lands as reviewable commits, with focused regressions and a full unfiltered CTest on the unchanged final build of that phase. Evidence categories stay separate (automated, native UI, PCM, listening, physical, receiver).

---

## P0 — Stabilize the gate (S, ~2–3 days)

| ID | Change | Where | Verification |
|---|---|---|---|
| O10 | Fix the race where a hosted instrument borrows a live-insert endpoint that is already closing. Refuse a borrow once close has begun. Make the test wait on a "closed" state instead of a timing assumption. | src/HostedRack.cpp, src/LiveInsertSession.cpp, tests/HostedInstrumentAutomationTests.cpp | Run the suite 50× in a loop with 0 failures; also run it under ASan |
| O11 | Replace the fixed 105 ms window in "Stop closes retained paired motion" with a deadline poll (e.g. ≤2 s) against the actual state. | tests/SurroundMotionTests.inc | 50× loop with 0 failures |
| O8 | Register `test_resolve_transfer.py`, `test_release_macos.py` and `test_m09_acceptance.py` in CTest using `Python3_EXECUTABLE`. | CMakeLists.txt | `ctest -N` lists them; the full run passes |
| O1 | The M09 prep reopen command points at a model pack that lacks `text_model_quantized.onnx`. Either repair the pack or check model-pack completeness at startup and in the command, reporting the missing file by name. | src/ModelPack.cpp, docs/M09_CHECKLIST.md | Running the reopen command gives a working AI search; a missing file produces a named error |

**Exit:** 3 consecutive full unfiltered CTest runs pass 100% on one unchanged build.

## P1 — Data safety (M, ~1 week)

| ID | Change | Where | Verification |
|---|---|---|---|
| O2 / PRJ-04 | Before any `user_version` migration, use SQLite's backup API to write `library.sqlite.v{N}.bak` next to the catalog. Abort the migration if the backup fails. Keep the last 3 backups. Add a "Restore catalog backup…" command that requires confirmation. | src/Catalog.cpp:171–341 | Test: migrate a v6 fixture → a backup exists and is byte-equal to the original; with injected backup failure the catalog stays v6 and unchanged |
| O3 | Use `fcntl(F_FULLFSYNC)` (falling back to `fsync`) in one shared helper. Set `PRAGMA fullfsync=ON; checkpoint_fullfsync=ON` on the catalog connection. | DesignModel.cpp:1477, DesignRecovery.cpp, InputRecording.cpp, MidiInput.cpp, SfxGeneration.cpp, Catalog.cpp | Unit test for the helper; benchmark that save latency stays within budget (record before and after) |
| O4 | A background job scans each imported PCM asset for NaN/Inf samples and stores the result in the catalog. If any are found, mark the asset Failed with "Contains invalid samples". Never read audio on the RT thread; respect the 100k-file benchmark budget by running the scan in a low-priority job after import. | src/LibraryService.cpp, src/Catalog.cpp | Fixture: NaN WAV shows Failed; 100k benchmark re-measured |
| O5 | When saving over a damaged design: ask "Replace damaged file?", move the damaged file to `name.damaged-<UTC>.spdesign`, then write the new file. Never delete the damaged copy. | src/DesignModel.cpp, src/DesignSession.cpp | Test: a corrupt target ends with the new file saved and the damaged copy preserved byte-exact |
| O9 | Change catalog SQL from string literals to bound parameters. | src/Catalog.cpp, CatalogMetadata.inc, CatalogCollections.inc | Existing catalog tests plus FTS fuzz corpus re-run |

## P2 — UX fixes and accessibility (M, ~1 week)

| ID | Change | Where | Verification |
|---|---|---|---|
| O6 | Status banners get a lifetime and severity. Info banners clear after 6 s or on the next user action; errors stay until dismissed. "Audio process restarted" is info. | src/AudioIPC.cpp:672, LibraryView.cpp | Native UI: kill the audio helper → the banner appears, then clears |
| O7a | Show the channel badge only for decodable assets; 0 channels → "—" with tooltip "Unknown layout". | src/LibraryView.cpp | Unit test on the formatter; AX tree check |
| O7b | Remove duplicate AX rows. Implement `setValue` on sliders and `select` on list rows through JUCE accessibility handlers so VoiceOver and automation work. | LibraryView.cpp, UIComponents.h | JXA script sets the volume slider and selects a row; a VoiceOver session (human) is recorded separately |
| New | **Failed-files triage**: a "Needs attention (n)" filter chip in Library, grouping by reason (Incomplete audio, Invalid samples, Unreadable, Offline). Actions: Reveal in Finder, Rescan, Remove from catalog (the source file is never touched). | LibraryView.cpp, LibraryService.cpp | Native UI with the adversarial fixture set |
| New | **Import summary** toast after a scan: "1,204 ready · 3 need attention · 12 skipped (system files)", with a link to the triage filter. | LibraryView.cpp | Native UI |
| New | **Second-instance message** names the catalog folder and offers "Show open window". The new process activates the existing one through a local socket or NSDistributedNotification. | src/Main.cpp | Launch through the `/tmp` alias → the existing window comes forward |

## P3 — Theme system (M–L, ~1.5–2 weeks)

### What exists today

- `src/Theme.h`: 11 colour tokens (background, surface, raised, line, text, muted, accent, plus 4 button inks), one dark and one light palette, and a `lightAppearance` bool.
- `Workstation::applyAppearance` (src/Workstation.h:606) re-themes live components by matching each colour against the *previous* palette's literal RGB values, then swaps in the new palette's value at the same index. The choice is stored in the `lightAppearance` preference.
- 41 hard-coded colour literals in 8 files bypass the tokens. These include meter clip red `#ef7274`, warning amber `#ffc384`, clip colours `#ff8866` and `#8ae1ce`, selected-track fills, and the 6 track colours in DesignControls.h:164.

### Measured problem (WCAG contrast against `surface`)

| Colour | Dark | Light |
|---|---|---|
| text | 15.3 | 10.6 |
| muted | 6.2 | 6.0 |
| accent | 7.7 | 6.2 |
| disabled | 3.6 | 3.3 |
| meter clip red `#ef7274` (hard-coded) | 6.2 | **1.9** |
| warning amber `#ffc384` (hard-coded) | 11.4 | **1.06** |
| clip highlight `#8ae1ce` (hard-coded) | 11.7 | **1.03** |

In Light, clip and warning indicators are effectively invisible. That is a defect in the existing Light appearance, and the reason tokenization comes before new themes.

### Design

1. **Semantic tokens.** Keep the 11 existing tokens with unchanged names and Dark values, so the current look is byte-identical. Add:
   - status: `success`, `warning`, `danger`, `info`
   - metering: `meterNormal`, `meterHot`, `meterClip`
   - waveform: `waveform`, `waveformSelected`, `selectionFill`, `trackSelectedFill`
   - `trackPalette[6]`
   - `focusRing`

   Move every one of the 41 literals onto a token. A test greps `src/` and fails if a new colour literal appears outside `Theme.h`.
2. **Theme registry.** `struct Theme { id, displayName, isDark, tokens }` in a constexpr table. Built-ins:
   - **Midnight**: today's Dark. Default, values unchanged.
   - **Daylight**: today's Light, with status and meter tokens fixed to ≥3:1.
   - **High Contrast Dark**: text ≥7:1, non-text ≥4.5:1, 2 px focus ring, solid borders.
   - **Graphite**: neutral 18 % grey for grading suites. Low saturation, so it doesn't tint the user's judgement of picture next to Resolve.
   - **Match macOS**: follows the system Dark/Light setting, choosing Midnight or Daylight.
3. **Re-theming by binding, not RGB matching.** Today a colour that appears in two palettes can be remapped wrongly. Add `ui::bind(component, colourId, Token)`: theme changes iterate over the bindings. Keep the RGB remap as a fallback until every call site is migrated, then delete it.
4. **Preferences.** Add a `theme` string. On first run, read the legacy `lightAppearance` bool (false → Midnight, true → Daylight). Keep writing `lightAppearance` for one release so older builds still open with the right appearance. Theme is UI-only and is never stored in designs, takes, packages or receipts.
5. **Extra appearance options.**
   - Accent override, 6 choices, contrast-checked against the active theme.
   - Density: Comfortable (current `control = 32`, `gap = 8`) or Compact (`control = 26`, `gap = 6`).
   - Text size: 100 / 115 / 130 %.
   
   All are message-thread only and never read by audio or catalog services, as `Theme.h` already requires.
6. **Settings UI.** The "Appearance" section becomes a swatch grid: each card is a mini Library row with a waveform, meter and button in that theme. Below it are the Accent, Density, Text size and "Match macOS" rows. Changes preview live; there's no Apply button.
7. **Invariants that must hold in every theme:**
   - Fade triangles follow the upper endpoints of their curves with a subtle two-tone accent at 10 logical points.
   - Lucide icons re-tint from tokens; the SVGs are unchanged.
   - The selected-state shape cue (`selectedMark`) stays.
   - The automation lane keeps one lane and the Volume default.
   - Edit panner and Perform pads stay visually distinct.

### Verification

- Automated contrast test over every theme × token pair: text ≥4.5, muted ≥4.5, non-text indicators ≥3, High Contrast ≥7.
- Midnight golden test: rendered offscreen snapshots of the 4 workspaces are pixel-equal to `dc36f6b`.
- Preference migration test.
- No-literal lint test.
- Native UI: switch through all themes with Library, Edit, Perform and Deliver open, with no restart and no stale colours.
- A human visual review is recorded separately.

## P4 — Core V1 functional gaps (L, ~3–4 weeks; scope needs owner sign-off)

| Req | Change | Notes |
|---|---|---|
| EXP-01 | AIFF export, 16/24/32f, alongside WAV | JUCE `AiffAudioFormat`; PCM round-trip test |
| EXP-04 | BWF `bext` with TimeReference = start sample at session rate, plus originator and description | Verify by independent parse; receiver check in Resolve (P6) |
| LIB-08 | Back up and restore tags, ratings, collections and UCS as a versioned JSON bundle. Import matches assets by source identity and never relinks silently. | Round-trip test; a missing source is reported, not reassigned |
| Cache | User-set cache quota with LRU eviction of derived data only (waveforms, embeddings, previews). Never evicts source media or takes. | Eviction test, and a check that sources are unchanged |
| SMP-02 | Weighted pool selection plus "no immediate repeat" (window N), seeded for deterministic replay | Distribution test; frozen take replay identical |
| Search | Relevance feedback (thumbs up/down) re-weights the fusion locally; resettable. Stored per catalog and never sent anywhere. | Ranking test with fixture feedback |
| DVR | Publish markers to Resolve via `transfer.py` (timeline markers with name, colour and note) | Python tests plus a real receiver session in P6 |
| CUE | CUE sheet spotting import → markers or regions | Parser fuzz plus fixture tests |
| Deferred | Resolve Workflow-Integration panel | Recommend V1.1; needs a separate packaging and signing path |

## P5 — Optional design refresh "Studio" (L, ~2–3 weeks; only on approval)

An opt-in **Style** setting, Classic (current, default) or Studio, layered on top of P3 themes. It changes look-and-feel geometry and typography, not layout ownership or workflow.

- **Typography:** SF Pro Text for UI and SF Mono for timecode/samples, using tabular numbers in meters and timecode.
- **Surfaces:** 1 px hairline separators instead of filled panels; 6 px radius; an elevation scale of 3 levels.
- **Library:** a denser result row (waveform thumbnail, name, duration, channel badge, tags) with a hover-audition affordance and an inline "Needs attention" icon.
- **Transport and meters:** a consistent header strip across workspaces; peak-hold meters using the `meterHot`/`meterClip` tokens and a numeric peak readout.
- **Empty states:** a short instruction plus a primary action for each workspace (e.g. "Add a folder to start your library").

Before any code, produce clickable mocks of the 4 workspaces for approval, and keep Classic pixel-identical (P3 golden test). It is only worth doing if users report Classic as dense or inconsistent; otherwise ship P3 alone.

## P6 — Release qualification (owner-led)

1. Freeze one candidate after P0–P4 (and P5 if approved) with `scripts/m09_candidate.py`.
2. Run all 399 M09 cases (181 P0 first) against that digest.
3. Run physical and human sessions: listening, 5.1 interface, MIDI controller, Resolve Studio receiver at 24/25/29.97 DF/30 (save, quit, reopen), VoiceOver (UX-05), the 30-minute soak and the 100k benchmark.
4. Developer ID signing, hardened runtime and notarization of the app and all 3 helpers (OPS-05). Then do a clean-machine install test.

## Risks

- **P1 fsync change:** `F_FULLFSYNC` makes saves slower, so measure before shipping.
- **P1 invalid-sample scan:** the scan adds import I/O, so keep it off the critical path.
- **P3 binding migration:** this touches many components; land it workspace by workspace behind the golden test.
- **P4 scope:** these are the largest items and need owner prioritization. Splitting them into V1 and V1.1 is acceptable if it is written down.
- **Evidence churn:** any change after the P6 freeze restarts M09. Batch fixes and do not freeze early.

## Estimate

P0–P3 take about 4–5 engineer-weeks and make the current feature set releasable. P4 adds about 3–4 weeks, and P5 about 2–3 weeks if approved. P6 timing depends on hardware and owner availability.
