# SoundPlus

**SoundPlus 0.2.0 · Filmmaker development build for Apple Silicon**

Start in **Library** with a folder, one sound or a video. Try `door mono under 4s wav`, choose **Add to Edit**, then use **Picture** to line it up with a cut. **Tools** opens clip editing, effects and MIDI scoring. **Command-K** searches commands in every workspace.

[Work through a short scene](docs/FILMMAKER_GUIDE.md) · [Original findings](docs/FILMMAKER_REVIEW.md) · [Detailed requirements](docs/FILMMAKER_REQUIREMENTS.md) · [Build and test record](docs/FILMMAKER_BUILD.md)

Choose **Create → Generate SFX** to generate and audition ElevenLabs sound effects. Save a candidate to a Library collection, insert it on an Edit track, or assign it to a Perform pad. A personal Keychain credential and confirmation are required for a paid request. [Generation guide](docs/verification/m01/REPORT.md)

The integrated development branch also includes audio transforms, event refinement, creative effects, automation, live source triggering, portable projects and searchable catalog metadata. [Development handoff](docs/verification/integrated/REPORT.md) · [M09 acceptance program](docs/acceptance/M09_PROGRAM.md)

**Hosted automation and four-pad Perform:** supported VST3/AUv2 effects and Instruments now have Read/Touch curves in the existing single track lane. Perform supports up to four independent pads on one transport, editable overdubs and combined/per-pad printing. See the [milestone report, native evidence, commands and limits](docs/HOSTED_AUTOMATION_MILESTONE_REPORT.md).

A standalone macOS sound library built with C++20, JUCE 8.0.6, CMake and SQLite FTS5. Add existing folders, search filenames or describe a sound, and audition original files or matching regions. No project, account or DAW is needed. Sound-description search runs locally and works offline after installing its optional model.

The product reference is [the architecture and requirements specification](docs/Sound_Design_Workstation_Architecture_and_Requirements.docx). Saved-job recovery now verifies authoritative raw PCM before adopting completed processing. Designer has independent track/master stock and external insert stages, with isolated persistent VST3 and Audio Unit processing. The details panel uses distinct collapsible section cards, one combined stock/plug-in list per track/master, and contextual tools that appear only when an effect is present. See [hosting contract](docs/PLUGIN_HOSTING_CONTRACT.md), [rack UX](docs/INSERT_RACKS_UX.md) and [qualification report](docs/SAVED_JOB_AND_RACKS_REPORT.md).

**Audio Track recording v1:** create an Audio Track in Edit, choose its physical input in Track options, and arm its microphone icon. `R` starts/stops recording; Space finalizes and Escape cancels with a recoverable source prefix. Monitoring starts off. Recordings become normal editable clips; one Undo retains the original WAVs. Microphone/interface recording is separate from Recorded Perform control-event takes. See the [recording contract](docs/AUDIO_INPUT_RECORDING_CONTRACT.md), [multitrack corrections](docs/MULTITRACK_CORRECTIONS_REPORT.md), and [current recording report, build commands and qualification limits](docs/AUDIO_INPUT_RECORDING_REPORT.md).

Current insert ordering, retained native editors and plugin-aware take behavior are defined in the [hosting contract](docs/PLUGIN_HOSTING_CONTRACT.md); earlier workflow sections below document their original increments. [Finite Process](docs/VST3_PROCESSING_CONTRACT.md) remains available independently. VST2/AUv3, physical surround monitoring and receiving-app delivery have separate qualification limits; this recording increment does not qualify them.

**MIDI sequencing and instruments v1:** create a separate MIDI Track, load a referenced sample or an accepted VST3/AUv2 Instrument, then double-click its clip to edit notes/controllers. CoreMIDI Record uses the shared transport; recording arm/monitor reopen off. The native sampler provides polyphony, ADSR, sustain, pitch bend and alternates. MIDI-only designs render and freeze with their instrument/score. See the [timing, persistence and hosting contract](docs/MIDI_INSTRUMENT_CONTRACT.md) and [milestone report, native evidence and exact commands](docs/MIDI_MILESTONE_REPORT.md). Hosted VST3/AUv2 Read and qualified Touch now use the existing single track lane; see the [automation contract](docs/HOSTED_AUTOMATION_CONTRACT.md). Physical-keyboard and human-listening qualification remain open.

