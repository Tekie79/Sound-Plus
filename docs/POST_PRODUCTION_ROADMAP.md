# Post-production roadmap: milestones M10–M18

Baseline `26ca948` on `feature/m08-1-acoustic-m09-prep` (clean gate: three consecutive 67/67 runs). This is a **technical plan, not implemented**. It extends the existing native JUCE/C++ app, its helper processes and the Resolve bridge. The goal is faster sound search, organization, editing and design, and tighter work with DaVinci Resolve in post.

```text
		✓  M10  Resolve link    Two-way markers/playhead, OTIO/FCPXML, versioned replace
		○  M11  Captions        Multi-language transcription, sound-event captions, SRT → Resolve
		✓  M12  Picture         Proxy video, timecode-locked preview, cut/hit spotting
		✓  M13  Search AI       Library captions, measured properties, smart collections, voice query
		○  M14  Shot AI         Frame understanding → per-marker sound suggestions, generation fallback
		○  M15  Repair+deliver  Denoise/dialogue isolation, loudness specs, delivery pack, licence report
		✓  M16  Design tools    Impact stacker, Doppler, loop, upmix + stretch/pitch/reverse-reverb/vocoder/tape/shift/ring
		○  M17  Automation      MCP server, natural-language plans, Shortcuts/AppleScript
		○  M18  Team+scale      Shared NAS catalog, Core ML acceleration, 1M-file libraries
```

Order is by value and dependency: M10 is the foundation for M11, M12 and M14. M13, M15 and M16 are independent and can run in parallel with M11 and M12.

---

## Cross-cutting rules (apply to every milestone)

These restate the contracts in [AGENTS.md](../AGENTS.md) that each milestone must keep.

- **Real-time safety.** No parsing, allocation, file or network I/O, model inference or blocking waits in the device callback. New analysis runs in the existing AI helper (`SoundPlusAI`, [src/AIProcess.cpp](../src/AIProcess.cpp)) or a new helper process, with results delivered through the catalog or IPC.
- **Source preservation.** Original media is never moved, rewritten or relinked silently. Any embedding, rename or transcode writes a copy or a sidecar. Changed or missing references fail safely.
- **Privacy and cost.**
  - Cloud calls are opt-in per job, with a consent sheet showing the provider, what is sent (duration, bytes, text only or audio) and an estimated cost from a configurable price table (no hard-coded prices).
  - Keys live in Keychain using the existing `WhenUnlockedThisDeviceOnly` pattern ([src/SfxProvider.mm](../src/SfxProvider.mm)).
  - HTTPS only, no redirects, size caps and cancellation.
  - An outcome that may have been billed but returned no result goes to **Review** and is never re-submitted automatically, matching the SFX generation contract ([src/SfxGeneration.cpp](../src/SfxGeneration.cpp)).
- **Receipts.** Every external action (Resolve mutation, provider call, delivery) writes a durable JSON receipt with inputs, identities (SHA-256, Resolve project/timeline/item ids), outcome and timing, like `transfer-receipts/`.
- **Schema.** Catalog changes go through a `user_version` migration, which now takes an automatic pre-migration backup. Additive tables are preferred.
- **Evidence.** Automated tests, native UI checks, PCM/numeric checks, human listening, physical-device tests and Resolve receiver tests (import, place, save, quit, reopen) are reported separately. A milestone is complete only when its acceptance list passes on an unchanged build with a clean full gate.

### Resolve API reality check

Methods confirmed in the installed **Resolve Studio 21.1.2** by scanning the application binary for symbol strings:

- `CreateSubtitlesFromAudio`, with `AUTO_CAPTION_*` language and line-style constants (`AUTO_CAPTION_LINE_SINGLE/DOUBLE`, `AUTO_CAPTION_SUBTITLE_DEFAULT`)
- `TranscribeAudio`, `DetectSceneCuts`, `ExportCurrentFrameAsStill`
- `GetMarkers`, `AddMarker`, `AddTrack`, `DeleteTrack`, `ImportMedia`, `GetSubtitleProperty`
- Timeline export constants `EXPORT_OTIO`, `EXPORT_FCPXML_1_8/1_9/1_10`, `EXPORT_AAF_*`, `EXPORT_EDL`, `EXPORT_DRT`, `EXPORT_TEXT_CSV/TAB`

The bridge already uses methods that do not appear as plain strings, such as `InsertAudioToCurrentTrackAtPlayhead`, so a missing string is not proof of a missing method. Every milestone therefore starts with a **spike**: a scripted probe against a throwaway Resolve project that records which calls exist and behave as documented. Its output is committed under `docs/verification/<milestone>/resolve-api.json`. External scripting requires Resolve **Studio**. Free Resolve is supported only through timeline-file interchange (M10.3).

