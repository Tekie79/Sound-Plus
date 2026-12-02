# M13 — Search intelligence for the library

Plan: [POST_PRODUCTION_ROADMAP.md § M13](POST_PRODUCTION_ROADMAP.md#m13--search-intelligence-for-the-library). Baseline `42bdd2e`. Open human checks: [USER_TEST_REGISTER.md](USER_TEST_REGISTER.md).

```text
		✓  Measure   Loudness (BS.1770/R128), LRA, true peak, attack, decay, spectrum, loop seam, PCM digest
		✓  Worker    Background measurement pass (QoS background, pauses with indexing/audition)
		✓  Search    Filters lufs/peak/lra/attack/tail/tonal/loop/duplicates + plain-word feature terms
		✓  Captions  Zero-shot source/action descriptors from cached CLAP embeddings (pinned bank)
		✓  Organize  Smart collections (in organization backup), exact-duplicate finder
		✓  Exchange  Tagged copies (bext + INFO + sidecar, PCM-verified); search by voice
		✓  Verify    Reference tests, end-to-end service tests, related suites, native checks
```

## Implemented

- **Measurement** (`src/AcousticFeatures.{h,cpp}`). Streams with bounded memory and measures at most the first 30 minutes (flagged as partial).
  - **Loudness:** integrated loudness per ITU-R BS.1770-4 / EBU R128, with K-weighting for any sample rate, 400 ms blocks and the −70 LUFS / −10 LU gates. Channel weights: surrounds ×1.41, LFE excluded.
  - **Loudness range:** EBU 3342.
  - **True peak:** 4× oversampled, Kaiser-windowed polyphase, 48 taps per phase.
  - **Envelope:** attack is the rise to 90% of the sustained (95th-percentile) envelope level, measured from the start; decay times to −20 and −40 dB.
  - **Spectrum:** centroid and flatness of active frames.
  - **Loop seam:** head/tail spectral similarity multiplied by a level match.
  - **PCM digest:** SHA-256 of 16-bit-quantised PCM plus the format, so it is independent of container and metadata.
- **Classes:**
  - attack: hard ≤ 10 ms, medium ≤ 50 ms, soft above that
  - tail: none ≤ 150 ms, short ≤ 1 s, long above that
  - tonal: flatness < 0.1; noisy: > 0.35
  - loopable: score ≥ 0.9 and length ≥ 1 s
  - silent recordings: no classes
- **Catalog.**
  - An additive `acoustic_features` table, invalidated when the source revision changes. A failed measurement is stored with its error and not retried in a loop.
  - Measurement words and captions join the existing metadata full-text index, so plain search finds "loopable", "hard attack", "no tail", "noisy" and captions.
  - New filters: `lufs:<x`, `lufs:>x`, `peak:<x`, `peak:>x`, `lra:<x`, `attack:hard|medium|soft`, `tail:none|short|long`, `tonal:tonal|mixed|noisy|yes|no`, `loop:yes|no`, `duplicates:exact`. Unknown values match nothing.
  - The details panel's "Measured" group shows loudness and LRA, true peak, attack and tail, character, the caption ("AI, unverified") and the number of exact copies.
  - The fail-safe pattern from earlier is kept: a read-only connection without the table reports no features instead of failing.
- **Worker.** A `LibraryService` feature thread runs at background QoS, pauses for Pause Indexing and during audition, and uses short transactions. It is disabled during capacity benchmarks and by `SOUNDPLUS_NO_FEATURES`.
- **Captions** (`src/AudioDescriptors.{h,cpp}`).
  - The pinned bank `resources/descriptors-v1.json` (42 sources, 34 actions) was built by `scripts/build_descriptor_prototypes.py` with the bundled model's text encoder. It is used only when the model and preprocessing match.
  - A group's top term is chosen only when its aggregate score is ≥ 0.22 and beats the runner-up by ≥ 0.015.
  - The caption combines AI labels with measured words, e.g. "metal impact, hard attack, no tail". "(no clear description)" marks a processed recording without adding search words.
  - Captions need the local AI model and completed analysis, and are labelled as unverified suggestions.
- **Smart collections.** A saved query plus an optional source filter appears under "Smart Collections" in the sidebar and re-runs live. Use "Save Search as Smart Collection…" and "Delete Smart Collection". They are included in the organization backup.
- **Duplicates.** `duplicates:exact` groups identical audio regardless of container or metadata; the details panel shows "Exact copies". Nothing is ever deleted. Near-duplicates by embedding are still open.
- **Tagged copies.** "Export Tagged Copies…" writes `<name>.wav` with bext (description, originator, date) and INFO (INAM, ICMT, IKEY, ISBJ = "Category / Subcategory", IART, ICRD), plus `<name>.xml` with every field and the copy's SHA-256.
  - Every sample is compared with the source; a mismatch deletes the copy and reports it.
  - The copy never overwrites, and the source is only read.
  - JUCE cannot write `IGNR`, hence ISBJ.
- **Search by voice.** "Library: Search by voice (record 4 s)" records a mono 48 kHz sketch after the macOS microphone permission, then runs the existing find-similar search with it as an external reference. It needs the local AI model.

## Evidence (app `f8a7e4d3…`, tests `d5c2584a…`; targeted suites only)

| Category | Result |
|---|---|
| Reference numerics | `acoustic_features` 16 checks: EBU 3341 cases 1, 2, 3 and 5 at −22.99 LUFS (48 and 44.1 kHz, ±0.1); EBU 3342 LRA 10.0 LU; true peak −0.07 dBTP where samples reach −3.01 dBFS; surround ×1.41 and LFE excluded; decay 209 / 438 ms vs theoretical 230 / 460 ms; tonal vs noisy; loop seam; WAV/AIFF digest identity |
| End-to-end (real `LibraryService`, isolated catalog) | `library_intelligence` 35 checks: background pass measures all files; every filter returns exactly the expected files; plain search "loopable" finds feature words; details record; silence has no loudness or classes; smart collection add, list, backup and remove; tagged copy fields embedded, PCM identical, source hash unchanged, sidecar SHA, no overwrite; descriptor ranking rules |
| Related suites | 14/14 pass: library_intelligence, acoustic_features, post_audit_improvements, acoustic_metadata, catalog_metadata, library_collections, library_playback_search, library_stability, event_refinement, library_and_audio, library_selection_audition, library_performance_regression, library_semantic_integrity, library_similar_integrity |
| Native UI (isolated data, AX) | Details "Measured" for door slam: `-17.8 LUFS · LRA 0.0 LU`, `0.2 dBTP`, `hard (0 ms) / none (91 ms)`, `noisy`. Search `attack:hard` → 2 results (door slam, aircon room tone) |
| Not verified (registered) | Caption quality on real libraries with the AI model; voice search with a microphone; tagged copies read by other tools; loudness vs a certified meter on real program; background pass on 100k files |

## Open

- [ ] Near-duplicates (embedding similarity ≥ 0.97 plus duration).
- [ ] A generative audio-captioning model (only after a licence review). The current captions are zero-shot labels.
- [ ] Picture cache and features in the cache quota.