**Square Surround in Edit** positions a Mono or Stereo Audio or MIDI Instrument Track on a named 5.1 Side or Rear bus. Open **Track options → Square Surround**, preview and enable XY, then drag the object or record paired Touch motion. Position X/Y and Stereo Spread use the existing automation lane. [Routing and editing contract](docs/SURROUND_XY_CONTRACT.md), [milestone report and native checks](docs/SURROUND_XY_MILESTONE_REPORT.md)

**Production Beta Gate 1** covers motion and take recovery, end-to-end 5.1 output, Resolve persistence, and the current distribution decision. [Qualification report and reproducible checks](docs/PRODUCTION_BETA_GATE_1_REPORT.md)

## Build and launch

Run on an Apple Silicon Mac with Xcode Command Line Tools, Python 3.9+ and internet access for initial dependency downloads. Local AI requires macOS 13.3+. The Library/audition application retains its macOS 12.0 compilation minimum. This branch was checked on macOS 26.7.3. See the [build record](docs/FILMMAKER_BUILD.md) for the precise limits of testing. CMake, Ninja, JUCE and the native ONNX Runtime are installed inside this checkout. No Homebrew packages or administrator install are required. The [macOS release procedure](docs/MACOS_RELEASE.md) covers versioned artifacts, license and notice evidence, signing, notarization, and installation qualification.

Run from the repository root. Save any work and quit the development app before rebuilding it. These commands keep this branch’s bundle separate from the original build.

~~~sh
./scripts/bootstrap.sh
.tools/cmake/data/bin/cmake -S . -B build/filmmaker -G Ninja \
  -DCMAKE_MAKE_PROGRAM="$PWD/.tools/bin/ninja" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
python3 scripts/guard_bundle_closed.py build/filmmaker/SoundPlus_artefacts/Release/SoundPlus.app &&
  .tools/cmake/data/bin/cmake --build build/filmmaker --parallel 6
~~~

To try the build with a separate catalog, interface preferences and autosave directory, use the command below. Launching the app directly uses the normal SoundPlus profile. Choose a dedicated output folder in Deliver for preview renders.

~~~sh
open -n "$PWD/build/filmmaker/SoundPlus_artefacts/Release/SoundPlus.app" --args \
  --data-dir "$HOME/Library/Application Support/SoundPlus Filmmaker Preview"
~~~

The app bundles the audio, AI, processing and isolated GUI editor helpers and native runtime library. Python runs build and test tools. Distribution signing and notarization remain open.

Click **Install AI Model → Download verified CLAP model** in the app (about 163 MB). Alternatively install the identical pinned pack from the checkout:

```sh
python3 scripts/install_model.py
```

The pack is verified by SHA-256 and reused at `~/Library/Application Support/SoundPlus/Models/clap-htsat-unfused-q8-c28f2883575e`. For an offline installation choose **Import offline model folder**, or run:

```sh
python3 scripts/install_model.py --from-pack /absolute/path/to/verified-model-pack
```

The offline folder must contain the eight files listed in `resources/clap-model.json`; importing a custom manifest cannot replace the app's pinned checksums. An optional `--model-dir /absolute/path/to/pack` selects a separate pack for isolated tests. `--disable-ai` runs just the Library and audition workflow.

The normal catalog is `~/Library/Application Support/SoundPlus/library.sqlite`. Keep it on local storage. For an isolated test catalog or scripted folder import:

```sh
soundplus_manual_catalog=$(mktemp -d "${TMPDIR%/}/soundplus-manual.XXXXXX")
open -n "$PWD/build/filmmaker/SoundPlus_artefacts/Release/SoundPlus.app" --args \
  --data-dir "$soundplus_manual_catalog" \
  --add-folder "/absolute/path/to/sound-effects"
```

Only one app window may write a given catalog. Different test catalogs can run independently. Prefer a temporary catalog for scripted checks: macOS privacy controls can block direct catalog access under Documents. Use **Add Folder** to grant access to your chosen sound folders.

## Process a sound with a VST3 effect

Opening Process automatically reconciles the standard system/user VST3 folders and remembered custom locations in the background. Unchanged cached effects are not loaded again. The chooser groups effects by plugin-reported type; search matches name, vendor and category. Audio Units and VST2 are not hosted in this pass; unsupported formats are never labeled available.