---

## M10 — Resolve two-way link and timeline interchange

**Goal:** SoundPlus reads the editor's intent from Resolve (markers, playhead, timeline structure) and returns sound to Resolve in bulk, reliably, and without needing Studio for the file route.

### M10.1 Bridge protocol v2 (long-running and async)
- **Problem:** [resources/resolve/transfer.py](../resources/resolve/transfer.py) runs one request per process with a 30 s timeout in `callResolveTransfer` ([src/WorkspaceTransfer.cpp](../src/WorkspaceTransfer.cpp)). Renders and transcription extraction run longer.
- **Change:** a persistent bridge session process (ResolvePython) speaking line-delimited JSON over stdin/stdout, with request ids, `progress` events, `cancel`, and a heartbeat. It is started on demand and stopped after 60 s idle.
- **Operations:** the existing `probe`, `place` and `markers` operations stay. New ones:
  - **Reads:** `timeline.read`, `markers.read`, `playhead.get`
  - **Writes:** `playhead.set`, `markers.write`
  - **Renders:** `render.audio`
  - **Timeline files:** `timeline.export`, `timeline.import`
  - **Subtitles:** `subtitle.import` (M11)
- **Mutation safety:** mutations keep the current rules (target identity check, verify by read-back, receipt). A timed-out mutation is "inspect before retry", never retried blindly.

### M10.2 Markers and playhead both ways
- **Import markers:** `Timeline.GetMarkers()` → `{frame: {color, duration, note, name, customData}}`. Frames are offsets from the timeline start and are converted with the existing rational/drop-frame math (`timing()`, `timecode_frame()`).
- **Map to SoundPlus:** markers become **Spots**, a new `DesignSpot { id, resolveFrame, timecode, durationFrames, name, note, color, origin: "resolve", resolveMarkerKey }`, stored in the design. They are also mirrored as `DesignMarker` for navigation. The existing 128-marker cap is lifted to 2 048 for Spots.
- **Round-trip identity:** markers SoundPlus writes carry `customData = "soundplus:<spotId>"` (already the case for M04-era markers). Re-import matches by custom data first, then by frame and name. Spots edited in Resolve show "changed in Resolve". Nothing is overwritten silently.
- **Playhead follow (optional toggle):** poll `GetCurrentTimecode()` at 10 Hz on the bridge session, never on the audio thread. When Resolve's playhead moves while SoundPlus is stopped, SoundPlus seeks. A "Send playhead" command calls `SetCurrentTimecode` (spike verifies the name and behaviour).

### M10.3 Timeline-file route (works with free Resolve)
- **Generate:**
  - **FCPXML 1.10:** asset `<asset>` with `src` = file URL and `hasAudio`; `<spine>` gap plus `<asset-clip lane="-n" offset start duration>` with rational time `N/D s` at the timeline rate.
  - **OTIO:** `Timeline → Stack → Track(kind=Audio) → Clip(media_reference=ExternalReference(target_url), source_range)` with rational times.
  
  The writers live in `src/TimelineInterchange.{h,cpp}` with unit tests against the schemas.
- **Import into Resolve:** File ▸ Import ▸ Timeline (manual), or `MediaPool.ImportTimelineFromFile` when scripting is available (spike). The result is a new timeline the editor can compound or copy, so the editor's timeline is never altered.
- **Export from Resolve:** `Timeline.Export(path, EXPORT_OTIO)` lets SoundPlus read clip names, positions and existing audio, for example to avoid placing onto occupied ranges.
- **Use case:** a batch placement of 200 spot sounds lands as one reviewable timeline instead of 200 scripted inserts.

### M10.4 Versioned replace
- **Record each version:** a placement records `{resolveItemId, mediaPoolItemId, sha256, designId, designRevision, outputId}`. A new render of the same design creates `name_v002.wav`; the original output stays.
- **Replace in place:** "Replace in Resolve" imports the new version and swaps the media under the existing timeline item while keeping its position, trims, fades and track. This uses `ReplaceClip` on the MediaPoolItem if the spike confirms it. Otherwise SoundPlus places the new item at the same record frame and track, verifies it, and disables the old item without deleting it.
- **Receipt:** chains the versions.

### Acceptance (M10)
- **Automated:**
  - FCPXML/OTIO writers validate against their schemas.
  - Round-trip: an exported OTIO, read back, gives identical clip frames at 23.976, 24, 25, 29.97 DF and 59.94 DF.
  - Marker identity matching covers moved, renamed and deleted cases.
