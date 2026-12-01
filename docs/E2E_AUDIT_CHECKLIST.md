# E2E release-readiness audit — checklist

Baseline: `feature/m08-1-acoustic-m09-prep` at `cef66e4` (clean tree). Audit date 2026-12-01. [Report](E2E_AUDIT_REPORT.md)

```text
		✓  Review      Read AGENTS.md, spec, acceptance registry, HEAD cef66e4
		✓  Build       Release build of HEAD: 254/254, 34 benign warnings
		✓  Test        Baseline CTest 64/64 (524.7 s, incl. ASan); +12 Python tests
		✓  E2E         Native drive on isolated catalog: 3 defects confirmed
		✓  Debug       Fixed truncated WAV, AppleDouble scan, single-writer lock
		✓  Report      Findings and verdict: not release-ready
```

## Detail

- [x] Requirements spec v1.0 (Q01–Q09, Core V1 requirements) reviewed
- [x] M09 registry: 399 cases, all Not Run on run `fbd8a3e5…`
- [x] Release build of HEAD: 254/254 steps; 34 warnings reviewed (benign)
- [x] Full unfiltered CTest on baseline: 64/64
- [x] Isolated-catalog native launch with fixture and adversarial media
- [x] Instance-lock path aliasing reproduced and fixed
- [x] Spec gap analysis (EXP-01/04, PRJ-04, LIB-08, SMP-02, cache quota, DVR, CUE, OPS-05)
- [x] Final-build gate: runs of 63/64, 63/64 and 64/64; the two intermittent suites are recorded as O10 and O11
- [ ] Open (owner): the 399 M09 cases, physical/listening/receiver sessions, signing and notarization
