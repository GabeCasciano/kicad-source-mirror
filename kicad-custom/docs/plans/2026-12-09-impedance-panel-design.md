# Feature 2: Impedance panel (stackup-driven impedance profiles) — design

Status: approved by Gabriel 2026-12-09 (incl. field solver and fab allowances). Branch `feature/impedance-profiles`
(worktree `worktrees/impedance`). Research: `docs/research/2026-12-09-feature-2-impedance.md`.

## Why

Gabriel routes controlled-impedance boards fabbed at JLCPCB. Today he works widths out in an
external calculator and types them into KiCad, and nothing tells him when a stackup change has
made them wrong. He wants this **built in, Altium-style**: a panel he can dock and work in,
widths that follow the stackup by themselves, and a bar like KiCad's length-tuning meter that
shows whether a track's impedance is within tolerance and how close it is.

Later features build on it: return-path DRC (feature 3) needs "the reference layers of layer L";
SI reflection (feature 5) needs "Z0 and delay of a track segment".

## Goals

- A dockable **Impedance** panel in the PCB editor where impedance profiles are created and
  edited in place: target impedance (single-ended or differential), tolerance, and per-layer
  reference layers, width, gap, resulting impedance and delay.
- **Automatic**: widths and gaps are computed from the board stackup for the target, and
  recomputed when the stackup changes; values no longer matching the stackup are marked.
- **Warns** when a target can't be met on a layer without going below the minimum track width
  (board minimum or a custom rule for that layer), and says what impedance the minimum gives.
- **Numbers match JLCPCB's impedance calculator**: outer layers modelled as solder-mask-coated
  microstrip using the stackup's solder mask (Gabriel, 2026-12-09).
- **Tolerance bar**, styled like the length-tuning meter:
  1. in the panel, for the selected tracks (first);
  2. live while routing, next to the cursor (second).
- A small headless API for features 3 and 5.

## Non-goals

- No full-wave or 3-D field solver. (Changed after phase 1, pending Gabriel's OK: the closed-form
  models read 3–8% off JLCPCB's calculator, which runs Polar Si9000 — a 2-D field solver. So
  phase 1 added a small 2-D quasi-static cross-section solver, which lands within 1%.)
- No change to how the router or DRC behave: they keep consuming the profile's per-layer width
  and gap exactly as KiCad 10 does (implicit "tuning profile" rules). The panel only fills in
  those numbers.
- No stackup editing in the panel (Board Setup stays the place for that).
- No changes to routed copper: recomputed widths affect new routing and DRC, never existing
  tracks.

## Anti-goals (a failure even if it works)

- Boards and projects that don't use the panel behave exactly as in KiCad 10 — no recompute, no
  new DRC findings, no file changes.
- A project saved by kicad-custom opens in stock KiCad 10 with its profiles intact, and stock
  KiCad saving it doesn't break kicad-custom's extra data.
- Widths that change silently: every automatic change is visible in the panel.

## Approaches considered

1. **New dockable panel over KiCad's existing tuning profiles (chosen; my call, Gabriel asked
   for my recommendation).** Profiles stay KiCad 10's `TUNING_PROFILE` (target impedance,
   per-layer references, width, gap, delay) linked from netclasses, so DRC and the router pick up
   the numbers with no new plumbing. A headless calculator fills them. Extra kicad-custom data
   lives under its own key.
2. **Extend the Board Setup → Tuning Profiles page only.** Least code, but it is a modal dialog,
   not a panel Gabriel can keep open while routing — what he explicitly asked for.
3. **A Python (IPC API) plugin.** Keeps the fork small, but can't add a docked panel to the PCB
   editor or draw a meter inside the router; not "built in".

## Design

### Data

- Profiles are KiCad 10 tuning profiles (`include/project/tuning_profiles.h`), stored where KiCad
  stores them (`.kicad_pro` → `tuning_profiles`), linked to netclasses by name as today. Creating
  a profile in the panel creates a normal tuning profile.