- **Receiver** (Resolve Studio 21.1.2 and free Resolve for the file route):
  - Import markers, then place 50 sounds by timeline file and 10 by scripting.
  - Save, quit both apps, reopen: every clip is online at the expected frame, and markers keep their custom data.
- **Versioned replace:** position, trims and track are preserved, and the previous version is retained.

**Risks:** `ReplaceClip` and `ImportTimelineFromFile` semantics vary by version, so the spike gates the design. Polling the playhead every 100 ms must not slow Resolve; measure its CPU and back off to 4 Hz if needed.

**Estimate:** 3–4 engineer-weeks.

---

## M11 — Multi-language transcription and SDH captions to Resolve

**Goal:**
1. Take audio from a Resolve timeline range.
2. Transcribe it with **ElevenLabs Speech-to-Text (default)** or another selected provider or agent.
3. Detect non-dialogue sounds and caption them.
4. Merge both into broadcast-style subtitles (SDH: subtitles for the deaf and hard of hearing).
5. Export SRT (plus VTT/TTML).
6. Place them on a Resolve subtitle track, one per language.

```text
Resolve timeline range
  └─ M10 render.audio (WAV 48k, dialogue stem or full mix) ── receipt + SHA-256
      └─ Prepare (helper): VAD, chunking at silences, 16 kHz mono PCM for upload
          ├─ Transcription provider (ElevenLabs default | OpenAI | Deepgram | local Whisper | Resolve native | custom agent)
          │     → normalized Transcript (words, speakers, events, confidence)
          └─ Sound-event detector (local CLAP zero-shot over windows)
                → SoundEvent[] (label, start, end, score)
      └─ Merge + caption composer (style profile per language, frame-snapped)
          └─ Review editor (cues, speakers, events accept/reject, translation)
              └─ Writers: SRT / WebVTT / TTML(IMSC1)
                  └─ M10 subtitle.import → Resolve subtitle track per language, verified by read-back
```

### M11.1 Audio extraction from Resolve
- **Render the range:** `render.audio` on the bridge renders the In–Out range (or whole timeline) audio-only. It uses `Project.SetRenderSettings({SelectAllFrames, MarkIn, MarkOut, TargetDir, CustomName, ExportVideo: False, ExportAudio: True, AudioSampleRate: 48000, AudioBitDepth: 24})`, `SetCurrentRenderFormatAndCodec("wav", …)`, `AddRenderJob`, `StartRendering([jobId])`, then polls `GetRenderJobStatus` and deletes the job. Key names are verified in the spike.
- **Source choice:**
  - **Dialogue stem:** preferred for accuracy. Uses Resolve's per-track render where the spike finds it, otherwise the user solos dialogue tracks first.
  - **Full mix:** used for sound-event detection.
  - **Separate M&E stem:** optional, used to improve sound-event detection.
- **Timing record:** timeline start timecode, frame rate, drop-frame flag, the render range's first frame and the sample rate, all stored with the job. Every caption time is computed from samples and these values, never from wall-clock time.
- **Other sources:** a SoundPlus design mix or a Library file can be used instead, which needs no Resolve.

### M11.2 Preparation (helper process, off the real-time thread)
- **Downmix:** for the selected dialogue channels, and for 5.1 sources a weighted C + 0.5·(L+R) by default. Resampled to 16 kHz with the existing windowed-sinc resampler and sent as `pcm_s16le_16` (raw 16-bit, 16 kHz, mono). ElevenLabs documents this as the low-latency input.
- **Voice detection (VAD):** an energy plus spectral-flux detector in the helper, with Silero VAD (ONNX) optional, splits long programs at silences.
  - Chunks are at most 10 minutes, with 2 s of overlap.
  - At most 3 chunks are uploaded at a time.
  - Retries are per chunk, so a retry never re-bills the whole program.
- **Stitching:** in the overlap, keep each word from the chunk where it sits further from the chunk edge, then reconcile identical words within 120 ms.

### M11.3 Provider abstraction
```cpp
struct TranscriptionRequest { juce::File pcm; double sampleRate; juce::String languageHint;     // "" = auto
                              juce::StringArray secondaryLanguages; bool diarize, audioEvents;
                              int maxSpeakers; juce::StringArray keyTerms; };
struct Word { juce::String text; double start, end; enum Kind { word, event } kind;
              juce::String speaker; float confidence; };                     // confidence in [0,1]
struct Transcript { juce::String language; float languageProbability; std::vector<Word> words;
                    juce::var provenance; };                                  // provider, model, ids, SHA-256
class TranscriptionProvider {
  public:
    virtual Capabilities capabilities() const = 0;   // languages, diarization, events, word timing, translation
    virtual Estimate estimate(const TranscriptionRequest &) const = 0;      // seconds, bytes, cost
    virtual Transcript transcribe(const TranscriptionRequest &, const std::function<bool()> &cancelled) = 0;
};
```
New files: `src/Transcription.{h,cpp}` (model, merge, writers) and `src/TranscriptionProviders.mm` (HTTP providers reusing the libcurl and Keychain code from `SfxProvider.mm`).

