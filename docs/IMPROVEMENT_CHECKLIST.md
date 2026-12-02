# Post-audit improvements — checklist

Baseline `dc36f6b`. Plan: [IMPROVEMENT_PLAN.md](IMPROVEMENT_PLAN.md). Audit: [E2E_AUDIT_REPORT.md](E2E_AUDIT_REPORT.md).

```text
		✓  P0  Gate      O10 diagnostics, O11 clock wait, O8 py tests, O1 status
		✓  P1  Safety    Backup+restore, full fsync, NaN scan, damaged save
		✓  P2  UX        Banner expiry, AX label, triage, scan summary, 2nd window
		✓  P3  Themes    4 themes + Match macOS, accent, interface size
		✓  P4  Spec      AIFF, BWF, org backup, cache quota, pools, feedback, markers, CUE
		✓  Verify        3 consecutive 67/67 gates on one build; native checks
```

## P0 — Gate

- [x] **O10:** hosted rack client reports the helper's real failure reason (failed is checked before closing). **Root cause not reproduced**; the next occurrence will name its cause. Not claimed fixed. `src/HostedRack.cpp`
- [x] **O11:** "Stop closes retained paired motion" now waits for the device clock to advance two buffers before Stop, replacing the fixed 105 ms window. `tests/SurroundMotionTests.inc`
- [x] **O8:** `resolve_transfer_script` and `release_packaging_script` registered in CTest with a Python 3.11+ interpreter (system 3.9 lacks `hashlib.file_digest`, which the bridge uses)
- [x] **O1:** an unavailable model shows its cause (e.g. the missing file) on the AI status line; the M09 prep doc carries a correction note for the incomplete `build/semantic/model-pack`

## P1 — Data safety

- [x] **O2/PRJ-04:** consistent `sqlite3_backup` copy `library.sqlite.v<N>.bak` before any migration; upgrade aborts if the backup fails; last 3 kept; copy is self-contained (rollback journal)
- [x] Restore: command palette "Restore catalog backup…" → confirm → quit → restored at next launch before any connection opens; the replaced catalog is kept as `.before-restore-<time>`
- [x] **O3:** `sp::fullSync` (F_FULLFSYNC, fsync fallback) for design save, recording finalization and journal, MIDI checkpoint directory, SFX promotion and AIFF export; catalog `PRAGMA fullfsync` and `checkpoint_fullfsync`. Frequent checkpoints keep plain fsync: in-capture recording checkpoints and the design recovery autosave (full flush there delayed queued Save/Render commands and failed `plugin_live` 5/5)
- [x] **O4:** float audio with NaN/Inf is marked Failed at import ("Contains invalid samples … from frame N"); integer PCM is skipped; files over 512 MB of decoded samples are left to the playback guard
- [x] **O5:** saving over a damaged design succeeds; the damaged bytes are kept as `<name>.damaged-<time>.soundplus` and the last good `.bak` is untouched
- [ ] **O9: deliberately not changed.** `quoted()` doubles single quotes, which is complete escaping for SQLite string literals, and the composed WHERE fragments are reused across several statements. No injection path was found; conversion stays a refactor candidate

## P2 — UX

- [x] **O6:** "Audio process restarted/reconnected" clears after 8 s or on the next audition
- [x] **O7 (label):** a row with 0 channels no longer announces a layout, duration or rate; failed rows announce their error
- [ ] **O7 (structure):** duplicate nested AX rows and AX set-value on sliders are JUCE accessibility-tree changes; **not done**, needs a VoiceOver session
- [x] "Needs attention (n)" button and `status:attention|failed|offline|ready` search token
- [x] Scan-complete summary line (ready, need attention, offline folders)
- [x] Second window: names the catalog folder and brings the owning window to the front (`owner.json` pid)

## P3 — Themes

- [x] Registry with Midnight (original Dark, byte-identical, default), Daylight (original Light with fixed status colours), High Contrast, Graphite, plus Match macOS
- [x] 10 semantic tokens replace 12 hard-coded colour literals (meters, clip states, warnings, separators, selection); document track colours stay fixed user data
- [x] Accent override (6), interface size 100/115/130 %, live theme cards in Settings
- [x] Preference migration from `lightAppearance`; the legacy key is still written
- [x] Automated contrast gate: text ≥4.5 (High Contrast ≥7), muted and accent ≥4.5, status indicators ≥3, all tokens unique per theme × accent

## P4 — Core V1 gaps

