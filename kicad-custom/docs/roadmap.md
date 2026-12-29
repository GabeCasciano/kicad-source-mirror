# kicad-custom roadmap

Gabriel's feature list (2026-12-09), in order. One at a time: check upstream,
plan, Gabriel's OK, build with tests, review, merge into `custom/10.0`, stop.

| # | Feature | Branch | Depends on | Status |
|---|---|---|---|---|
| 0 | Rename the build to kicad-custom (+ replaces the flatpak) | `feature/kicad-custom` | — | **done** 2026-12-09, merged into `custom/10.0` |
| 1 | Rotated routing frame | — | — | **dropped**: already in the build (`rotgrid/10.0`: router runs in the rotated grid's frame, with shove/walkaround/drag) |
| 2 | Stackup-driven impedance profiles | `feature/impedance-profiles` | 0 | phases 1–4 built 2026-12-09, awaiting Gabriel's review |
| 3 | Return-path DRC check | `feature/return-path-drc` | 2 (reference layers for layer L) | **built, awaiting review** 2026-12-09 (feature-2 hookup, plan task 7: done 2026-12-10 on `feature/return-path-impedance`) |
| 4 | xSignals: length/delay through series parts | `feature/xsignals` | 0 | **built, awaiting review** 2026-12-09 (plan `docs/plans/2026-12-09-xsignals.md`; pushed, not merged) |
| 5 | Reflection analysis via ngspice | `feature/si-reflection` | 2 (Z0 / delay per segment) | **built, awaiting review** 2026-12-09 (plan `docs/plans/2026-12-09-feature-5-si-reflection.md`; branched from `integration/next`; pushed, not merged; eye diagram not done) |
| 6 | PDN DC IR drop | `feature/pdn-ir-drop` | 0 | **built, awaiting review** 2026-12-10 (plan `docs/plans/2026-12-09-feature-6-pdn-ir-drop.md`; branched from `integration/next`; pushed, not merged) |
| 7 | Any-angle routing with obstacle hugging | `feature/any-angle-routing` | 0; architecture approved first | **built, in review** 2026-12-10 (plan `docs/plans/2026-12-09-feature-7-any-angle-routing.md`; branched from `integration/next`; pushed, not merged) |
| 8a | Grid Angle panel | `feature/grid-angle-panel` | 0 | **installed** 2026-12-10 (plan `docs/plans/2026-12-10-grid-angle-panel.md`; reviewed; `custom/10.0` fast-forwarded to c6d5055721 and installed) |
| 8b | Track Widths panel (recommended width of the highlighted net, per layer) | `feature/track-widths-panel` | 0 | **installed** 2026-12-15 (plan `docs/plans/2026-12-15-track-widths-panel.md`; reviewed; `custom/10.0` fast-forwarded to 57810a8f5e and installed) |
| 8c | Adjust Shape (draw a new edge for a zone or polygon) | `feature/adjust-shape` | 0 | **merged** 2026-12-29 (plan `docs/plans/2026-12-29-adjust-shape.md`; reviewed; tried and approved by Gabriel; `custom/10.0` fast-forwarded) |

## Feature notes from the spec

2. **Impedance profiles.** Z0 / Zdiff targets on netclasses; per-layer width
   and diff-pair gap from BOARD_STACKUP (dielectric height, εr, copper
   thickness, reference layers); reuse PCB Calculator line models; feed router
   and DRC as per-layer width/gap constraints; show widths in the dialog and
   warn when min-width rules make a target impossible. Check whether KiCad 10's
   time-domain tuning profiles already hold per-layer data and extend them.
   API for 3 and 5: "reference layers for layer L", "Z0 / delay for a net
   segment". Tests: JLCPCB 4- and 6-layer stackups within ~2% of a known
   calculator.
3. **Return-path DRC.** New DRC provider; track footprint + margin (default
   3× dielectric height) must lie over a reference-net fill; stitching via
   within a set distance where the reference plane changes; new custom-rule
   constraint + severity. Tests: plane splits, gaps, layer changes with and
   without stitching vias.
4. **xSignals.** Chains through 2-pin series parts (auto or by component
   class/field); chain totals for length/delay; DRC and matched groups on
   totals; tuner meter shows chain total and remaining target. Tests: 0/1/2
   series parts, diff pairs through AC caps, matched groups.
5. **SI reflection.** Net/diff pair → lossy T-lines (LTRA/TXL) with layout
   lengths and feature-2 Z0/delay; vias lumped; IBIS endpoints; plot receiver
   waveforms; eye diagram a stretch goal. Out of scope: crosstalk, field
   solvers. Tests: matched 50 Ω line doesn't ring; a mismatch gives the
   expected reflection.
6. **PDN IR drop.** Power net, sources (voltage), sinks (current); resistive
   mesh / 2-D FEM per layer, vias as barrel resistors; sparse solve (Eigen if
   in tree); heatmap, current density, sink-voltage table. Tests: analytic
   plane and via cases within ~5%; mesh convergence.
7. **Any-angle routing.** Taut-string shortest path wrapping clearance arcs;
   new PNS placement mode, walkaround-style only; must not regress 45° modes.
   Architecture proposal and approval before code.