**ElevenLabs (default).** Verified against the API reference, 2026-12-01:
- **Request:** `POST https://api.elevenlabs.io/v1/speech-to-text`, header `xi-api-key`, multipart body.
  - `model_id`: a setting defaulting to `scribe_v2`; `scribe_v3` is available. It is never hard-coded in logic, because model names change.
  - `file`: the PCM upload, with `file_format=pcm_s16le_16`.
  - `language_code`: omitted for auto-detect, or ISO-639-1/3. `secondary_language_codes` is sent for mixed-language programs (scribe_v3).
  - `diarize=true`, with `num_speakers` (≤ 32) optional.
  - `tag_audio_events=true`, so non-speech sounds come back as words of `type: "audio_event"`, e.g. "(laughter)", "(footsteps)".
  - `timestamps_granularity=word`.
  - `keyterms` for character and place names. It adds a 20 % surcharge, which the consent sheet shows.
- **Response:** `language_code`, `language_probability`, `words[]` with `text`, `type` (`word|spacing|audio_event`), `start/end` in seconds, `speaker_id` and `logprob`. Confidence is computed as `exp(logprob)`. `transcription_id` and `audio_duration_secs` go into the receipt.
- **Limits:** files under 5 GB and up to 15 hours. SoundPlus's 10-minute chunking stays well inside these.
- **Data residency:** a setting selects the endpoint (`api.eu.residency.elevenlabs.io`, `api.us.elevenlabs.io`). Zero retention (`enable_logging=false`) is offered only when the account supports it (enterprise) and is labelled as such.
- **Not used:**
  - `additional_formats` SRT export: its options could not be confirmed. SoundPlus composes SRT itself from word timings, which also keeps captions frame-accurate and style-consistent.
  - `webhook`: a desktop app cannot receive callbacks; chunked synchronous calls are used instead.

**Other providers:**

| Provider | Route | Notes |
|---|---|---|
| OpenAI | `POST /v1/audio/transcriptions` | Word timestamps depend on the model and response format; verify before enabling. |
| Deepgram | `POST /v1/listen` | `utterances`, `diarize`, `smart_format`; word timestamps. |
| Local Whisper | whisper.cpp with Core ML encoder, in a new `SoundPlusTranscribe` helper | Fully offline, no upload. Model packs are verified by SHA-256 like the CLAP pack. Slower; default for privacy-locked projects. |
| Resolve native | `Timeline.CreateSubtitlesFromAudio({AUTO_CAPTION_KEY…})` | On-device in Resolve Studio; no upload. Produces dialogue subtitles directly in Resolve. SoundPlus then adds sound-event captions as a second track or merges after `TranscribeAudio` (spike). |
| Custom agent | Documented JSON contract over HTTPS or a local socket, or an MCP tool (M17) | Lets a studio plug in its own service. Same consent, receipt and Review rules. |

### M11.4 Sound-event captions (non-dialogue)
- **Two sources, merged:**
  1. Provider audio events (`audio_event` words).
  2. A local detector using the existing CLAP model: audio embeddings on 1.0 s windows with 0.5 s hop, scored zero-shot by cosine similarity against text embeddings of a curated **SDH label vocabulary**. Labels are stored as `resources/captions/sdh-labels.<lang>.json`.
- **Vocabulary:** about 250 labels, each with a display string per language:
  - "[door slams]", "[phone ringing]", "[thunder rumbles]", "[glass shatters]", "[dog barking]", "[gunshot]", "[footsteps approaching]", "[crowd cheering]", "[siren wailing]"
  - music descriptors "♪ tense music ♪", "♪ upbeat music ♪", "♪ music fades ♪"
- **Decision logic (per label):**
  - Each label has a calibrated threshold θ, set on a labelled fixture set with a target precision of 0.85.
  - Hysteresis: on at θ, off at θ − 0.05. Minimum event length 0.4 s; gaps shorter than 0.3 s are merged.
  - Suppress during speech unless the score exceeds θ + 0.08 (salient).
  - De-duplicate against provider events: same family and time overlap (IoU) ≥ 0.3 keeps the earlier start and the more specific label.
  - Rate limit: at most 1 event caption per 2 s, ranked by score × label priority (story-relevant sounds first).