- [x] **EXP-01:** "Also export AIFF" publishes a sample-verified 16/24-bit AIFF beside the WAV (opt-in)
- [x] **EXP-04:** "BWF timecode" writes bext TimeReference = render start in output-rate samples (opt-in; defaults unchanged)
- [x] **LIB-08:** Back Up / Restore Organization (collections, references, favorites, tag overrides); strict identity, missing or changed recordings reported, never relinked
- [x] Cache quota: waveform cache limit (Unlimited default, 256 MB, 1 GB, 4 GB), LRU, derived peak files only
- [x] **SMP-02:** per-entry weight (1–10) and pool no-repeat window (policy `pool-weighted-norepeat-v2`, used only when set; v1 pools and frozen takes replay unchanged)
- [x] Relevance feedback: Good/Poor match per search, local table `search_feedback`, worth one top rank in fusion; resettable
- [x] Resolve markers: design markers in the transferred range are added after a verified placement, read back by custom data; a marker failure is recorded in the receipt and never undoes placement
- [x] CUE import: "Import CUE markers…" (INDEX 01, 75 fps, titles; malformed sheets rejected with a line number)
- [ ] Resolve Workflow-Integration panel: deferred to V1.1 (separate packaging/signing path)

## Not done

- [ ] **P5 Studio redesign:** not started. It requires approved mockups first
- [ ] **P6:** owner-led (399 M09 cases on a new frozen candidate, physical/listening/receiver/VoiceOver sessions, Developer ID signing and notarization)

## Verification (build: app `b1a8a5e7…`, tests `c2b93166…`, unchanged across all runs below)

| Evidence | Result |
|---|---|
| Post-audit regression suite (`post_audit_improvements`) | 240 checks pass |
| Full unfiltered CTest (67 tests) | Run 1: 67/67 · Run 2: 67/67 · Run 3: 66/67 (`library_and_audio`) · Run 4: 66/67 (`midi_responsiveness`) |
| Intermittent reruns alone | `library_and_audio` 11/11 pass (failure output not captured; failed at 1.35 s). `midi_responsiveness` 3/3 pass ("Create real owned CoreMIDI source" = device setup) |
| Regression found and fixed during verification | F_FULLFSYNC on recovery autosave failed `plugin_live` 5/5 (delayed queued Save/Render commands); autosave reverted to fsync, then 4 full runs plus reruns passed it |
| Native UI (isolated catalog, AX) | Needs attention (7) matches 7 failed rows; filter shows 7 results; NaN WAV marked Failed; failed row label "audio properties unknown, failed, <error>"; Settings shows 5 theme cards, accent, interface size, cache limit; Midnight → High Contrast → Graphite → Daylight persist; second launch via `/tmp` alias shows "SoundPlus is already open", holds no catalog handle, quits on OK; quit/reopen keeps theme; `integrity_check` ok |
| Not observed natively | Rendered colours (screen capture blocked), alert body text (JUCE alert text is not exposed to AX), window activation of the owner |
| Not run | Real Resolve marker placement (receiver session), AIFF/BWF in a receiving DAW, VoiceOver, listening, physical devices |

**Gate status (superseded, see below):** two intermittents were open on that build.

## Intermittents resolved (build: app `c01e30a2…`, tests `d98cf407…`)

| Test | Root cause | Fix | Evidence |
|---|---|---|---|
| `library_and_audio` | Test race in the F1 regression check: root counters are trigger-maintained and can lead the published result page by one refresh, so the truncated row could still read "pending" | Await the row state in `until` instead of a single read | Failure captured 1/30 ("Truncated WAV reports…"); 40/40 after fix |
| `midi_responsiveness` | macOS MIDIServer idle-exits ~5 s after its last client leaves. A process that connects in the 5.0–5.4 s window gets OSStatus -304, and the refusal lasts for that process (still -304 after 15 s of retries; a fresh process connects). In the gate, `multi_pad_device`'s audio helper was the last client | Tests: a `--midi-probe` child absorbs the first connection (`tests/MidiWarmup.h`) before the test's own client. App: the MIDI service records the status and arming reports "CoreMIDI is unavailable … Use Reconnect Audio", instead of failing silently | Window reproduced on demand (control probe -304); `midi_responsiveness` 3/3 and `midi_sequencing` 2/2 pass when started inside it |
| Full gate | — | — | **Run 1: 67/67 · Run 2: 67/67 · Run 3: 67/67**, unchanged build hashes across all three |


User state: no file under `~/Library/Application Support/SoundPlus` changed. All runs used isolated data under the build tree and the session scratchpad.