1. Select a Library recording/range and click **Process selected source/range with Plug-in** (the processing icon). In Designer, first Render Design/Take, then use **Process finalized output with Plug-in** beside the completed-output controls. Raw source and rendered mix are separate inputs.
2. Review the physical input numbers and ordered roles, then **Prepare input**. Unknown layouts need an explicit interpretation. Wider files need an explicit <=16 subset or all-channel Mono mean.
3. **Scan** the standard VST3 folders or **Choose VST3 folder**. The registry and custom locations persist. Unchanged candidates are reused; quarantined failures require **Retry quarantined**. SoundPlus does not install effects.
4. Choose a compatible effect. Edit its generic normalized parameters, bypass/reset and finite tail. **Preview** runs the plugin once; changed parameters/input require a new run. Changing normalization after Ready derives a new representation from that completed PCM without rerunning the plugin.
5. **Play/Stop** or **Space** controls this panel’s audition; text/numeric editors keep normal text input. **Compare Original/Processed** uses the existing audio transport, restarting each aligned artifact at frame zero. The processed duration includes the explicit tail. Cancel Processing is separate from Stop Audition. A failed/cancelled delivery reverifies the completed PCM and keeps it available for audition/retry; no new plugin pass is required. **Create Copy** promotes those samples without rerunning the effect; optional split files share the same master.
6. **Add to Library**, **Print to Design** or drag the finalized WAV. **Save job / Open job** recall the input/state/receipt separately from stock designs and takes. A valid completed sound remains usable if its plugin is later missing.

Only tested macOS arm64 effects/layouts are qualified. No vendor VST3 was found in the checked installed locations; the retained tests use owned fixture effects. Pinned JUCE's VST3 adapter cannot negotiate untyped discrete buses: those are explicitly unavailable, with no silent surround substitution. See the compatibility report for the named layouts and limits.

## Five-minute test with your library

Start this timed test after installing the model. Use a small representative subfolder first; a whole library may need longer than five minutes to analyze.

1. **Minute 1:** Launch and use the **folder-plus icon** to add a representative subfolder. Search a known filename or describe a sound. Hover icons to see their names and shortcuts. Originals remain in place.
2. **Minute 2:** Select a promising recording. Audition with the centered transport. Press **I** to mark IN and **O** to mark OUT at the playhead (case-insensitive), use **[ / ]** in the playback controls, or drag the waveform’s range boundaries. The playhead stays visible after stopping. Exact numeric edits are available on right-click or ⌘E; press Return to apply. Click **Find Similar**. The reference stays above the alternatives with its exact range; its source recording is excluded by default.
3. **Minute 3:** Play the reference using its triangle icon, then select and audition candidates using the bracketed-play icon. Reference and candidate waveforms are independent. Edit the reference range and click its **Find Similar** again. Try **Include source recording** to search other moments in the same take.
4. **Minute 4:** Use the **audio-file icon** or drop one local audio file onto the app. It is a temporary reference; its separate folder-plus action explicitly indexes its **containing folder**, including other audio files. For multichannel audio, audition **Analysis Mix** or select a stereo pair. Analysis always uses the all-channel arithmetic average; opposing polarity can cancel. Long references show window progress.
5. **Minute 5:** Pause/resume indexing using the sidebar icon while searching and playing. Quit and reopen the same catalog: completed embeddings and a valid search index are reused. Choose the same reference/range again to reuse its vector cache. Disconnect networking and repeat. Space remains text input in editors and toggles audition with results focused.

Reference selections are session state; their exact-range embeddings persist. A long selection uses at most twelve model windows spread across it, averages normalized embeddings from nonsilent windows, then normalizes the result. Narrow the reference to one event when a long take contains unrelated sounds. Semantic similarity ranks neighbors; it does not prove a convincing match exists.

In both the full Library and Designer’s Library browser, selecting another result switches audition only while the selected recording is playing (or preparing to play). Selection while stopped remains silent; browsing does not take playback away from a Designer mix or a reference preview.

Library playback has two exclusive loop toggles: **Repeat One** (repeat symbol with 1) loops the current recording or Play Match range, and **Repeat All** (repeat symbol) cycles the current result order, including pages and wraparound. Both off means normal playback. Repeat All skips known offline/unreadable rows; Stop, a playback error, a new search, or Designer taking transport ends its queue. Pinned reference previews only use Repeat One. The same toggles are available in the compact Library browser; Designer transport is unchanged.

**Find Similar** shows only recordings whose best matching moment meets **Similarity ≥** (cosine cutoff, default 0.55), highest score first. Weak moments and filename-only filler are excluded. Adjust the cutoff in the reference panel if no alternatives qualify. The existing top-100 neighbor limit and source/scope rules apply. Loop mode and cutoff are saved as interface preferences; choosing a mode does not start stopped audio. Range shading and thin draggable boundaries appear when you explicitly select a range (drag, I/O marks, a matching-moment choice). Selecting a recording, seeking, and playback commands do not create an end-to-end visual selection. The extra waveform bracket glyphs are removed.