- **Off-screen and speaker sounds:** "[man laughs]" or "[off-screen shouting]" come only from provider events with speaker attribution; CLAP alone does not assert who made a sound.
- **Optional rephrasing:** text only and opt-in. A language model can rewrite events in house style ("[engine revs]" → "[car engine revving]"); it never invents events that were not detected.

### M11.5 Caption composer (merge to broadcast style)
- **Style profiles** (JSON, user-editable): `generic`, `netflix-like`, `bbc-like` and per-language variants. Fields and defaults:
  - `maxCharsPerLine` (42 Latin; 16 Japanese/Chinese full-width), `maxLines` (2)
  - `minDurationMs` (833), `maxDurationMs` (7000), `minGapFrames` (2)
  - `maxCps` (17 or 20)
  - `speakerChangeStyle` (`dash` | `label`), `eventStyle` (`[lowercase]` | `[UPPERCASE]`)
  - `musicGlyph` (`♪`), `italicsForOffscreen`
  - `sdh` (true includes events; false gives dialogue-only)
- **Cue building:**
  1. Group words into sentences using punctuation, pauses over 400 ms and speaker changes.
  2. Split sentences into cues at clause boundaries to satisfy length, duration and reading speed.
  3. Break lines with a cost function that penalises splitting article/noun or preposition/object pairs and unbalanced lines. Per-language rules: no line-initial punctuation for CJK; RTL text is kept in logical order, with direction marks only where needed.
- **Frame snapping:** cue in and out times are converted to timeline frames with exact rational rates (24000/1001 and so on) and drop-frame-aware timecode. In-times snap to the frame at or after the first word; out-times snap to the frame at or after the last word plus 0.2 s, clamped by the next cue minus `minGapFrames`.
- **Merging events:** an event that overlaps dialogue is prefixed onto the cue when it fits ("[door slams] - Who's there?"). Otherwise it gets its own cue, which may shorten the previous dialogue cue but never below `minDurationMs`.
- **Validation:** checks run before export (no overlaps, monotonic order, length and reading-speed limits) and are listed in the editor as warnings, not silently fixed.

### M11.6 Multi-language
- **Source language:** auto-detected per chunk. Mixed-language programs keep a language per word where the provider gives it, and the editor shows language spans.
- **Translation (optional):** target languages are chosen per job.
  - Providers are pluggable: an LLM (for example the Claude API, text only), DeepL or the custom agent.
  - Source cue timing is kept and lines are reflowed per the target profile.
  - Cues that exceed `maxCps` after translation are flagged for condensing, with an optional "condense" pass. Timing is never stretched over shot changes once M12 exists.
- **Outputs:** one SRT, VTT or TTML file per language and variant (dialogue-only and SDH), named `<timeline>_<lang>[_sdh].srt`.

### M11.7 Review editor (Edit workspace, new "Captions" panel)
- **Cue list:**
  - Columns: in, out, duration, cps, text, speaker, language.
  - Waveform strip, with picture once M12 lands.
  - Play cue (Space), nudge in/out by one frame (`,` and `.`), split or merge (`S`, `M`).
  - Speaker rename map ("speaker_0" → "MARIA"), applied everywhere.
- **Confidence:** words with confidence below 0.6 are underlined, and Tab jumps to the next low-confidence word.
- **Event lane:** accept or reject each event. Rejections lower that label's score threshold for this project (stored per project, never globally without consent).
- **Undo:** uses the existing session undo. Caption documents are saved in the design file as an additive JSON section with a version, and edits are autosaved.

### M11.8 Deliver to Resolve
- **Spike first** (21.1.2). Try in order and keep the first that verifies by read-back:
  1. `MediaPool.ImportMedia([srt])`, then `AppendToTimeline([{mediaPoolItem, recordFrame, trackIndex}])` onto a subtitle track created with `Timeline.AddTrack("subtitle")`, named per language with `SetTrackName("subtitle", n, "EN SDH")`.
  2. A timeline-file route carrying captions (FCPXML caption elements), if Resolve imports them.
  3. A guided manual route: SoundPlus writes the SRT, reveals it in Finder and explains File ▸ Import ▸ Subtitle, then verifies by read-back.
- **Read-back:** `GetItemListInTrack("subtitle", n)` gives the cue count plus the first and last cue start frames, which must match the composed SRT within 0 frames. `GetSubtitleProperty` reads cue text where available.
- **Offset rule:** the spike establishes whether Resolve interprets SRT times as relative to the timeline start or as absolute timecode. The writer then emits the matching convention, and the receipt records it.

