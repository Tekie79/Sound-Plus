# M12 — Picture reference and spotting

Plan: [POST_PRODUCTION_ROADMAP.md § M12](POST_PRODUCTION_ROADMAP.md#m12--picture-reference-and-spotting). Baseline `678d520`. Evidence: [verification/m12/](verification/m12/).

```text
		✓  Probe     Resolve render API (H.264/ProRes Proxy, preset save/load/delete)
		✓  Model     PictureLink in design, exact sample ↔ picture-frame clock
		✓  Player    AVFoundation window slaved to transport, accessible TC readout
		✓  Proxy     render.proxy bridge op; restores the editor's render settings
		✓  Detect    Cuts + hit onsets → proposals; accept → spots
		✓  UI        Commands: open/render/show, detect, accept/clear, slip ±1 frame
		✓  Verify    Synthetic ground truth, native app checks, receiver render
```

## Implemented

- **Model.**
  - `PictureLink` (path, size/mtime identity, rational fps, first-frame timecode, sync offset) is stored in the design as additive JSON. The picture file is never copied or modified.
  - `SpotProposal` entries are temporary: they live on the session, are never saved, and are never placed automatically.
  - `src/PictureClock.h` maps a picture frame to its first sample at or after the frame boundary, and a sample to the frame containing it, using exact rational arithmetic. Drop-frame timecode labels are produced there too.
- **Inspection** (`src/PictureReference.mm`, ARC):
  - The exact rational frame rate is normalised to the 1001 form for NTSC rates.
  - Size, duration and frame count.
  - QuickTime `tmcd` start frame and drop-frame flag; the empty marker buffer that precedes the real sample is skipped.
- **Player.**
  - A floating "SoundPlus Picture" window (AVPlayerLayer, muted: SoundPlus is the audio authority), slaved to the transport on a 60 Hz message-thread timer.
  - Stopped: frame-exact seek.
  - Playing: drift under 2 frames is trimmed by adjusting the rate (0.95–1.05); larger drift re-seeks.
  - The readout `TC … frame … drift … fr` is accessible.
  - Never touches the audio thread.
- **Proxy.** `render.proxy` on the bridge:
  1. Snapshots the editor's render settings as a temporary preset.
  2. Renders `[markIn, markOut]` as a 960×540 QuickTime (H.264, falling back to ProRes Proxy), with audio.
  3. Polls to completion, then verifies the file exists.
  4. Always deletes the job, restores the preset and deletes it, even on failure.
  
  Proxies are cached per timeline and range under `<data>/picture/`. With a Resolve link and a matching rate, the proxy's timecode aligns it automatically.
- **Detection** (`analysePicture`): hardware decode, a 96×54 sampling grid, a 32-bin luma histogram and mean absolute difference per frame.
  - **Cuts:** a histogram change above an adaptive threshold (median + 8·MAD, at least 0.25) that is a local maximum and *persists*, comparing two frames after with two frames before, so a flash is never a cut. Minimum shot length 6 frames.
  - **Hits:** motion/flash onsets above median + 6·σ (MAD-based), the first frame of the excursion, at least 8 frames apart, away from cuts.
- **UI** (⌘K):
  - Picture: Open video file…
  - Picture: Render proxy from linked Resolve range
  - Picture: Show window / Hide window
  - Picture: Detect cuts and hits
  - Picture: Accept proposals as spots
  - Picture: Clear proposals
  - Picture: Slip picture later / earlier 1 frame
  
  Proposals are drawn as open outlines with dashed guides (cut = tall, hit = short). Accepted proposals become spots: Cut in Cyan, Hit in Yellow, origin "detected".

## Evidence (app `ed659fc0…`, tests `84950e86…`; targeted suites only, by owner's choice)

| Category | Result |
|---|---|
| Automated | `picture_reference` 1 983 checks: inspection at 23.976, 25 and 29.97 DF (rate, frames, timecode, DF flag); detection on a ground-truth reel gives cut precision and recall of 1.0, flashes as hits at their exact frames, no spurious hits from steady motion, and cancellation; pure detector rules; exact clock at 4 rates × 3 sample rates; DF labels; JSON. `resolve_transfer_script` 17 tests (render restores settings, cleans up on failure, refuses bad range or existing file). `resolve_link`, `designer_canvas`, `designer_session`, `designer_view_commands` pass |
| Native UI (isolated data, AX) | Open video → `Picture reel.mov (320x180, 23.976 fps)`, window readout `TC 01:00:00:00 frame 0` from the file's timecode track. Playback: readout advances with drift between −0.07 and +0.48 frame, settling to about 0.0–0.1 frame; Stop parks on an exact frame. Detect → `10 cuts and 10 hits proposed`; Accept → 20 spots at exactly H24 C37 H72 C85 … C469 (ground truth). Slip +1 frame → offset 2 002 samples (exactly one 23.976 frame at 48 kHz) |
| Receiver (throwaway project "SoundPlus M12 QA … 23.976", Resolve Studio 21.1.2.10) | `render.proxy` of frames 0–239: H.264, 4.68 MB, 2.0 s. Render format, job list and preset count unchanged afterwards. The proxy has 240 frames, and detection on it matches the source exactly (H24 … C229). Original project, timeline and page restored |
| Not measured | Picture-on-screen vs audio-out latency (photonic/acoustic sync needs a camera or photodiode; drift above is the internal clock). Restoring a *different* render format (the editor's format was already MOV/H.264). Cut detection against Resolve's own scene-cut list on real trailers (F1 target ≥ 0.9). `DetectSceneCuts` modifies the timeline, so it is not used |

## Open

- [ ] Human check: picture vs sound on a real reel, including audio device output latency (add a user offset if needed).
- [ ] Real-material detector evaluation (3 trailers vs Resolve's scene cuts; tune thresholds).
- [ ] Optional: Vision optical-flow hit score and guide-track audio onsets as extra hit evidence.
- [ ] Picture cache is not covered by the waveform cache quota yet.

## Sync improvements (2026-12-02)

- **Output-latency compensation:** while playing, the picture shows the frame for `position − outputLatencySamples`. The audio service now reports device plus buffer latency, so sight matches what is heard.
- **Proxy staleness:**
  - `timeline.signature` hashes every item (video, audio, subtitle) overlapping the proxy range.
  - The proxy cache key includes it, so a changed edit renders a new proxy instead of reusing a stale one.
  - ⌘K "Picture: Check proxy matches the Resolve edit" compares the attached proxy's signature with the current edit.
- **Evidence:** a unit test that the signature changes when an item moves; a receiver test that it is stable, then changes after a real edit in Resolve; `picture_reference` passes.