In Designer, click a header to select a track or a clip to highlight only that clip. Drag a track’s lower edge to resize it; double-click the edge to reset. Use the vertical-height icons or Command-Option-wheel for vertical zoom, Command-wheel for horizontal zoom, and each header’s colored circle for a saved track color. Header mute, solo and variation-lock controls mirror the inspector. Heights and zoom are workspace preferences. The check-in-circle transport action runs **Accurate audition** with full effect-history pre-roll; ordinary live seeking uses an approximate 250 ms history and audible grains use 50 ms. Use accurate audition after editing long delay or reverb tails.

Double-click a fade curve to add a small point, then drag it to reshape the fade. Option-click removes a point; Control-drag adjusts finely; Shift selects OUT when IN/OUT points coincide. Right-click a curve/handle, double-click its duration handle, or use its inspector curve button to choose Linear, Equal power, Slow, Fast, S curve or Custom. Switching presets retains the custom points. Both fades use the same theme accent and the same curve in playback and export. Undo/Redo and document recovery include the points. See [controls, screenshots and compatibility](docs/TRACK_CONTROLS_AND_FADES.md).

Click a stopped waveform to position its playhead silently; Play or Space starts from that parked position. Clicking the waveform that is currently playing seeks while keeping playback active. Clicking an inactive waveform leaves the other audition uninterrupted. Play Whole and Play Match explicitly start their full or selected range. Icon buttons show keyboard focus separately from hover and selection. Rescan, Retry Analysis and Reconnect Audio have distinct folder-scan, waveform-retry and plug icons. The transport shows actionable playback errors instead of a duplicate Playing/Stopped filename line.

**Rescan** reconciles all roots and retries failed headers. Output device and listening volume are in the bottom transport. There is no delete-original action.

## Repeatable tests

```sh
.tools/cmake/data/bin/ctest --test-dir build/filmmaker --output-on-failure
```

The 73 suites registered for this Release configuration generate small audio fixtures under isolated test-output directories, including fresh per-run Designer fixtures. The Library selection regression exercises both workspaces against the native audio helper, including pending playback, stopped/EOF/Stop races and playback ownership; see [selection-audition verification](docs/verification/selection-audition.json). It checks identity, interrupted indexing, 4,096-result paging, cancellation, pause/resume, reuse, source ranges at 44.1/48/96 kHz, waveform caching, revision invalidation and embedding-space separation. The new suite checks exact cached retrieval, live deltas, source exclusion, dense-window grouping, binary/metadata checksums, cache recovery, background-index pause and multichannel transport. It launches the real audio helper, requiring an available Core Audio output and a logged-in macOS session. The take-integrity and device-lifecycle suites check immutable native PCM during metadata edits, context-matched ready-file/Print-back binding, removed-original verified relocation, atomic source-change rejection, same-rate restart/error handling and interrupted Arming/finalization. The reliability suites additionally check request-aware loaded-row pinning, stable selection/ranges across background changes, cooperative waveform cancellation and fairness beyond 48 simultaneous demands, and intentional helper crash/watchdog/reconnect diagnostics with real WAV preservation. The performance suite checks 0–4 assignments over the whole blend surface, stable target ownership, effective inspector edits, gesture undo/cancel, compatibility gates, primary-layer print weighting and exact native pre-monitor/offline PCM equality. The Designer suite checks mixed-rate sample timing, reverse/linked rate, source mapping, locked variations, exact document recall, cancellation and abrupt process interruption before publication, copy checksums and native eight-layer live/offline parity before monitor gain. See [Find Similar verification](docs/FIND_SIMILAR.md) for real-model workflows, 10k/100k/500k-region benchmarks and accuracy/recovery commands.

## 100,000-file native benchmark

```sh
python3 scripts/benchmark.py prepare --files 100000 --output build/benchmark
python3 scripts/benchmark.py run \
  --app "$PWD/build/filmmaker/SoundPlus_artefacts/Release/SoundPlus.app/Contents/MacOS/SoundPlus" \
  --fixture build/benchmark/fixture.json \
  --output build/benchmark/my-run --label current
```