### Acceptance (M11)
- **Automated:**
  - SRT/VTT/TTML writers produce valid output (sequence numbers, `HH:MM:SS,mmm`, UTF-8, no overlaps).
  - The composer meets every limit of each profile on a 2-hour synthetic transcript.
  - Frame snapping is exact at all supported rates, including drop-frame.
  - Chunk stitching gives no duplicate or lost words on overlapping fixtures.
  - Mocked providers cover the ElevenLabs, OpenAI and Deepgram response shapes, including the `audio_event` type and 422 errors.
- **Accuracy (reported, not asserted as pass/fail of the product):**
  - Word error rate per language on a licensed fixture set: English, Spanish, French, German, Japanese, Arabic, Hindi and one code-switched clip.
  - Sound-event precision and recall per label family on a labelled 60-minute reel. Target precision ≥ 0.85 at recall ≥ 0.6 for the top 50 labels.
- **Receiver:** Resolve Studio 21.1.2 at 23.976, 25 and 29.97 DF, with EN plus one RTL and one CJK language. Import, check placement against the SRT, save, quit, reopen; tracks and cue counts persist.
- **Privacy:**
  - Nothing is uploaded without consent, and cost is estimated beforehand.
  - A cancel during upload leaves a receipt.
  - An ambiguous result after upload goes to Review and is not re-sent.
  - The local Whisper path makes zero network calls (checked by a network-deny test).

**Risks:**
- Subtitle-track API coverage is the main unknown, hence the spike with a manual fallback.
- Sound-event detection with CLAP zero-shot is noisy for rare labels, so calibration and the review lane are required.
- Provider model names change, so they are configurable.
- Dialogue audio is sensitive; local Whisper and Resolve native exist for productions that forbid upload.

**Estimate:** 5–7 engineer-weeks (translation adds 1–2).

---

## M12 — Picture reference and spotting

**Goal:** design against the actual picture without leaving SoundPlus, and get hit points proposed automatically.

- **Proxy:**
  - `render.proxy` (M10.1 bridge) renders the selected range as H.264 or ProRes Proxy at 960 px wide, with burnt-in timecode optional.
  - Cached under `<data>/picture/<timelineId>/<rangeHash>.mov` and covered by the cache quota.
  - Re-rendered only when Resolve reports the range changed: timeline `GetSetting` change stamp, or a clip-list hash from `timeline.read`.
- **Player:**
  - A new `PictureView` component using AVFoundation (`AVPlayerLayer` hosted through JUCE `NSViewComponent`).
  - Slaved to the SoundPlus transport clock: video follows audio, the reverse of the usual arrangement.
  - Drift correction: at most ½-frame error, corrected by `AVPlayer.setRate` micro-adjustment; seeks happen only when stopped.
  - The audio callback never waits on video.
- **Spotting detectors** (helper process, AVFoundation frame decode at reduced size):
  - **Cuts:** `Timeline.DetectSceneCuts` through the bridge where available (Studio, spike). The fallback is local histogram and SSIM difference with adaptive threshold, verified against Resolve's cut list when present.
  - **Motion and impact peaks:** optical-flow magnitude (Vision `VNGenerateOpticalFlowRequest`), plus sudden luminance change (flashes, explosions), plus an audio onset from the guide track. These combine into a "hit" score; peak picking uses a minimum spacing of 8 frames.
  - **Proposals:** shown as dashed markers. The user accepts them, which creates Spots (M10.2) and optional Resolve markers.

**Acceptance:**
- **Sync:** A/V offset ≤ 1 frame over 10 minutes. This is measured with a flash-and-beep fixture and a photodiode-free method (decoded frame index vs audio sample at render).
- **Cut detection:** F1 ≥ 0.9 against Resolve's own scene-cut list on three trailers.
- **Real-time safety:** the device callback is unaffected; underruns are 0 in the existing playback soak with picture running.

**Estimate:** 4–5 engineer-weeks.

---

## M13 — Search intelligence for the library

- **Auto-captions:**
  - A local audio-captioning model (an EnCLAP-style or CLAP-decoder model, ONNX, in the AI helper) writes one sentence per asset. It is stored as derived metadata (`metadata_assets.derived.caption`) and indexed in FTS (full-text search).
  - It runs in the existing background analysis queue with priority below search. Model licence review comes first, and non-commercial weights are excluded.
- **Measured properties:** computed in the AI helper, stored in a new `acoustic_features` table, and exposed as filters (`lufs:<-20`, `attack:hard`, `tail:none`, `loop:yes`). Each takes milliseconds per file:
  - Integrated loudness and loudness range (EBU R128)
  - True peak (4× oversampled)
  - Onset strength and attack time
  - Decay time (−20 dB/−40 dB)
  - Spectral centroid and flatness (tonal versus noise)
  - Loopability: cross-correlation of the head and tail windows plus a seam spectral distance