- kicad-custom's extra data goes under a separate top-level `.kicad_pro` key,
  `kicad_custom_impedance` (stock KiCad 10 keeps unknown top-level keys on save — verified with
  `rotated_grid`):
  - per profile (by name): `tolerance_pct` (default 10), `auto` (default true for profiles made
    in the panel, false for existing ones), `stackup_fingerprint` (hash of the stackup inputs the
    values were computed from);
  - per layer row: `width_locked`, `gap_locked` (the user typed that value; auto-recompute keeps
    it and solves the other one, or only re-evaluates the impedance when both are locked), and
    `last_computed` {width, gap} — so a value changed outside the panel (Board Setup, stock KiCad)
    is noticed: it no longer equals `last_computed`, so the panel treats it as locked and says
    "edited outside the panel".
  If a profile is renamed in Board Setup, the entry follows the rename (Board Setup already
  propagates renames; hook the same place).
- Fabrication allowances, per board in `kicad_custom_impedance` (pending Gabriel's OK): etch
  (trace top narrower than its base), solder mask over the trace, solder mask between the traces
  of a pair. KiCad's stackup has no place for these; the mask over bare laminate comes from the
  stackup's mask layer. Defaults are JLCPCB's live calculator values (etch 0.5 mil, mask 0.6 mil
  over the trace, 1.0 mil between traces); one "JLCPCB" reset button. The stackup's dielectric
  εr should be the calculator's (it differs from JLCPCB's published table: 3313 is 4.3 in the
  calculator, 4.1 on the page) — the panel says so in a tooltip.
- Nothing new in `.kicad_pcb`.

### Calculator (headless)

- Core, in `common/transline_calculations` (no wx; done in phase 1, branch
  feature/impedance-profiles, 4 commits):
  - `cross_section_solver.h`: `TRANSLINE_FIELD_SOLVER::Solve( TRANSLINE_CROSS_SECTION,
    TRANSLINE_MODE ) → { Z0, εeff, C, L }` — finite-difference 2-D quasi-static solve on a graded
    mesh (single, odd, even modes; trapezoid traces; coatings).
  - `stackup_impedance.h` (namespace `STACKUP_IMPEDANCE`): `Analyse( IMPEDANCE_STACKUP,
    IMPEDANCE_LINE ) → { Z0, Zdiff, Zcommon, Zeven, εeff, delay }` and `SolveWidth( …, target )`
    (for a pair, width at the line's gap). Outer layer → coated microstrip; inner → offset
    stripline; inner with one plane → open side to the surface.
  - Speed: Analyse ~20 ms single, 70–80 ms pair; SolveWidth 150–370 ms. Fine for the panel; the
    live meter (phase 4) caches by (layer, width, gap) — widths are a handful of discrete values.
  - Also on the branch: upstream's 10.0 coupled-stripline fix (b86722b66a, cherry-picked; changes
    Board Setup's coupled-stripline numbers exactly as upstream 10.0 does) and master's
    solder-mask correction (ported, off by default, so nothing else changes).
  - Accuracy vs. recorded JLCPCB calculator runs (3 independent sources, JLC06161H-3313 /
    -3313E / 061611-3313A): outer layers within ±0.4%, inner +0.2…+1.0%, all 26 cases within 1%.
    JLC04161H-7628 (4-layer) has no recorded runs yet — the test prints our widths and asserts
    nothing until Gabriel reads the calculator's values.
- Adapter in `pcbnew/` (`STACKUP_IMPEDANCE` or similar): reads `BOARD_STACKUP` and turns
  "layer L with references R1/R2" into the core's inputs — dielectric thickness/εr/tanδ between L
  and each reference, copper thickness, solder mask thickness/εr over outer layers.
  - Model choice per row: one reference → microstrip (coated if the layer is outer and the
    stackup has mask on that side); two references → stripline, offset when the dielectrics
    differ. (Fixes 10.0's "microstrip only on F.Cu/B.Cu" rule; matches KiCad's manual.)
  - Default references for a new row: nearest copper layer above and below that is a plane
    candidate (adjacent copper), as KiCad does today; editable.
- API for features 3 and 5 (on the adapter):
  - `GetReferenceLayers( PCB_LAYER_ID ) → (top, bottom)` — from the governing profile row when
    one exists, else adjacent copper;
  - `Analyse( layer, width, gap?, refs ) → { z0, zdiff?, eps_eff, delay_ps_per_mm }`;
  - `AnalyseTrack( const PCB_TRACK& ) → same`, using the track's netclass profile for references
    and its coupled partner's spacing for differential pairs.

### Recompute

- When: on board load, after Board Setup closes with OK (after the stackup page has applied), and
  on any panel edit. Only for profiles with `auto` on.
- Compare the stored `stackup_fingerprint` with the current one. If different (or values are
  missing), recompute every row's unlocked values, store them in the tuning profile (so DRC and
  the router use them), update the fingerprint and `last_computed`, and show what changed in the
  panel ("L1 0.203 → 0.186 mm") until acknowledged.