Use a fresh `--output` directory for each run and run one benchmark at a time. Fixture construction is separate. The fixture lives under `/private/tmp/soundplus-benchmark-*`; each run uses dedicated catalogs and records JSON and logs in its output directory. Keep the app visible and avoid other disk-heavy work. The run measures native dispatch to first paint for 200 queries during indexing, then three runs of 200 warm queries and three while auditioning. It also checks empty states, source filters, paging, pause/resume, selection stability and a 35-second reopen. A separate six-file, 405-second corpus exercises full-file decoding and cached device-callback start. See [measurement definitions, results and limitations](docs/LIBRARY_PERFORMANCE.md).

Generate a separate neutral demo library, including a 30-second audition and duplicate filenames:

```sh
python3 scripts/make_fixture.py build/demo-library
```

The fixture generator refuses to overwrite a nonempty directory and records SHA-256 hashes in its manifest. Add the generated folder through the app.

The optional volume test creates and ejects only its own disposable HFS+ disk image. It checks offline visibility, volume identity, stable asset IDs, and remounting at a different path:

```sh
python3 scripts/test_volume.py \
  "$PWD/build/filmmaker/SoundPlus_artefacts/Release/SoundPlus.app/Contents/MacOS/SoundPlus" \
  build/volume-test
```

See [current performance and coverage](docs/LIBRARY_PERFORMANCE.md), [the historical first milestone](docs/MILESTONE_1.md) and [dependency versions and licensing](docs/DEPENDENCIES.md).


## Editable designs and delivered audio

Open Designer using the layers icon. Add a selected Library recording or its marked range with the layer-plus icon, drag a Library row onto the canvas, or use Designer's add-source icon for an external file. External sources do not index their containing folder. Library monitoring's Analysis Mix preference does not choose Designer channels: layers start with the original mono or first stereo pair.

The optional browser stays beside the canvas. Drag its divider to resize it; use the **Browser** text button and inspector icon to hide panels. The **Library** text button opens the full Library. Timing, fades, inserts and master settings are collapsible. Tooltips and accessible names identify actions. Space plays/stops; I/O mark source IN/OUT; Command-F searches; Command-Z/Shift-Command-Z undo/redo; Command-D duplicates; Command-O opens and Command-S saves. Panel choices, browser width, workspace, monitor volume and window bounds persist per catalog.

**Source Pools v1.5:** a layer can optionally retain up to 64 alternative recordings or Library regions. Expand **Alternatives** in Edit, or right-click / Shift-Return an assigned Perform card. Review each alternate's physical channels and mapping before selecting it. Selection is verified, undoable, and stops owned Live playback for an explicit restart. Source choice can opt into seeded variations with its own lock; recording freezes only the resolved entry. Pools use manifest 7 without renaming existing DSP/take contracts. See [the workflow and compatibility guide](docs/SOURCE_POOLS_V1_5.md) and [verification report](docs/SOURCE_POOLS_V1_5_REPORT.md).

Designer’s **Edit / Perform** switch keeps the same design, transport and playhead. Perform offers an equal-power blend pad, four named stable-layer assignments and four named macros. Assign with the slot picker, drag the selected design-layer handle onto a slot, or drag a Library recording onto a slot to create an ordinary layer. Assignment/mapping starts bypassed: activate the blend or macro explicitly. Unassigned layers keep their levels; coherent layers may still clip. Pad arrows move by 0.025, Shift-arrows by 0.005, Home centres, and Escape cancels a drag. Numeric X/Y fields and macro values provide keyboard alternatives.

Perform source cards show one title, a choose/replace/clear arrow, a real 26-point source waveform and duration at the linked rate. Double-click the title to set an alias; replacing a source retains a custom alias. Drag an assigned card to move/swap corners in one Undo; slot pickers include all existing layers. A Library drop adds an ordinary layer. Return or double-click the card waveform opens its layer in Edit, without starting playback. The passive head follows Designer transport only within the source interval. Waveforms combine extrema across **all source channels**, before fades/gain/inserts/macros; trimmed edge bins are conservative at cache resolution. They are source overviews, not output meters. Loading, silence, missing layers, offline sources and decoder errors have distinct states. Visible full Library/Browser rows reuse these peaks and the renderer; the detailed audition panel remains available. One shared serial worker and bounded source/geometry caches keep thumbnail work off painting and the audio callback.

New sparse pads use a continuous geometric blend law: line coordinates for two occupied corners, triangle coordinates for three, after projecting onto their convex hull, then power normalization. Four corners keep the previous bilinear behavior. Saved v1 performance mixes retain their **legacy** law until the active mix’s explicit **Update law** action, which is undoable. Other saved snapshots keep their own law and delivered WAVs stay untouched. Escape during a pad/slider drag restores the original values and ignores the remainder of that held gesture until release.