- **Smart collections:** a saved query plus scope (`collections.kind = 'smart'`, `query TEXT`), evaluated live through the same search path. Automatic per-Resolve-project collections come from transfer receipts.
- **Voice query:** microphone input (the existing input-recording path, isolated capture) → CLAP audio embedding → similarity search. The take is discarded after the query unless the user saves it.
- **Duplicates:**
  - Chromaprint-style fingerprint plus embedding similarity ≥ 0.97, grouped in a "Duplicates" view.
  - Actions: hide duplicates in results, or keep the preferred source.
  - It never deletes files.
- **Metadata write-out:** writes UCS name, description and keywords into **copies** (BWF `bext`, iXML, `LIST/INFO`) or sidecar `.xml` files, with a manifest and SHA-256 receipt.

**Acceptance:**
- Caption search recall improves over filename-only search on a 2 000-file judged query set. The before/after recall@10 is reported.
- Feature extraction is checked numerically against libebur128 reference values (±0.1 LU).
- Duplicates reach precision 1.0 on exact-copy fixtures.

**Estimate:** 4–6 engineer-weeks.

---

## M14 — Shot-aware sound suggestions

- **Frames:** for each Spot, 3 frames (in, middle, out) come from the M12 proxy or `ExportCurrentFrameAsStill`.
- **Understanding:**
  - A local vision-language model (Apple Vision classification plus an on-device VLM in Core ML, chosen after licence review) produces an object, action and setting list per Spot.
  - An optional cloud model is used only with consent; frames are sent and nothing else.
  - Output: `{objects:["car door","rain"], actions:["closing"], setting:"interior night"}`.
- **Query synthesis:**
  - Templates turn the list into 3–5 CLAP text queries and UCS category filters ("VEHICLE DOOR close", "RAIN interior on window").
  - Results are fused with the existing reciprocal-rank fusion, plus local relevance feedback.
  - The panel shows the top 8 per Spot with one-click "place on spot".
- **Generation fallback:** when the best similarity is below a threshold, offer ElevenLabs SFX generation prompted from the synthesized description. It goes through the existing generation pipeline with provenance and Review rules.
- **Batch:** "Suggest for all spots" fills a review table, and accepting rows places them through the M10.3 timeline-file route.

**Acceptance:**
- On 100 labelled spots, a human judge accepts at least one suggestion in the top 8 for ≥ 70 % of spots. This is a human evaluation, reported separately.
- No frames leave the machine unless cloud vision is explicitly enabled.

**Estimate:** 3–4 engineer-weeks after M12.

---

## M15 — Repair, loudness and delivery

- **Repair** (offline renders, never in the real-time path; output is a new take with provenance):
  - Spectral denoise and DeepFilterNet-class dialogue isolation (ONNX, licence-checked)
  - De-click and de-hum (50/60 Hz plus harmonics)
- **Loudness presets:**
  - EBU R128 (−23 LUFS, −1 dBTP)
  - ATSC A/85 (−24 LKFS, −2 dBTP)
  - Streaming dialogue-gated (configurable, e.g. −27 LKFS dialogue)
  - Podcast (−16 LUFS)
  
  Each has a measure → normalize → limit chain plus a compliance report (integrated, short-term max, LRA, true peak). Dialogue-gated measurement uses the M11 dialogue detection.
- **Delivery pack:** one action produces:
  - Stems per spec (DX, MX, FX, M&E) with role mapping and layout from the existing multichannel model
  - The full mix
  - Loudness reports
  - SRT files (M11)
  - A **cue sheet / licence report**: every source used, with vendor, library, licence, generated-sound provenance and in/out timecodes, as CSV and PDF
  - A manifest with SHA-256
  
  Optionally, `render.deliverable` triggers Resolve render presets (`LoadRenderPreset`, spike).

**Acceptance:**
- Loudness is checked numerically against libebur128 and an EBU tech 3341/3342 test signal set: all pass within ±0.1 LU.
- The delivery pack manifest verifies, and stems sum to the mix within −90 dBFS null.

**Estimate:** 4–5 engineer-weeks.

---

## M16 — Design tools

- **Impact stacker:**
  - Onset detection on each layer aligns transients (sub-sample, using parabolic interpolation on the onset function).
  - Per-layer offset, gain and HPF/LPF macros.
  - "Stack variation" re-uses SMP-02 weighted pools.