- What is solved (my call — the usual practice in fab calculators, and one target can't fix two
  unknowns):
  - single-ended: width;
  - differential: the **gap is held, the width is solved**. A new row's gap starts at the
    netclass's diff-pair gap when the profile's netclass has one, else the board's minimum
    clearance; typing a gap locks it (width keeps following). If the width is locked instead,
    the gap is solved; if both are locked, nothing is solved, only the impedance re-evaluated.
- Rows with everything locked keep their geometry; their impedance is refreshed and their status
  shows if they are now out of tolerance.
- Profiles with `auto` off are never changed; if their stored widths no longer give the target
  within tolerance, the row shows "stale".

### Warnings

Per row, shown in the panel:
- **Can't meet target**: the solved width is below the minimum allowed on that layer — the board
  minimum track width, or a custom rule's minimum for that netclass/layer (evaluated the way the
  router does, `DRC_ENGINE::EvalRules`). My call: the profile stores the **minimum** (so the
  implicit rule stays consistent, min = max, and the router and DRC agree — KiCad's router uses
  the minimum anyway), and the row says: needed width, minimum, and the impedance the minimum
  gives. For a differential row with an unlocked gap, the gap is then re-solved at the minimum
  width to still reach the target; if that gap would fall below the minimum clearance it is
  clamped too and the row reports the impedance actually achieved.
- **Stale** (see above), **Out of tolerance** (locked rows), **Edited outside the panel**.
The profile's header shows the worst row status. No DRC reporting in this feature (my call): the
existing "Tuning profile track geometries" check flags any width that differs from the profile
exactly, which after a recompute would flag every earlier track — noise. A real "impedance out
of tolerance" DRC check is a possible follow-up.

### Board Setup's Tuning Profiles page

Unchanged (my call): its refresh buttons keep KiCad 10's maths, so projects that never use the
panel behave exactly as before, and the file upstream rewrites most stays untouched. The panel
is where auto profiles are managed; values typed in Board Setup are detected (see
`last_computed`) and treated as locked.

### The panel

A dockable AUI pane in the PCB editor, like the Net Inspector, toggled from View ▸ Panels ▸
Impedance (and a toolbar button). Hidden by default.

```
┌ Impedance ─────────────────────────────────────────────────────┐
│ Profile [USB 90Ω diff ▾]  [+ New] [Duplicate] [Delete]          │
│ Type ◉ Differential ○ Single   Target [ 90.0 ] Ω  Tol ± [10] %   │
│ Netclasses: USB  (edit in Board Setup)        Auto-update [✓]    │
│ ⚠ Stackup changed: L1 0.130 → 0.124 mm, L4 0.130 → 0.124 mm [OK] │
├────────┬──────┬──────┬──────────┬───────┬───────┬───────┬───────┤
│ Layer  │ Ref ↑│ Ref ↓│ Model    │ Width │ Gap   │ Z     │ Status│
│ F.Cu   │  —   │ In1  │ coated µs│ 0.124 │ 0.127 │ 90.1Ω │ ✓     │
│ In2.Cu │ In1  │ In3  │ stripline│ 0.089 │ 0.127 │ 89.8Ω │ ⚠ min │
│ B.Cu   │ In3  │  —   │ coated µs│ 0.124🔒│ 0.127 │ 86.0Ω │ ✗ tol │
├──────────────────────────────────────────────────────────────────┤
│ Selection: 3 tracks, net USB_D+ / USB_D-                          │
│  F.Cu  0.124 mm  90.1 Ω  [■■■■■■■■■▌|          ] target 90 ±9    │
│  B.Cu  0.150 mm  84.2 Ω  [■■■■■■■   |   ✗      ] −6.4%           │
└──────────────────────────────────────────────────────────────────┘
```
- Grid cells edit in place; typing a width or gap locks that value (🔒, click to unlock and
  return it to auto).