Double-click assignment or macro names to rename. Each macro’s mapping button opens its target/range/response editor. Supported targets are layer gain/balance, deliberate master gain, stock filter cutoffs, and delay/reverb wet. One macro owns a target; blend-assigned layer gain cannot also be mapped. Missing targets remain visibly unresolved. The Edit inspector shows effective values; deliberately editing a mapped field unlinks only that target. Bypass restores base values, and reset returns a control to its neutral/reset position.

**Save Snapshot** creates a named kept, editable variation containing the base and its control settings. The selector recalls it; Compare switches to Original and back. Later edits while it is selected change that candidate. Save the document to retain snapshots and assignments. Full rendering and primary-selected-layer rendering use the same resolved state; print-back adds a normal layer. Selection rendering resolves weights against the complete design before isolating the primary layer, rather than renormalizing it to full level. Monitor gain remains excluded.

**Four-pad Perform:** adjacent + adds Pad B–D. All pads share the transport; tab selection only edits. Record B while A’s curves replay, edit motion in the existing Master automation lane, and render combined or per-pad output. See the [ownership, recording, routing and version contract](docs/PERFORM_MULTIPAD_CONTRACT.md).

**Recorded Perform Takes:** choose **Live Design**, then **Record**. Preparation verifies source fingerprints and starts fresh DSP at frame zero; move XY and the four macros, then Stop. Choose the completed take, Audition, Keep/name, and **Render Take**. The selected context drives the shared transport and render; take replay always rebuilds history from frame zero. Frozen takes are read-only; choose Live Design to edit the recipe or the new multi-pad curves again. Recording controls restore the untouched live values at Stop/Cancel. One Undo removes the finished take; keep/name/delete are undoable. Take options expose Cancel, Delete and verified identical-content relink. Incomplete recovered/faulted takes remain visible but cannot audition or render. Limits are 120 seconds, 8192 applied events and 16 takes per document. Saving takes requires manifest **4 / stock-takes-v1**; older readers reject it. Static documents keep their previous versions. Monitor volume stays excluded from WAVs. Print-back adds the finalized take WAV as an ordinary layer.

Generate a fresh four-source native recording fixture (impact, stepped texture, decaying tail and long ambience):

```sh
build/filmmaker/SoundPlusTests_artefacts/Release/SoundPlusTests --prepare-take-ui "$PWD/build/my-take-fixture"
```

Open its `workload.soundplus` through Designer. The generator refuses an existing destination. See [the five-minute take check and evidence](docs/PERFORMANCE_MIXER_V1_3.md).

A `.soundplus` file is a versioned, checksummed JSON **referenced design**. It stores source identities/revisions, original integer ranges, mappings, a fixed sample clock, ordered effects, variation candidates and base-plus-control snapshots, render settings and output receipts. Existing neutral designs keep manifest version 1. Legacy performance state keeps manifest 2 / `stock-perform-v1`. New-law state uses manifest **3 / `stock-perform-v2`**; older builds reject it rather than silently ignoring the new interpolation. Existing manifest-1 designs remain neutral. It does not contain source audio. Keep the original files and originating catalog, or explicitly relink sources on another machine. Collected media packages are not implemented. Saves use staging and a previous `.bak`; unsaved edits recover from the catalog's `designer-autosave` folder. `designer-preview` contains rebuildable playback snapshots and is separate from documents and exports.

The render icon writes a uniquely named verified WAV to `~/Music/SoundPlus/Renders` by default. The folder icon chooses another permanent folder, saved in the design. Default output is 48 kHz, 24-bit stereo; render settings expose mono/stereo, 44.1/48/96 kHz, 16/24-bit PCM or 32-bit float WAV, a range, a fixed tail (default one second, maximum 30), explicit normalization and optional TPDF dither. Mono output averages the stereo mix `(L+R)/2`; mono layer pan uses a constant-power law, while a centered stereo layer preserves its channel levels. Monitor volume is excluded from renders. Cutoffs are limited to the saved design rate's usable band.

After finalization, drag the ready output icon into Finder or another audio application. Outputs remain in the chosen folder after restart or preview-cache cleanup. The print-back icon adds that file as a new external layer. Drag Original transfers an applicable complete source URL; a destination may reference that original path. Copy Original to Project makes a byte-identical verified copy in a folder you choose. Rendering always uses an immutable revision with independent DSP state, so editing during a render affects subsequent results.