- **Doppler pass-by:**
  - Source position over time, from the existing automation lane and surround panner model, drives a variable delay line (fractional, Lagrange or Farrow interpolation), distance gain (1/r with near-field clamp), air absorption (distance-dependent shelf) and pan.
  - Rendered offline and auditioned through the existing graph.
- **Ambience loop builder:**
  - Finds the best loop points by maximising cross-correlation and spectral continuity, then applies an equal-power crossfade.
  - Exports a seamless loop plus a long-form bed with randomized pool layers.
- **Stereo→5.1 upmix:** a mid/side and decorrelation (all-pass network) upmixer with centre extraction. LFE is off by default and folds down exactly to the source within tolerance; the existing multichannel identities are kept.

**Acceptance:** numerical tests for each tool:
- Onset alignment ≤ 0.1 ms.
- Doppler frequency shift matches the analytical value within 0.5 %.
- Loop seam has no click (above −60 dB spectral flux spike).
- Upmix fold-down null ≤ −60 dB.

Human listening is reported separately.

**Estimate:** 4 engineer-weeks.

---

## M17 — Automation and AI agents

- **MCP server** (`SoundPlusMCP` helper, stdio and local socket):
  - Tools: `search`, `find_similar`, `get_asset`, `collections.*`, `spots.*`, `place_on_spot`, `render`, `transcribe` (M11), `deliver` (M15).
  - Read-only tools need no confirmation. Mutating tools (place, render, Resolve writes, paid calls) return a **plan** that the user approves in SoundPlus before execution, with the same receipts.
  - Lets Claude or another MCP client run requests like "find five metallic door slams under 2 s and put them on A3 at the markers".
- **In-app command bar:**
  - Natural language goes to a structured plan through a pluggable model, local or Claude API (text only; library metadata may be sent, audio never).
  - The plan is shown as steps with previews; nothing runs without approval.
- **macOS Shortcuts and AppleScript:** App Intents for search, transcribe range, deliver pack, and import markers.

**Acceptance:**
- Every mutating tool requires approval (tested).
- The MCP schema is validated.
- A network-deny test confirms the local-only mode.

**Estimate:** 3 engineer-weeks.

---

## M18 — Team and scale

- **Shared catalog:**
  - The catalog stays a single-writer SQLite on the local machine, because SQLite over SMB/NFS is unsafe.
  - Teams share a **library manifest** on the NAS: an append-only, signed JSON log of assets, metadata, collections and feedback. Each machine imports it into its local catalog.
  - Conflicts resolve by last-writer-wins per field, with a conflict list.
  - Read-only seats are supported.
- **Acceleration:**
  - Run CLAP and captioning on Core ML (ONNX Runtime Core ML execution provider, or a converted `.mlpackage`), with Apple Neural Engine (ANE) where supported.
  - Batch inference; target ≥ 3× faster indexing on M-series chips.
- **Scale:** a 1 000 000-file benchmark (extending the 100 k harness):
  - FTS query p95 under 50 ms
  - AI query p95 under 150 ms
  - Memory bounded with an on-disk ANN (approximate nearest neighbour) index

**Acceptance:** the benchmark harness reports the latency figures above on a defined machine, and the manifest sync passes a conflict-matrix test.

**Estimate:** 5–6 engineer-weeks.

---

## Sequencing and effort

| Order | Milestone | Depends on | Estimate |
|---|---|---|---|
| 1 | M10 Resolve link | — | 3–4 wk |
| 2 | M11 Captions | M10.1, M10.3 (fallback) | 5–7 wk |
| 3 | M13 Search AI | — (parallel) | 4–6 wk |
| 4 | M12 Picture | M10.1 | 4–5 wk |
| 5 | M14 Shot AI | M12, M13 | 3–4 wk |
| 6 | M15 Repair+deliver | M11 (dialogue gate) | 4–5 wk |
| 7 | M16 Design tools | — (parallel) | 4 wk |
| 8 | M17 Automation | M10, M11 | 3 wk |
| 9 | M18 Team+scale | M13 | 5–6 wk |

Total is about 35–44 engineer-weeks; with two parallel tracks, about 6–7 months.

**Release note:** any of these changes after an M09 candidate freeze restarts that acceptance run. Pick the scope of the next release (for example M10 + M11), freeze it, and qualify it once.

## Open decisions for the owner

1. Default transcription provider per project: ElevenLabs (cloud, default), local Whisper (offline) or Resolve native (on-device, Studio).
2. Translation provider and whether translated subtitles ship in V1.
3. Caption style profile default (generic or netflix-like) and house SDH conventions.
4. Licence policy for local models (captioning, VLM, dialogue isolation): commercial-use weights only.
5. Whether the next release targets Resolve Studio only (scripting) or also free Resolve (timeline-file route only).