- The selection section follows the PCB selection: for each selected track (grouped by
  net/layer/width), its actual impedance from its actual width (and, for a coupled pair, its
  actual spacing), against its netclass profile's target ± tolerance, drawn as a bar in the
  length-tuning meter's style (centre = target, green inside tolerance, amber within 2× of it,
  red beyond), with the value and percentage off target. Tracks whose netclass has no profile are
  listed as "no profile".

### Live meter while routing (second step)

While routing a net whose netclass has a profile, show the impedance of the segment being placed
(current layer, width, and — for a diff pair — gap) against target ± tolerance next to the
cursor, using the same bar drawing as the length-tuning status item (`TUNING_STATUS_VIEW_ITEM`,
`pcbnew/generators/pcb_tuning_pattern.h`). Display only; it changes nothing the router does.
Hidden when the net has no profile; a toggle in the panel turns it off.

### Default behaviour

With the panel never opened and no profile set to `auto`, nothing recomputes and nothing new is
drawn or reported: identical to KiCad 10. Existing tuning profiles are left exactly as they are
until the user turns `auto` on for them.

## Testing

- Calculator core: JLCPCB 4- and 6-layer stackups (published parameters), 50 Ω single-ended and
  90/100 Ω differential, outer and inner, within 2% of JLCPCB's calculator; values with sources
  (published JLCPCB tables, else values Gabriel reads off JLCPCB's calculator). JLCPCB's
  calculator is a field solver; the closed forms missed 2% (3–8%), so phase 1 uses a 2-D field
  solver (see Calculator) — all recorded cases within 1%.
- Adapter (qa_pcbnew): test boards with those stackups — model choice per layer, reference
  detection, coated vs bare outer layers, fingerprint changes when (and only when) a relevant
  stackup value changes, recompute keeps locked values and solves the rest, gap-held/width-solved
  for differential, clamping to the minimum width (and the re-solved gap), values edited outside
  the panel detected, min-width/clearance warnings (board minimum and a custom rule),
  `AnalyseTrack` on a single track and on a coupled pair.
- Project file: round trip of `kicad_custom_impedance`; a project without it loads unchanged;
  tuning profiles written by the panel load in stock KiCad 10 (flatpak removed — check with a
  stock 10.0.8 build of `kicad-cli` or a JSON schema comparison).
- DRC/router: a profile computed by the panel produces the same implicit rules as a hand-entered
  one with the same numbers (existing `test_drc_tuning_profiles.cpp` pattern).
- UI: panel logic (status, bar position, grouping of selection) in testable non-wx classes; the
  panel itself checked under Xvfb with screenshots.
- Existing PNS and DRC suites stay green.

## Phases

1. Calculator core — done (see Calculator). Phase 2 plans against `STACKUP_IMPEDANCE`.
2. Adapter + recompute + extra data + warnings — headless, fully tested.
3. The panel with the selection bar.
4. Live routing meter.
Each phase is reviewable on its own; Gabriel tries the panel after phase 3.

## Left to the builder

- Class and file names; exact panel layout and widgets (keep to the sketch's content).
- Fingerprint contents (which stackup fields feed it) as long as irrelevant edits (e.g. colour,
  material name) don't trigger recompute.
- The dielectric averaging used when several dielectric sublayers sit between a layer and its
  reference (choose what matches JLCPCB's calculator best; note it in the tests).
- Frequency used for the models (KiCad uses 1 GHz; keep unless JLCPCB matching needs otherwise).
