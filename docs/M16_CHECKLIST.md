# M16 — Sound design tools

Plan: [POST_PRODUCTION_ROADMAP.md § M16](POST_PRODUCTION_ROADMAP.md#m16--design-tools), extended with additional design tools on request. Baseline `080239d`. Human checks: [USER_TEST_REGISTER.md](USER_TEST_REGISTER.md).

```text
		✓  DSP       12 offline tools in src/DesignTools (pure, buffer in → buffer out)
		✓  Runner    Non-destructive render → new clip on the same track, source muted, provenance JSON
		✓  UI        ⌘K "Design: …" with parameter prompts and range validation
		✓  Verify    Analytical numeric tests, designer suites, native render in the app
```

## Tools

| Tool | What it does | Verified against |
|---|---|---|
| Align transients (impact stacker) | Moves the other selected clips so their transient onsets meet the focused clip's onset | Known shifts recovered within 0.1 ms |
| Doppler pass-by | A source passing at speed v with closest distance d. Uses retarded-time delay (solving t = tₑ + r(tₑ)/c), 1/r gain, distance air absorption and equal-power pan; the source loops if short | Approach 1095.82 Hz vs f·c/(c−v) = 1095.85; recede 919.59 vs 919.57; loudest at the pass; pans L→R |
| Seamless loop / ambience bed | Drops the first crossfade and equal-power blends the tail into it, so the last sample flows into the first. N repeats give a long bed | Seam step within normal variation; crossfade level ±1 dB; length n − crossfade |
| Upmix stereo → 5.1 (L R C LFE Ls Rs) | Centre from the mid signal; surrounds from all-pass-decorrelated side; fronts corrected so the ITU fold-down reproduces the source; LFE silent by default | Fold-down null −148 dB |
| Time stretch | Phase vocoder (4096/1024) with identity phase locking; factor 0.25–4 | ×2: length exact, 440.04 Hz |
| Pitch shift | Stretch, then cubic resample; ±24 semitones, same length (formants move with pitch) | +12 st = 880.00 Hz; −7 st within 0.6% |
| Reverse reverb swell | reverse → exponential noise reverb → reverse; the swell rises into the dry sound, which stays where it was (the clip starts earlier) | Swell energy rises more than 4× toward the onset; dry onset at decay·rate |
| Tape stop / tape start | Quadratic speed ramp over the last (or first) N seconds | Untouched before the ramp; pitch 823 → 209 Hz in the ramp |
| Frequency shift | Single-sideband via the analytic signal (FFT Hilbert) | 440 → 540 Hz (+100) |
| Ring modulation | Sine carrier, dry/wet mix | Sidebands at f ± carrier |
| Cross-synthesis (vocoder) | The focused clip's spectrum shaped by the next selected clip's smoothed spectral envelope | Output envelope follows the modulator (r = 0.995) |

All tools are offline and run on a background thread, never the audio callback, and on clips up to 10 minutes.

- **Output:** 32-bit float WAV (5.1 with a WAVE_FORMAT_EXTENSIBLE mask for upmix) in `<design output folder>/Design Tools/`, never overwriting. A JSON sidecar records the tool, parameters, source path and range, peak and time.
- **Placement:** the result is added on the source clip's track at the matching position (reverse reverb starts earlier so the dry sound stays put). The source clip is muted, not deleted, and both steps can be undone.
- **Implementation note:** JUCE scales the complex inverse FFT by 1/N on both engines; the tools rely on that and cache FFT plans per thread.

## Evidence (app `a1b5b5be…`, tests `3e78dee4…`; targeted suites only)

| Category | Result |
|---|---|
| Numeric | `design_tools` 21 checks (table above) |
| Related suites | design_tools, designer_session, designer_canvas, designer_view_commands, designer_workflow, resolve_link, picture_reference: 7/7 pass |
| Native UI (isolated catalog) | ⌘K "Design: Pitch shift…" with defaults → `guide tone - pitch-shift.wav` added as an audible clip and the source muted (saved design shows both). The rendered file measures about 164 Hz for 220 Hz at −5 st (expected 164.8; zero-crossing estimate ±1.5 Hz), 20.0 s, and the provenance JSON was written. The QA render went to the default `~/Music/SoundPlus/Renders/Design Tools` and was removed afterwards |
| Not verified (registered) | Listening quality of every tool (vocoder phasiness, stretch transients, Doppler realism); 5.1 upmix on a real surround monitor; long clips (CPU time) |

## Open

- [ ] Real-time versions of selected tools as inserts (frequency shifter, ring modulation), if wanted.
- [ ] Formant-preserving pitch shift; transient-preserving stretch.
- [ ] Per-tool presets and a parameter panel instead of prompts.

## Review follow-up

Independent review findings SP-01, SP-02 and SP-06 (source identity, one verified edit, output/memory preflight) are fixed. See [REVIEW_15500F5_FIXES.md](REVIEW_15500F5_FIXES.md). Provenance is now version 2, listing every verified input.
