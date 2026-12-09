# Feature 5: SI reflection analysis via ngspice. Design summary and implementation plan

Status: **approved with all defaults** (Gabriel, 2026-12-09). Upstream check done: see the research report
`/tmp/claude-1000/s/102016072968/scratchpad/research/feature-5-si-reflection.md` (copied into the repo in Task 0).
Branch `feature/si-reflection`; worktree `~/Documents/Project/KiCAD-Mods/worktrees/si-reflection`.

## 1. Design summary

**What Gabriel gets**
- Inspect ▸ **Reflection Analysis…** in the PCB editor opens a modeless dialog on the selected track's net (else the
  highlighted net); a checkbox switches to its differential pair (P/N by KiCad's suffix rules).
- An endpoint table lists every pad on the net, followed through 2-pin series parts (feature 4's chains), each with a
  role (driver / receiver / off) and a model. **Simple** (default): driver = step source behind Rs (25 Ω);
  receiver = C_in (2 pF), optional R to V_term, optional R across P/N. **IBIS** (optional, per footprint): file +
  component, model per pin from the IBIS pin table, corner typ/min/max. Series parts take their value from the
  footprint's Value (`33R`, `4k7`, `100n`), editable.
- Stimulus: one rising or falling edge, V_high 3.3 V, t_r (10–90 %) 500 ps, copper loss on/off. **Run** → in-process
  ngspice transient (well under a second per net) → plot of each receiver (driver pad dashed; differential voltage for
  pairs) and a table per receiver: delay, overshoot %, ringback %, settling (±5 %). **Export netlist…** saves `.cir`.
- Setups are saved per net in `.kicad_pro` (`kicad_custom_si`), only once one is saved; nothing in `.kicad_pcb`. If the
  dialog is never opened, the only change is one menu item.

**Approach** (the research's recommendation, with one change: losses)
- pcbnew turns the routed net into a graph: nodes = pads, vias, T-junctions; edges = runs on one layer at one width,
  pad/via ends clipped as the length tuner does; coupled P/N spans found with the DRC's diff-pair geometry (moved to a
  shared file).
- Edge → ngspice **TXL** line (`Y`), L = Z0·τ, C = τ/Z0 from feature 2. Coupled span → 2-line **CPL** (`P`), Maxwell
  L/C from feature 2's even/odd Z0 and delay. Via → π (C/2–L–C/2) over the crossed span plus the unused stub's C
  (Johnson & Graham, as pcb_calculator's via panel). Edge with td < t_r/10 → lumped π. Series part → lumped R/C/L.
- Circuit and netlist writer are pure C++ in `common/si/` (no wx, no board): the spec's physics tests run against
  libngspice in qa_spice before any board code exists; board code is tested with fixed line parameters and golden
  netlists, which qa_spice then simulates.
- ngspice and KIBIS run inside the **eeschema kiface** (owner of the one libngspice per process) behind two JSON entry
  points, `KIFACE_SI_SPICE_RUN` and `KIFACE_SI_IBIS_SUBCKT`, via `Kiway().KiFACE(FACE_SCH)->IfaceOrAddress()` as the
  DRC job does (`pcbnew_jobs_handler.cpp:2381`), standalone pcbnew included. The service refuses while eeschema's
  simulator runs, swaps reporter/listener during its run, and restores the current plot.
- **Losses (change from the research).** TXL/CPL take only constant R and G, and values at f_knee = 0.35/t_r are wrong
  at DC: G at 3.5 GHz on FR-4 ≈ 0.055 S/m makes a 100 mm line a ~180 Ω shunt (open-end plateau ~22 % low); R(f_knee)
  ≈ 30× R_DC (−4 % on a matched 100 mm line). v1 uses **DC copper resistance** ρ/(w·t) with G = 0, or lossless (Q1).
- Rejected: external `ngspice -b` (needs the CLI and rawfile parsing; kept as Export); NGSPICE/KIBIS moved to kicommon
  (large diff vs master's sim churn); LTRA (~30× slower on short segments, no R+G); XSPICE `tline`/`cpline` (ngspice
  45+, the fork has system 44.2). Every physics number below was checked with ngspice 44.2.

**Out of scope:** crosstalk and field solvers (spec); frequency-dependent loss; eye diagram (stretch, Q4); broadside
pairs; return-path/plane effects (feature 3); kicad-cli; DRC on SI results; power-aware IBIS; package parasitics.

**Dependencies and exact APIs consumed**
- Feature 2 (hard; phase 3): `BOARD_IMPEDANCE::GetReferenceLayers( PCB_LAYER_ID ) → std::pair<PCB_LAYER_ID,
  PCB_LAYER_ID>` and `Analyse( layer, int aWidth, std::optional<int> aGap, refs ) → { z0, zdiff?, eps_eff,
  delay_ps_per_mm }`, **plus** `z0_even`, `z0_odd`, `delay_even_ps_per_mm`, `delay_odd_ps_per_mm` and a failure
  flag/message (the core already computes Z0_E/Z0_O/UNIT_PROP_DELAY_EVEN/ODD; ask feature 2 to expose them, else
  Task 10 does). Its loss outputs are not needed.
- Feature 4 (soft; phase 4): `BOARD::GetNetChains().ForNet()` → `NET_CHAIN` (feature 4 plan, Task 3; reconciled
  2026-12-09). `SiChainForNet()` (Task 13) is the only adapter. Without it, single nets work (a series R at the driver ≈ a larger driver Rs).
- In-tree, unchanged: NGSPICE, KIBIS, `LENGTH_DELAY_CALCULATION::OptimiseTraceInPad/InVia`,
  `BOARD_STACKUP::GetLayerDistance`, `DRC_ENGINE::IsNetADiffPair`, `CONNECTIVITY_DATA::GetNetItems`, mathplot.

**Risks**
- One libngspice shared with eeschema's simulator (guarded and tested, Task 5); an ngspice crash is in-process
  (NGSPICE's signal handlers recover most). Accuracy is bounded by feature 2's Z0 (±2 %) and the via formulas (±20 %).
- Odd geometry (arcs in pairs, via-in-pad, teardrops, overlaps): fixtures cover common cases, the rest warns. IBIS
  drivers add 0.5–2 s per run (KIBIS runs ngspice for Ku/Kd).
- A libngspice upgrade (44.2 → 45/46) could change TXL/CPL: the qa_spice physics tests catch it. Rebase surface: small
  additive edits to `kiface_ids.h`, `eeschema.cpp`, `spice_simulator.h`, CMake lists, the DRC coupling file (helpers
  moved verbatim), `pcb_actions.*`, `menubar_pcb_editor.cpp`, `pcb_edit_frame.cpp`.

## 2. Questions for Gabriel

"Defaults are fine" takes all five defaults.

1. **Losses.**
   - Default: DC copper resistance only (exact DC levels, no skin/dielectric edge rounding), with a lossless switch.
   - Alternatives: R/G taken at f_knee (rounder edges, but plateaus off by up to ~20 % on 100 mm); or true
     frequency-dependent loss (an RLGC ladder per segment, +~400 lines, slower).
   - Why: reflection analysis is about levels and timing, and wrong plateaus would mislead.
2. **Endpoint models.**
   - Default: simple models by default, and IBIS optional per footprint, chosen in the dialog and saved with the
     setup.
   - Alternatives: IBIS only, or the IBIS file taken from schematic symbol fields.
   - Why: no vendor files needed and results checkable by hand; eeschema's IBIS fields are one pin per symbol.
3. **UI.**
   - Default: a modeless dialog with the plot inside.
   - Alternative: a dockable panel like feature 2's.
   - Why: the plot needs room, and the analysis is run on demand per net, not watched while routing.
4. **Eye diagram (stretch goal in the spec).**
   - Default: not in this feature; a small separate plan after v1. It would be ~500 lines and 3–4 days: an ideal PRBS7
     source, an eye overlay, eye height and width.
   - Why: KIBIS's PRBS path is slow (upstream MR !2176 was closed unmerged), and v1 is already ~3.5k lines.
5. **Saving setups.**
   - Default: per-net setups saved in `.kicad_pro` under `kicad_custom_si` (version 1), written only once something is
     saved.
   - Alternative: keep setups for the session only, so no file changes at all.
   - Why: re-entering endpoint models for every run is tedious, and stock KiCad keeps unknown top-level keys.

---

## 3. Implementation plan

# SI Reflection Analysis (feature 5) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Simulate reflections on a routed net or differential pair in pcbnew with ngspice: TXL/CPL lines from layout
and feature-2 impedance, lumped vias and series parts, simple or IBIS endpoints, and plotted receiver waveforms.

**Architecture:** A pure circuit and netlist core sits in `common/si/`. Board extraction and the circuit builder are in
`pcbnew/si/`. ngspice and KIBIS run behind two JSON entry points of the eeschema kiface. A modeless pcbnew dialog plots
the results with mathplot.

**Tech Stack:** C++17, wxWidgets, libngspice 44.2 (system), KIBIS, nlohmann::json, fmt, Boost.Test (qa_common,
qa_pcbnew, qa_spice).

**Spec:** `kicad-custom/docs/roadmap.md` item 5, plus §1 Design summary above. Research:
`kicad-custom/docs/research/2026-12-09-feature-5-si-reflection.md` (copied in Task 0).

**Size:** ~3.5k lines (~2.4k code, ~1.1k tests and fixtures), 21 tasks, roughly 2–3 weeks. Nothing before Task 10
needs features 2/4. Phase 1 and Phase 3a (Tasks 7–9) can run in parallel; Phase 2 starts once Tasks 2–3 are in.

## Global Constraints

- **Branch and worktree.** Branch `feature/si-reflection` from `custom/10.0`; worktree
  `/home/gabe/Documents/Project/KiCAD-Mods/worktrees/si-reflection` (= `W`), build dir `W/build`.
  - Merge `custom/10.0` in again before Task 10 (needs feature 2) and Task 13 (needs feature 4).
- **Default behaviour.** "Default behaviour must not change for existing designs": without the dialog, the only
  difference is the menu item.
- **File formats.** "File-format additions are versioned and backward-compatible":
  - nothing new in `.kicad_pcb`;
  - `.kicad_pro` gets `kicad_custom_si` with `"version": 1`, written only when a setup is saved.
- **Builds** always go through the shared wrapper:
  `NB=/home/gabe/Documents/Project/KiCAD-Mods/worktrees/nice-build.sh`; from `W`:
  `$NB kicad-custom/scripts/build.sh --no-install --target <t>`.
- **Tests:** `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/<suite>/qa_<suite> -t <Suite>`. Pass means
  `*** No errors detected`.
- **Installs:** never install in this feature (`--no-install` only), and never touch `~/opt/kicad-rotgrid`.
- **ngspice:** system libngspice 44.2. Production netlists use only built-in `Y` (TXL), `P` (CPL), `R`, `L`, `C`, `V`
  and IBIS subcircuits. No LTRA, no XSPICE.
- **One ngspice per process.** Never compile `eeschema/sim/*` into pcbnew; pcbnew reaches ngspice only through the
  eeschema kiface.
- **eeschema/sim edits** (master has 90 commits there) are limited to: 2 getters in `spice_simulator.h`, 1 new file, and
  the CMake line.
- **Netlist number formatting** is locale-independent: `fmt::format( "{:.9g}" )`.
- **Units inside `common/si`:** SI units (m, s, Ω, F, H). Board units (nm) are converted in `pcbnew/si`.
- **Commits:** a commit message ends with the attribution lines the executing session is told to use.
- **PNS and DRC suites before done:**
  - `qa_pcbnew -t 'PNS*'` all pass;
  - full `qa_pcbnew` exits 0 with no failures, as in `/home/gabe/Documents/Project/KiCAD-Mods/worktrees/baseline-qa_pcbnew.log`
    (1146 cases, all passed; the count only grows).

## Review Focus

1. **eeschema simulator in use.** The schematic simulator is open with plotted results, or running, while SI runs from
   pcbnew. Expected: eeschema's plots, console and next Run are unaffected, and SI reports "busy" while eeschema runs.
   Tests: Task 5 `LeavesOtherPlotsAndListener`, `RefusesWhileBusy`.
2. **Incomplete nets.** An unrouted pad (ratsnest), no driver, no receiver, a 1-pad net. Expected: a message naming the
   pads; no ngspice run. Tests: Task 11 `RejectsIncompleteNet`, `RequiresDriverAndReceiver`.
3. **A layer feature 2 can't analyse** (no reference plane, missing stackup). Expected: an error naming the layer and
   width, never a silent 0 Ω line. Test: Task 10 `ReportsUnanalysableLayer`.
4. **Odd copper:** zero-length bits left after clipping, arcs, via-in-pad, teardrop zones and other zones on the net.
   Expected: correct lengths, merged nodes, a warning for non-teardrop zones, and a run that ends quickly. Tests:
   Task 8 `ZeroLengthDropped`, `ArcLength`, `ViaInPadMerges`, `ZonesIgnored`; Task 3 `ShortLineLumpedMatchesTxl`;
   Task 5 `TimeoutStops`.
5. **Real-world part values:** "DNP", "4k7", "0R", "33R 1%", "100nF", "1M". Expected: parsed, or an error asking for a
   value; 0 Ω treated as a short. Tests: Task 1 `ParseComponentValue`; Task 13 `UnparseableValueNeedsOverride`,
   `ZeroOhmIsShort`.

---

### Phase 0: Setup

### Task 0: Worktree, qa_spice enabled, baselines

**Files:**
- Modify: `kicad-custom/scripts/build.sh` (configure line `-DKICAD_SPICE_QA=OFF` → `-DKICAD_SPICE_QA=${KICAD_SPICE_QA:-OFF}`,
  and a line in the usage comment)
- Create: `kicad-custom/docs/research/2026-12-09-feature-5-si-reflection.md` (copy of the research report),
  `kicad-custom/docs/plans/2026-12-09-si-reflection.md` (copy of this file)

- [ ] **Step 1:** `git -C /home/gabe/Documents/Project/KiCAD-Mods/worktrees/custom worktree add ../si-reflection -b feature/si-reflection custom/10.0`
- [ ] **Step 2:** Edit build.sh as above, then configure and build qa_spice:
  `KICAD_SPICE_QA=ON $NB kicad-custom/scripts/build.sh --reconfigure --no-install --target qa_spice`.
  Expected: `grep KICAD_SPICE_QA build/CMakeCache.txt` → `KICAD_SPICE_QA:BOOL=ON`; `build/qa/tests/spice/qa_spice` exists.
- [ ] **Step 3:** Record the qa_spice baseline:
  `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/spice/qa_spice --report_level=short > ../baseline-qa_spice.log 2>&1; echo exit=$? >> ../baseline-qa_spice.log`.
  Any failing cases in it are pre-existing and are excluded from later comparisons.
- [ ] **Step 4:** Commit (`git add kicad-custom/ && git commit -m "si: enable qa_spice in build.sh; plan and research"`).

### Phase 1: Circuit core and physics (no board, no feature 2/4; can run in parallel with Phase 3a)

### Task 1: Line, via and value maths

**Files:**
- Create: `common/si/si_models.h`, `common/si/si_models.cpp`
- Modify: `common/CMakeLists.txt` (add `si/si_models.cpp` to the list holding `transline_calculations/*.cpp`, line ~728)
- Test: `qa/tests/common/si/test_si_models.cpp`; `qa/tests/common/CMakeLists.txt` (add it)

**Interfaces:**
- Produces (`#include <si/si_models.h>`; `common/` is already on the include path):
```cpp
struct SI_LINE_MODEL { double z0; double tdPerM; double rPerM = 0.0; };   // Ω, s/m, Ω/m
struct SI_PAIR_MODEL { SI_LINE_MODEL even, odd; };                       // rPerM equal in both
struct SI_RLGC       { double r = 0, l = 0, g = 0, c = 0; };              // per metre
struct SI_MAXWELL    { SI_RLGC self, mutual; };                           // mutual.r = mutual.g = 0
struct SI_VIA_PARASITICS { double c, l; };                                // F, H
SI_RLGC    SiRlgc( const SI_LINE_MODEL& aLine );           // L=z0·τ, C=τ/z0, R=rPerM, G=0
SI_MAXWELL SiMaxwell( const SI_PAIR_MODEL& aPair );        // X11=(Xe+Xo)/2, X12=(Xe−Xo)/2 for L and C; R diag
SI_VIA_PARASITICS SiViaParasitics( double aLengthM, double aPadDiaM, double aAntipadDiaM,
                                   double aHoleDiaM, double aEpsR );
double SiCopperRPerM( double aWidthM, double aThicknessM, double aRho = 1.72e-8 );
std::optional<double> SiParseComponentValue( const std::string& aValue );
```

- [ ] **Step 1: Write the failing tests** (suite `SiModels`):
```cpp
BOOST_AUTO_TEST_CASE( RlgcFromZ0AndDelay ) {
    SI_RLGC p = SiRlgc( { 50.0, 6.6667e-9, 1.4 } );
    BOOST_CHECK_CLOSE( p.l, 3.33335e-7, 1e-3 ); BOOST_CHECK_CLOSE( p.c, 1.33334e-10, 1e-3 );
    BOOST_CHECK_EQUAL( p.r, 1.4 ); BOOST_CHECK_EQUAL( p.g, 0.0 ); }
BOOST_AUTO_TEST_CASE( MaxwellFromEvenOdd ) {    // Z0e 60 / 6.0 ns/m, Z0o 45 / 5.6 ns/m
    SI_MAXWELL m = SiMaxwell( { { 60, 6.0e-9 }, { 45, 5.6e-9 } } );
    BOOST_CHECK_CLOSE( m.self.l, 3.06e-7, 1e-3 );    BOOST_CHECK_CLOSE( m.mutual.l, 5.4e-8, 1e-3 );
    BOOST_CHECK_CLOSE( m.self.c, 1.12222e-10, 1e-2 ); BOOST_CHECK_CLOSE( m.mutual.c, -1.22222e-11, 1e-2 ); }
BOOST_AUTO_TEST_CASE( ViaParasiticsMatchCalculator ) {   // panel_via_size.cpp eq. 7.6 / 7.9
    SI_VIA_PARASITICS v = SiViaParasitics( 1.6e-3, 0.6e-3, 1.0e-3, 0.3e-3, 4.5 );
    BOOST_CHECK_CLOSE( v.c, 5.99508e-13, 1e-2 ); BOOST_CHECK_CLOSE( v.l, 1.29929e-9, 1e-2 ); }
BOOST_AUTO_TEST_CASE( CopperResistance ) { BOOST_CHECK_CLOSE( SiCopperRPerM( 0.35e-3, 35e-6 ), 1.40408, 1e-2 ); }
BOOST_AUTO_TEST_CASE( ParseComponentValue ) // table: "33"→33, "33R"→33, "4k7"→4700, "4R7"→4.7, "0R"→0, "1M"→1e6,
  // "1m"→1e-3, "100n"→1e-7, "100nF"→1e-7, "2.2u"→2.2e-6, "2.2µF"→2.2e-6, "10p"→1e-11, "33R 1%"→33 (first token),
  // "DNP"→nullopt, ""→nullopt; BOOST_CHECK_CLOSE( *v, expected, 1e-6 ) or !v.has_value()
```
- [ ] **Step 2:** Build `qa_common` → FAIL: `fatal error: si/si_models.h: No such file or directory`.
- [ ] **Step 3:** Implement in `common/si/si_models.cpp`.
  - Via: C = 55.51e-12·εr·T·D1/(D2−D1) and L = 200e-9·T·(ln(4T/d)+1), with SI inputs; cite `panel_via_size.cpp:250-258`.
  - Value parser: SI prefixes `p n u µ m k M G`, where `M` = mega and `m` = milli. `R`/`k`/`M` in the middle act as
    the decimal point (`4k7`). Trailing unit letters `F H Ω R` are ignored. Only the first whitespace-separated token
    is read.
- [ ] **Step 4:** `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/common/qa_common -t SiModels` → `*** No errors detected`.
- [ ] **Step 5:** Commit `si: line, via and value maths (common/si)`.

### Task 2: Circuit model and netlist writer

**Files:**
- Create: `common/si/si_circuit.{h,cpp}`, `common/si/si_netlist_writer.{h,cpp}`; add both to `common/CMakeLists.txt`
- Test: `qa/tests/common/si/test_si_netlist_writer.cpp`

**Interfaces:**
- Consumes: `SI_RLGC`, `SI_MAXWELL` (Task 1).
- Produces:
```cpp
struct SI_LINE        { int a, b; SI_RLGC p; double lengthM; std::string label; };      // TXL, ground-referenced
struct SI_COUPLED     { int a1, a2, b1, b2; SI_MAXWELL m; double lengthM; std::string label; };
struct SI_LUMPED      { enum class KIND { R, L, C } kind; int a, b; double value; std::string label; }; // 0 = ground
struct SI_STEP_SOURCE { int node; double vFrom, vTo, delay, tr1090, rs; std::string label; };
struct SI_SUBCKT      { std::string name, text; std::vector<int> nodes; std::string label; };  // IBIS
class SI_CIRCUIT {
public:
    int AddNode( const std::string& aName );  // >0; sanitised to [A-Za-z0-9_], runs of '_' collapsed (so the writer's
                                              // internal `<node>__v` can't collide), suffixed _1,_2… if taken
    const std::string& NodeName( int aNode ) const;   // 0 → "0"
    std::vector<SI_LINE> lines; std::vector<SI_COUPLED> coupled; std::vector<SI_LUMPED> lumped;
    std::vector<SI_STEP_SOURCE> sources; std::vector<SI_SUBCKT> subckts; std::vector<int> probes;
    double tStop = 0, tStep = 0; std::string title;
};
void SiLumpShortLines( SI_CIRCUIT& aCircuit, double aMaxTd );   // SI_LINE only; never SI_COUPLED
std::string SiWriteNetlist( const SI_CIRCUIT& aCircuit );
std::vector<std::string> SiProbeVectors( const SI_CIRCUIT& aCircuit );   // "v(<node>)" per probe
```
- **Netlist format** (pinned; numbers `{:.9g}`):

| Item | Emitted |
|---|---|
| header | `* <title>` |
| any element with a label | `* <label>` on the line before it |
| SI_LINE | `.model txl<k> txl R=<r> L=<l> G=<g> C=<c> length=1` once per distinct RLGC (k from 1); `Y<i> <a> 0 <b> 0 txl<k> LEN=<len>` |
| SI_COUPLED | `.model cpl<k> cpl R=<r> 0 <r> L=<l11> <l12> <l11> G=0 0 0 C=<c11> <c12> <c11> length=1`; `P<i> <a1> <a2> 0 <b1> <b2> 0 cpl<k> LEN=<len>` |
| SI_LUMPED | `R<i>`/`L<i>`/`C<i> <a> <b> <value>` |
| SI_STEP_SOURCE | `V<i> <node>__v 0 PWL(0 <from> [<delay> <from>] <delay+tr/0.8> <to>)` (bracketed pair only when delay > 0) and `RS<i> <node>__v <node> <max(rs,1e-3)>` |
| SI_SUBCKT | its text verbatim once per distinct name, then `X<i> <nodes…> <name>` |
| tail | `.tran <tStep> <tStop>`, `.save <probe vectors>`, `.end` |

- [ ] **Step 1: Failing tests** (suite `SiNetlistWriter`):
  - `WritesTxlAndSource`: a source on node `drv`, a 0.15 m line `drv`→`rcv`, 50 Ω to ground, probes {drv, rcv},
    tStop 8 ns, tStep 5 ps. Asserts:
    - the netlist contains `Y1 drv 0 rcv 0 txl1 LEN=0.15`, `V1 drv__v 0 PWL(0 0 1.25e-10 1)` (tr1090 = 100 ps,
      delay 0), `RS1 drv__v drv 50`, `.tran 5e-12 8e-09`, `.save v(drv) v(rcv)`;
    - its last line is `.end`.
  - `IdenticalLinesShareModel`: two equal-RLGC lines → exactly one `.model txl`.
  - `NodeNamesSanitisedAndUnique`: `AddNode("U1-4")`, `AddNode("U1/4")` → `U1_4`, `U1_4_1`.
  - `LumpShortLinesKeepsTotals`: a 1.2 mm line with l = 2e-7, c = 2.22222e-10, and aMaxTd = 10 ps → 0 lines; one L of
    2.4e-10 H; two C of 1.33333e-13 F.
  - `NoLtraOrXspice`: the output doesn't contain `ltra`, `LTRA` or `A1 `.
- [ ] **Step 2:** Build → FAIL (missing header).
- [ ] **Step 3:** Implement. Lumping replaces the line with series L (and series R, if r ≠ 0) between a and b, plus C/2
  at each end (G is always 0).
- [ ] **Step 4:** `qa_common -t SiNetlistWriter` → pass.
- [ ] **Step 5:** Commit `si: circuit model and ngspice netlist writer`.

### Task 3: Reflection physics in qa_spice (the spec's tests)

**Files:**
- Create: `qa/tests/spice/si_test_sim.{h,cpp}`, `qa/tests/spice/test_si_reflection.cpp`
- Modify: `qa/tests/spice/CMakeLists.txt` (add both files; add `${CMAKE_SOURCE_DIR}/common` to `include_directories`)

**Interfaces:**
- Consumes: `SI_CIRCUIT`, `SiWriteNetlist`, `SiLumpShortLines` (Task 2).
- Produces (test helper; it runs NGSPICE directly, like `test_netlist_exporter_spice.h:144-175`):
```cpp
struct SI_TEST_WAVES {
    std::vector<double> t; std::map<std::string, std::vector<double>> v;     // keyed by node name
    double At( const std::string& aNode, double aT ) const;                   // linear interpolation
    double Max( const std::string& aNode, double aT0, double aT1 ) const;
    double Min( const std::string& aNode, double aT0, double aT1 ) const;
    double FirstCrossing( const std::string& aNode, double aLevel ) const;    // NaN if none
};
SI_TEST_WAVES SiTestSimulate( const SI_CIRCUIT& aCircuit );
SI_TEST_WAVES SiTestSimulateText( const std::string& aNetlist, const std::vector<std::string>& aNodes );
SI_CIRCUIT SiTestLineCircuit( double aRs, double aRl, double aLengthM = 0.15, double aZ0 = 50,
                              double aTdPerM = 6.6667e-9 );   // 0→1 V, tr 100 ps; nodes "src" and "load"
```

- [ ] **Step 1: Failing tests** (suite `SiReflection`).
  - **Common setup** (all values checked with ngspice 44.2): source 0→1 V, tr1090 = 100 ps (125 ps PWL ramp), delay 0.
    Unless a row says otherwise:
    - line: Z0 = 50 Ω, τ = 6.6667 ns/m, 0.15 m (td = 1.0 ns), lossless;
    - simulation: tStep = 5 ps, tStop = 8 ns;
    - node names: `src` = line input, `load` = line output.
  - "open" = 1 GΩ.

| Test | Circuit | Assertions |
|---|---|---|
| `MatchedLineDoesNotRing` | Rs 50, RL 50 | `Max(load,0,8n) ≤ 0.510`; `abs(At(load,t)−0.5) ≤ 0.010` for t = 1.2…8 ns every 50 ps; same for `src` over 0.2…8 ns; `FirstCrossing(load,0.25)` = 1.0625 ns ± 10 ps |
| `MismatchedLoadReflection` (RL 25, 100, open → Γ −1/3, +1/3, +1) | Rs 50 | `At(load,2n)` = 0.5·(1+Γ) ± 0.01; `At(src,1.5n)` = 0.500 ± 0.005; `At(src,3n)` = 0.5·(1+Γ) ± 0.01; `At(load,2n)/0.5 − 1` = Γ ± 0.01 |
| `LowImpedanceSourceBounces` | Rs 10, RL open | `At(src,0.5n)` = 0.8333 ± 0.005; `At(load,1.5n)` = 1.6667, `At(load,3.5n)` = 0.5556, `At(load,5.5n)` = 1.2963, each ± 0.02 |
| `WidthStepReflects` | Rs 50; 0.075 m @ 50 Ω, then 0.075 m @ 75 Ω (same τ); RL 75 | `At(src,0.5n)` = 0.500 ± 0.005; `At(src,2n)` = 0.600 ± 0.006; `At(load,2n)` = 0.600 ± 0.006 |
| `ShuntCapacitanceDip` | Rs = RL = 50; 0.5 pF at the midpoint of two 0.075 m lines | `0.5 − Min(src,0.8n,1.6n)` = 0.050 ± 0.005 (= V_i·Z0·C / (2·T_ramp)) |
| `SeriesTerminationIsClean` | Rs 15 + lumped 35 Ω at the line input, RL open | `Max(load,0,8n) ≤ 1.02`; `At(load,2n)` = 1.00 ± 0.01; `At(src,1.5n)` = 0.50 ± 0.01; `At(src,3n)` = 1.00 ± 0.01 |
| `CopperLossDcDrop` | Rs = RL = 50, r = 10 Ω/m | `At(load,7.5n)` = 0.4926 ± 0.002 |
| `ShortLineLumpedMatchesTxl` | 0.075 m @ 50 Ω, then 1.2 mm @ 30 Ω (td 8 ps), then 0.075 m @ 50 Ω; Rs = RL = 50; tStop 4 ns; run as is and after `SiLumpShortLines(c, 10e-12)` | max over t = 0…4 ns (50 ps grid) of the src difference ≤ 0.005 (measured 0.0026) |
| `TxlMatchesLtra` | the RL 25 case, against a hand-written LTRA netlist in the test (`O1 src 0 load 0 lmod` / `.model lmod LTRA(len=1 R=0 L=5e-8 C=2e-11 G=0)` = TLINE_Z0 form with td = 1 ns) | at 20 points in 0…8 ns, the load difference ≤ 0.01 |
| `CoupledPairOddMode` | CPL Z0e 60 / τe 6.0 ns/m, Z0o 45 / τo 5.6 ns/m, 0.1 m; P source 0→1 V, N source 1→0 V, Rs 45 each; 90 Ω across the far end; vdiff = v(bp) − v(bn) | `max vdiff ≤ 0.52`; `abs(vdiff−0.5) ≤ 0.02` for t ≥ 0.8 ns; the vdiff zero crossing = 0.6225 ns ± 15 ps |
| `CoupledPairEvenModeDelay` | same CPL, both sources 0→1 V, Rs 60, 60 Ω to ground at each far end | `At(bp,2n)` = 0.50 ± 0.01; `FirstCrossing(bp,0.25)` = 0.6625 ns ± 15 ps |

- [ ] **Step 2:** `$NB kicad-custom/scripts/build.sh --no-install --target qa_spice` → FAIL (missing files), then FAIL
  on assertions until the helper works.
- [ ] **Step 3:** Implement the helper:
  - `ngspice->Clean()`, then `LoadNetlist`, `Run`, and a `wxMilliSleep(20)` loop while `IsRunning()`;
  - read `time` and `v(<node>)` with `GetRealVector`;
  - `BOOST_REQUIRE` that each vector is non-empty.
- [ ] **Step 4:** `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/spice/qa_spice -t SiReflection` → `*** No errors detected`.
- [ ] **Step 5:** Commit `si: reflection physics tests against libngspice (TXL/CPL)`.

### Task 4: Edge metrics

**Files:**
- Create: `common/si/si_waveform_metrics.{h,cpp}`; add it to `common/CMakeLists.txt`
- Test: `qa/tests/common/si/test_si_waveform_metrics.cpp`

**Interfaces:**
- Produces:
```cpp
struct SI_EDGE_METRICS { double vInitial = 0, vFinal = 0; double delay = NAN; double overshootPct = 0;
                         double ringbackPct = 0; double settling = NAN; };
SI_EDGE_METRICS SiMeasureEdge( const std::vector<double>& aT, const std::vector<double>& aV,
                               double aSourceT50, double aBandPct = 5.0 );
```
- **Definitions** (pinned):
  - vInitial = v.front(), vFinal = v.back(), swing = vFinal − vInitial.
  - delay = first crossing of vInitial + swing/2, minus aSourceT50.
  - overshoot % = the furthest excursion beyond vFinal in the edge's direction, as a % of |swing|.
  - ringback % = after that peak, the furthest excursion back past vFinal, as a % of |swing|.
  - settling = the last time with |v − vFinal| > aBandPct % of |swing|, minus aSourceT50.

- [ ] **Step 1: Failing tests** (suite `SiWaveformMetrics`):
  - `RisingEdge`: PWL points (0,0) (1.0n,0) (1.1n,1.2) (1.3n,0.9) (1.5n,1.0) (3n,1.0) sampled every 1 ps,
    aSourceT50 = 0. Expected: delay = 1.04167 ns ± 1 ps; overshoot 20.0 ± 0.1 %; ringback 10.0 ± 0.1 %;
    settling = 1.4 ns ± 1 ps.
  - `FallingEdge`: the same waveform mirrored (v → 1 − v) gives the same four numbers.
  - `FlatLine`: delay and settling are NaN; overshoot is 0; no crash.
- [ ] **Step 2:** Build → FAIL. **Step 3:** Implement. **Step 4:** `qa_common -t SiWaveformMetrics` → pass.
- [ ] **Step 5:** Commit `si: edge metrics`.

### Phase 2: Simulation service in the eeschema kiface

### Task 5: `SiSpiceRun` service

**Files:**
- Modify: `eeschema/sim/spice_simulator.h` (add `REPORTER* GetReporter() const { return m_reporter; }` and
  `SIM_STATE_LISTENER* GetSimStateListener() const { return m_stateListener; }`)
- Create: `eeschema/sim/si_spice_service.{h,cpp}`; add it to `eeschema/CMakeLists.txt` next to `sim/ngspice.cpp`
- Test: `qa/tests/spice/test_si_spice_service.cpp`

**Interfaces:**
- Produces:
```cpp
// Request  {"netlist": str, "vectors": [str], "timeout_s": num = 60}
// Response {"ok": bool, "error": ""|"no_simulator"|"busy"|"netlist"|"timeout"|"cancelled"|"no_results",
//           "message": str, "log": str, "time": [num], "vectors": {name: [num]}}
bool SiSpiceRun( const std::string& aRequestJson, std::string& aResponseJson, PROGRESS_REPORTER* aProgress );
```
- **Behaviour** (pinned):
  1. Get the simulator with `SIMULATOR::CreateInstance("ngspice")`; null → `no_simulator`.
  2. `try_lock` its mutex; failure, or `IsRunning()` → `busy`.
  3. Run inside an RAII guard. The guard saves the reporter, the listener and `CurrentPlotName()`, then installs a
     `WX_STRING_REPORTER` and its **own** listener.
  4. `LoadNetlist` returning false → `netlist`. Then `Run()`, and poll every 20 ms while `IsRunning()` (do-while):
     - `aProgress && !aProgress->KeepRefreshing()` → `Stop()` → `cancelled`;
     - past `timeout_s` → `Stop()` → `timeout`.
  5. The current plot is unchanged, or a requested vector is missing → `no_results`, with the message naming the
     vector and `log` filled.
  6. Read the vectors, then `destroy <new plot>` and `setplot <old plot>` (unless the old plot is `const`).
  7. The guard waits ≤ 1 s for its own listener's `SIM_IDLE`, so a late ngspice callback can't reach eeschema's frame.
     Then it restores the reporter and listener, also on exceptions.

- [ ] **Step 1: Failing tests** (suite `SiSpiceService`). They use the Task 3 helpers to build circuits.
  - `RunsTransient`: the matched-line circuit → ok; `vectors["v(load)"]` has the same length as `time`; its last
    value = 0.5 ± 0.01.
  - `RejectsBadNetlist`: netlist `"* bad\nQ1 a b\n.end"` → ok false; error is `netlist` or `no_results`; `log` is
    non-empty.
  - `RefusesWhileBusy`: a `std::thread` locks `GetMutex()` and holds it (released through a promise) → error `busy`.
    Don't lock from the test thread: `try_lock` on a mutex the same thread owns is undefined behaviour.
  - `LeavesOtherPlotsAndListener`:
    - run the RL 25 netlist with `SiTestSimulateText`, then record `CurrentPlotName()` and the length of `v(load)`;
    - set a counting `SIM_STATE_LISTENER` and a `WX_STRING_REPORTER`, call `SiSpiceRun`, then sleep 200 ms;
    - expected: count == 0; both getters return the test's objects; `CurrentPlotName()` is unchanged; `v(load)` has
      its old length.
  - `TimeoutStops`: the matched line with `.tran 1p 10u` and `timeout_s` 0.5 → error `timeout`; the call returns in
    < 5 s.
- [ ] **Step 2:** Build `qa_spice` → FAIL (missing header).
- [ ] **Step 3:** Implement as above.
- [ ] **Step 4:** `qa_spice -t SiSpiceService` → pass; `qa_spice -t SiReflection` still passes.
- [ ] **Step 5:** Commit `si: ngspice run service in the eeschema kiface`.

### Task 6: Kiface entry points and pcbnew client

**Files:**
- Modify: `include/kiface_ids.h`: append `KIFACE_SI_SPICE_RUN` and `KIFACE_SI_IBIS_SUBCKT` at the **end** of
  `KIFACE_ADDR_ID`, with doc comments giving the function-pointer types.
- Modify: `eeschema/eeschema.cpp:397`: add `IfaceOrAddress` cases returning `reinterpret_cast<void*>( &SiSpiceRun )` and,
  from Task 14, `&SiIbisSubckt`.
- Create: `pcbnew/si/si_spice_client.{h,cpp}`; add it to `pcbnew/CMakeLists.txt` in a new `PCBNEW_SI_SRCS` list.
- Test: `qa/tests/pcbnew/si/test_si_spice_client.cpp`; `qa/tests/spice/test_si_spice_service.cpp` (+1 case)

**Interfaces:**
- Produces:
```cpp
using SI_SPICE_RUN_FN   = bool (*)( const std::string&, std::string&, PROGRESS_REPORTER* );
using SI_IBIS_SUBCKT_FN = bool (*)( const std::string&, std::string& );
struct SI_RUN_RESULT { bool ok = false; wxString error, message, log; std::vector<double> time;
                       std::map<std::string, std::vector<double>> vectors; };
std::string   SiEncodeRunRequest( const SI_CIRCUIT& aCircuit, double aTimeoutS );
SI_RUN_RESULT SiDecodeRunResponse( const std::string& aJson );
SI_RUN_RESULT SiRunSpice( KIWAY& aKiway, const SI_CIRCUIT& aCircuit, PROGRESS_REPORTER* aProgress,
                          double aTimeoutS = 60 );   // KiFACE(FACE_SCH) null / no entry → error "no_simulator"
```

- [ ] **Step 1: Failing tests.**
  - qa_pcbnew `SiSpiceClient/EncodeDecode`: the request's `netlist` == `SiWriteNetlist(c)`, `vectors` ==
    `SiProbeVectors(c)` and `timeout_s` == 60. Decoding `{"ok":false,"error":"busy","message":"m","log":"l"}` gives
    ok false and error `busy`. Decoding a success with 3 time points and one vector fills both.
  - qa_spice `SiSpiceService/KifaceExportsEntryPoints`:
    `Kiface().IfaceOrAddress( KIFACE_SI_SPICE_RUN ) == reinterpret_cast<void*>( &SiSpiceRun )`.
- [ ] **Step 2:** Build `qa_pcbnew` and `qa_spice` → FAIL. **Step 3:** Implement.
- [ ] **Step 4:** `qa_pcbnew -t SiSpiceClient` and `qa_spice -t SiSpiceService` → pass.
- [ ] **Step 5:** Commit `si: kiface entry points and pcbnew client`.

### Phase 3: Board extraction (3a: Tasks 7–9 need nothing; 3b: Tasks 10–12 need feature 2 merged)

### Task 7: Move diff-pair coupling geometry into a shared file

**Files:**
- Create: `pcbnew/drc/diff_pair_coupling_geometry.{h,cpp}`
- Modify: `pcbnew/drc/drc_test_provider_diff_pair_coupling.cpp:66-160`: the bodies move verbatim, and the file calls
  the new functions. Add the source to `pcbnew/CMakeLists.txt`.
- Test: `qa/tests/pcbnew/si/test_diff_pair_geometry.cpp`

**Interfaces:**
- Produces: `bool DiffPairCommonParallelProjection( SEG p, SEG n, SEG& pClip, SEG& nClip );` and
  `bool DiffPairCommonParallelProjection( const PCB_ARC& p, const PCB_ARC& n, SHAPE_ARC& pClip, SHAPE_ARC& nClip );`

- [ ] **Step 1: Failing test.** `DiffPairGeometry/ClipsToOverlap`: p = (0,0)–(10 mm,0), n = (2 mm,0.3 mm)–(15 mm,0.3 mm)
  → returns true; `pClip.Length()` and `nClip.Length()` are both 8 mm ± 1 nm.
- [ ] **Step 2:** Build → FAIL. **Step 3:** Move the code (no behaviour change).
- [ ] **Step 4:** `qa_pcbnew -t 'DiffPairGeometry:DRCSkew:SkewMinimum*:DRCFalsePositiveRegressions:DRCFalseNegativeRegressions'`
  → pass.
- [ ] **Step 5:** Commit `drc: share diff-pair parallel projection helpers`.

### Task 8: Net topology (single nets)

**Files:**
- Create: `pcbnew/si/si_topology.{h,cpp}`; add it to `PCBNEW_SI_SRCS`.
- Create the fixture `qa/data/pcbnew/si/si_topology.{kicad_pcb,kicad_pro}`: 4-layer JLC04161H-7628 stackup (copy it from
  feature 2's fixture); SMD 0402 pads on F.Cu unless stated.
- Test: `qa/tests/pcbnew/si/test_si_topology.cpp`; `qa/tests/pcbnew/CMakeLists.txt`

**Interfaces:**
- Produces:
```cpp
enum class SI_NODE_KIND { PAD, VIA, JUNCTION, OPEN };
struct SI_TOPO_NODE { SI_NODE_KIND kind; const BOARD_CONNECTED_ITEM* item = nullptr; VECTOR2I pos;
                      PCB_LAYER_ID layer; std::vector<int> edges;
                      const PCB_VIA* via = nullptr; };   // VIA nodes, and PAD nodes with a via in the pad
struct SI_TOPO_EDGE { int a, b; int netCode; PCB_LAYER_ID layer; int width; int64_t length;  // nm
                      int partner = -1; int gap = 0; std::vector<const PCB_TRACK*> items; };
struct SI_TOPOLOGY  { std::vector<SI_TOPO_NODE> nodes; std::vector<SI_TOPO_EDGE> edges;
                      std::vector<const PAD*> unreachedPads; std::vector<wxString> warnings;
                      int NodeForPad( const wxString& aRefPad ) const; };   // "R2-1" → index or -1
SI_TOPOLOGY SiBuildTopology( const BOARD& aBoard, const std::vector<int>& aNetCodes, bool aDetectCoupling );
```
- **Rules** (pinned):
  - **Items:** `GetConnectivity()->GetNetItems( net, { PCB_TRACE_T, PCB_ARC_T, PCB_VIA_T, PCB_PAD_T } )`.
  - **Track ends.** A track end inside a pad or via on that layer attaches to that pad or via node. Otherwise ends
    merge by (position, layer).
  - **T-junctions.** An end that lies on another track's interior (within its width/2) splits that track there and
    becomes a JUNCTION.
  - **Edge lengths:** from the clipped `SHAPE_LINE_CHAIN` (`LENGTH_DELAY_CALCULATION::OptimiseTraceInPad` /
    `OptimiseTraceInVia`); arcs by arc length.
  - **Merging.** A degree-2 JUNCTION whose two edges have the same layer, width, net and partner state is removed, and
    its two edges are joined.
  - **Short edges.** Edges < 1 µm are dropped and their nodes merged.
  - **Vias.** A via inside a pad merges with that pad's node, which keeps it in `via`.
  - **Zones.** Teardrop zones (`IsTeardropArea()`) are ignored silently. Any other zone on the net adds the warning
    "Copper zone on <net> ignored".
  - **Dangling ends** become OPEN nodes.
  - **Unreached pads:** `unreachedPads` = pads not joined by copper to the rest of their own net.
- **Fixture nets** (all tracks 0.2 mm unless stated; coordinates in mm):

| Net | Geometry | Test → expected |
|---|---|---|
| STRAIGHT | R1.1 (0,0) → R2.1 (100,0), F.Cu, pad centre to pad centre | `Straight`: 2 PAD nodes, 1 edge, length 100.000 mm ± 1 µm |
| BENT | R3.1 (0,10) → (50,10) → (80,40) → R4.1 (80,70); a 0.0005 mm segment at the (50,10) corner | `BentRunMerged`: 1 edge, 50 + 30√2 + 30 = 122.426 mm ± 1 µm; `ZeroLengthDropped`: no edge < 1 µm |
| ARC | R5.1 → 90° arc with 10 mm radius → R6.1 | `ArcLength`: 1 edge, 15.708 mm ± 1 µm |
| VIA | R7.1 (0,20) → 30 mm F.Cu → through via 0.6/0.3 mm → 40 mm In2.Cu → via → 10 mm F.Cu → R8.1 | `ViaSplitsLayers`: 3 edges (30/40/10 mm on F/In2/F), 2 VIA nodes |
| TEE | U1.1 (0,30) → R9.1 (50,30) as one track; stub from (20,30) to R10.1 (20,40) | `TeeSplitsTrunk`: edges 20, 30 and 10 mm; one JUNCTION of degree 3 at (20,30) |
| NECK | R11.1 (0,50): 40 mm @ 0.3, then 5 mm @ 0.15, then 40 mm @ 0.3 → R12.1 | `NeckDownWidths`: 3 edges, widths 0.3/0.15/0.3, lengths 40/5/40 |
| STUB | R13.1 → 20 mm → dangling end | `DanglingStubOpen`: 1 PAD node and 1 OPEN node |
| VIP | R14.1 with a via at its centre → In2.Cu 30 mm → via at R15.1's centre | `ViaInPadMerges`: 1 edge; each pad node is also its via node (no separate VIA nodes) |
| UNROUTED | R16.1 and R17.1, no copper | `UnroutedPadReported`: `unreachedPads` has one of the two pads |
| ZONED | STRAIGHT's copy with a 5×5 mm F.Cu zone on the net, plus a teardrop | `ZonesIgnored`: exactly one warning, containing "ZONED" |

- [ ] **Step 1:** Write the fixture and the failing tests (suite `SiTopology`; expected values as in the table).
- [ ] **Step 2:** Build `qa_pcbnew` → FAIL. **Step 3:** Implement. **Step 4:** `qa_pcbnew -t SiTopology` → pass.
- [ ] **Step 5:** Commit `si: net topology extraction`.

### Task 9: Coupled spans

**Files:**
- Modify: `pcbnew/si/si_topology.cpp`
- Modify the fixture: add nets DP_P/DP_N to `si_topology.kicad_pcb`
- Test: `qa/tests/pcbnew/si/test_si_topology.cpp`

**Interfaces:**
- Consumes: `DiffPairCommonParallelProjection` (Task 7). Produces: `SI_TOPO_EDGE::partner` and `gap` (edge to edge, nm).
- **Rule** (pinned). With `aDetectCoupling`, P and N segments are coupled where all of these hold:
  - they are on the same layer;
  - the projection exists and is ≥ 0.1 mm;
  - the edge-to-edge gap is ≤ 3 × the wider width.
- Coupled pieces are split out of their tracks before runs are merged. Arcs couple only when concentric (±1 µm).
- **Fixture:**
  - Width 0.2 mm, gap 0.15 mm (0.35 mm between centres), on F.Cu.
  - P: U2.1 (0,60) → (50,60) → R18.1 (55,60).
  - N: U2.2 (0,60.35) → (50,60.35) → turns to R18.2 at (50,65).

- [ ] **Step 1: Failing tests** (suite `SiTopology`):
  - `DiffPairCoupledSpan`: exactly one P edge with `partner` ≥ 0. Its length and its partner's are both
    50.000 mm ± 1 µm; gap = 0.150 mm ± 1 µm. P has a 5 mm uncoupled edge, N a 4.65 mm one.
  - `CouplingOffKeepsRuns`: with `aDetectCoupling = false`, P has a single 55 mm edge.
- [ ] **Steps 2–4:** FAIL → implement → `qa_pcbnew -t SiTopology` passes.
- [ ] **Step 5:** Commit `si: coupled diff-pair spans`.

### Task 10: Line parameters from feature 2

**Files:**
- Create: `pcbnew/si/si_line_params.{h,cpp}`
- Modify, only if feature 2 merged without them: feature 2's `LINE_IMPEDANCE` result (`pcbnew` adapter `BOARD_IMPEDANCE`; feature 2 plan Task 2 already includes them). Add `z0_even`, `z0_odd`,
  `delay_even_ps_per_mm`, `delay_odd_ps_per_mm` (from the core's `Z0_E`, `Z0_O`, `UNIT_PROP_DELAY_EVEN/ODD`; ps/cm ÷ 10),
  plus `valid`/`error`.
- Test: `qa/tests/pcbnew/si/test_si_line_params.cpp`, on feature 2's JLC 4-layer fixture board.

**Interfaces:**
- Consumes: `BOARD_IMPEDANCE::GetReferenceLayers`, `BOARD_IMPEDANCE::Analyse`/`AnalyseTrack` → `LINE_IMPEDANCE` (feature 2; see §1).
- Produces:
```cpp
class SI_LINE_PARAMS_SOURCE {
public:
    virtual ~SI_LINE_PARAMS_SOURCE() = default;
    virtual std::optional<SI_LINE_MODEL> Single( PCB_LAYER_ID aLayer, int aWidth, wxString* aError ) const = 0;
    virtual std::optional<SI_PAIR_MODEL> Coupled( PCB_LAYER_ID aLayer, int aWidth, int aGap, wxString* aError ) const = 0;
};
class SI_STACKUP_LINE_PARAMS : public SI_LINE_PARAMS_SOURCE {      // feature 2 + DC copper R
public: SI_STACKUP_LINE_PARAMS( const BOARD& aBoard, bool aCopperLoss ); … };
class SI_FIXED_LINE_PARAMS : public SI_LINE_PARAMS_SOURCE {        // tests; exact (layer,width[,gap]) keys
public: void Set( PCB_LAYER_ID, int aWidth, SI_LINE_MODEL ); void SetPair( PCB_LAYER_ID, int aWidth, int aGap, SI_PAIR_MODEL ); … };
```
- **Conversions:**
  - tdPerM = delay_ps_per_mm × 1e-9.
  - rPerM = `SiCopperRPerM( width, t )`, where t is the thickness of the `BOARD_STACKUP` item whose
    `GetBrdLayerId()` is the layer (35 µm if none). rPerM = 0 when copper loss is off.

- [ ] **Step 1: Failing tests** (suite `SiLineParams`):
  - `StackupParamsConsistent`: F.Cu at feature 2's 50 Ω width → `SiRlgc(*Single(...))` satisfies:
    - √(l/c) = z0 and √(l·c) = tdPerM, both within 1e-6 relative;
    - z0 = 50 ± 1 (2 %).
  - `CopperLossToggle`: loss off → r = 0; loss on → r = `SiCopperRPerM(w, 35e-6)` ± 1e-9.
  - `CoupledEvenAboveOdd`: at feature 2's 90 Ω diff width and gap → `even.z0 > odd.z0 > 0` and 2·odd.z0 = 90 ± 2.
  - `ReportsUnanalysableLayer`: new fixture `qa/data/pcbnew/si/si_one_layer.kicad_pcb` (F.Cu only, so no
    reference) → `Single( F_Cu, 0.2 mm )` is nullopt, and `*aError` contains "F.Cu" and "0.2".
- [ ] **Steps 2–4:** FAIL → implement → `qa_pcbnew -t SiLineParams` passes.
- [ ] **Step 5:** Commit `si: line parameters from the impedance calculator`.

### Task 11: Endpoints and circuit builder

**Files:**
- Create: `pcbnew/si/si_setup.{h,cpp}`, `pcbnew/si/si_circuit_builder.{h,cpp}`
- Test: `qa/tests/pcbnew/si/test_si_circuit_builder.cpp`

**Interfaces:**
- Consumes:
  - `SI_TOPOLOGY` (Tasks 8–9), `SI_LINE_PARAMS_SOURCE` (Task 10);
  - `SiRlgc`, `SiMaxwell`, `SiViaParasitics` (Task 1);
  - `SI_CIRCUIT`, `SiLumpShortLines` (Task 2);
  - `SI_CHAIN` (declared here; filled by Task 13).
- Produces:
```cpp
enum class SI_ROLE { DRIVER, RECEIVER, OFF };   enum class SI_MODEL_KIND { SIMPLE, IBIS };
struct SI_IBIS_REF { wxString file, component, model; wxString corner = wxT( "typ" ); };
struct SI_ENDPOINT { wxString pad;  /* "U1-4" */  SI_ROLE role = SI_ROLE::RECEIVER;
                     SI_MODEL_KIND kind = SI_MODEL_KIND::SIMPLE; double rs = 25.0; double cIn = 2e-12;
                     std::optional<double> rTerm; double vTerm = 0.0; std::optional<double> rDiff; SI_IBIS_REF ibis; };
struct SI_SETUP { wxString net; bool diffPair = false; std::vector<SI_ENDPOINT> endpoints;
                  std::map<wxString, double> seriesValues; bool rising = true; double vHigh = 3.3;
                  double tr = 500e-12; bool copperLoss = true; };
struct SI_SERIES_PART { const FOOTPRINT* part; const PAD* a; const PAD* b; };
struct SI_CHAIN { std::vector<int> netCodes; std::vector<SI_SERIES_PART> parts; };
struct SI_BUILD_RESULT { SI_CIRCUIT circuit; std::map<wxString, int> padNodes; wxString error;
                         std::vector<wxString> warnings; };
class SI_IBIS_PROVIDER;   // Task 15
SI_SETUP        SiDefaultSetup( const BOARD&, const SI_TOPOLOGY&, const SI_CHAIN&, const wxString& aNet, bool aDiffPair );
SI_BUILD_RESULT SiBuildCircuit( const BOARD&, const SI_TOPOLOGY&, const SI_CHAIN&, const SI_SETUP&,
                                const SI_LINE_PARAMS_SOURCE&, const SI_IBIS_PROVIDER* aIbis = nullptr );
```
- **Rules** (pinned):
  - **Default driver:** the pad whose footprint has the most pads (ties: lowest reference, natural sort). Every other
    non-series pad is a RECEIVER.
  - **Node names:** `<REF>_<PAD>` for pads.
  - **Edges.**
    - An edge becomes an SI_LINE with the label `e<i> <layer> w=<mm> len=<mm> z0=<Ω> td=<ns>`.
    - A coupled edge pair becomes one SI_COUPLED. It uses the mean of the two lengths, and the mean width when the
      widths differ, with a warning if they differ by > 10 %.
    - An edge `Single`/`Coupled` can't analyse → error.
  - **Vias** (any node with `via` set). Its edges use layers L1 < … < Lk in stackup order; each layer gets its own
    circuit node.
    - Between consecutive layers: a π with T = `GetLayerDistance(Li, Li+1)`: C(T)/2, L(T) in series, C(T)/2.
    - Stubs: the barrel above L1 adds C(stub) on L1's node, the barrel below Lk on Lk's node. The barrel stops at the
      backdrill end layer if backdrilled. With k = 1 (a via used on one layer only), the whole barrel is stub.
    - Pad = `GetWidth(L1)`; antipad = pad + 2·`GetOwnClearance(L1)`; εr = thickness-weighted mean of the dielectrics
      in the via's full span.
  - **Endpoints.**
    - DRIVER → SI_STEP_SOURCE with delay = tr, from 0→vHigh (rising) or vHigh→0, and its rs. In a pair, the N pad of
      the same footprint gets the inverse edge.
    - RECEIVER → C cIn (none if 0); rTerm (if set) as an SI_STEP_SOURCE with vFrom = vTo = vTerm and rs = rTerm
      (not a probe); rDiff as an R between its P and N pads.
    - OFF → nothing.
  - **Probes:** every DRIVER or RECEIVER pad node.
  - **Simulation span:** tStop = max(5 ns, delay + 2·tr + 8·Σ edge td); tStep = tr/20. Then
    `SiLumpShortLines(c, tr/10)`.
  - **Errors** (no circuit): no DRIVER; no RECEIVER; non-empty `unreachedPads`. The message lists them as "R17-1".
- Test line parameters (`SI_FIXED_LINE_PARAMS`, r = 0):

  | Layer, width | Single: z0, τ | Pair (gap 0.15): even / odd |
  |---|---|---|
  | F.Cu or In2.Cu, 0.2 mm | 50 Ω, 6.0 ns/m | 60 Ω, 6.0 ns/m / 45 Ω, 5.6 ns/m |
  | 0.3 mm | 40 Ω | — |
  | 0.15 mm | 65 Ω | — |

- [ ] **Step 1: Failing tests** (suite `SiCircuitBuilder`, fixture `si_topology.kicad_pcb`):
  - `StraightLine`: 1 SI_LINE with lengthM 0.1, l = 3.0e-7, c = 1.2e-10. The source is on `R1_1` with rs 25 and
    delay 500 ps. One C of 2e-12 on `R2_1`. Probes {R1_1, R2_1}.
  - `ViaPiModel` (net VIA, tr 100 ps, so nothing is lumped): per via, two C of
    `SiViaParasitics(T,…).c / 2`, one L of `.l` and one stub C. T is computed in the test from `GetLayerDistance`, the
    via's 0.6/0.3 mm and its clearance.
  - `CoupledBecomesCpl`: DP pair → 1 SI_COUPLED, lengthM 0.05, `m.self.l` = 3.06e-7 ± 0.1 %.
  - `ShortEdgesLumped`: NECK with tr 500 ps: the 5 mm edge has td 30 ps < 50 ps, so 2 SI_LINEs plus a lumped L.
  - `RejectsIncompleteNet`: UNROUTED → error contains "R16-1" or "R17-1"; no lines.
  - `RequiresDriverAndReceiver`: STRAIGHT with both pads RECEIVER → error mentions "driver"; with R2-1 OFF → error
    mentions "receiver".
  - `GoldenStraight`: `SiWriteNetlist` of STRAIGHT equals `qa/data/pcbnew/si/si_topology_straight.cir`. The file is
    rewritten when `KICAD_SI_UPDATE_GOLDEN=1`.
- [ ] **Steps 2–4:** FAIL → implement → `qa_pcbnew -t SiCircuitBuilder` passes.
- [ ] **Step 5:** Commit `si: endpoints and circuit builder`.

### Task 12: Board → netlist → ngspice (end to end, the spec's tests on real copper)

**Files:**
- Create: `qa/data/pcbnew/si/si_line_50ohm.{kicad_pcb,kicad_pro}`. JLC04161H-7628 stackup; R1.1 (0,0) → 100 mm on F.Cu
  at feature 2's 50 Ω width → R2.1 (100,0). The `.kicad_pro` has the feature 2 profile "SE50".
- Create: the golden files `qa/data/pcbnew/si/si_line_50ohm_matched.cir` and `_open.cir`, produced by the test below.
- Test: `qa/tests/pcbnew/si/test_si_golden.cpp` (qa_pcbnew); `qa/tests/spice/test_si_reflection.cpp` (2 cases)

- [ ] **Step 1: Failing tests.**
  - qa_pcbnew `SiGolden/LineGoldenNetlists`. Build with `SI_STACKUP_LINE_PARAMS( board, true )` and setup vHigh 1.0,
    tr 100 ps, driver R1-1 with rs = the z0 that `Single()` returns:
    - (a) R2-1 rTerm = z0, cIn 0 → `_matched.cir`;
    - (b) R2-1 cIn 0, no rTerm → `_open.cir`.
    - Each netlist must equal its file byte for byte (`KICAD_SI_UPDATE_GOLDEN=1` rewrites).
  - qa_spice `SiReflection/BoardLineMatchedDoesNotRing`. Read `_matched.cir` from
    `KI_TEST::GetEeschemaTestDataDir() + "/../pcbnew/si/"`, and let t1 = `FirstCrossing(R2_1,0.25)`:
    - t1 is finite;
    - `Max(R2_1) ≤ 0.51`;
    - `abs(At(R2_1,t) − 0.5) ≤ 0.01` for t ≥ t1 + 0.2 ns;
    - `abs(At(R1_1,t) − 0.5) ≤ 0.01` for t ≥ 0.8 ns.
  - qa_spice `SiReflection/BoardLineOpenDoubles` (`_open.cir`): `At(R2_1, FirstCrossing(R2_1,0.5) + 0.2 ns)` =
    1.00 ± 0.02, and `Max(R2_1) ≤ 1.02`.
- [ ] **Step 2:** Run both suites → FAIL (no files).
- [ ] **Step 3:** Generate the goldens with `KICAD_SI_UPDATE_GOLDEN=1`. Read them and check by eye that:
  - the header comments give td ≈ 100 mm × feature 2's ps/mm;
  - each `Y` line has `LEN=0.1`.
- [ ] **Step 4:** `qa_pcbnew -t SiGolden` and `qa_spice -t SiReflection` → pass.
- [ ] **Step 5:** Commit `si: end-to-end golden netlists from a 50 ohm board`.

### Phase 4: Through series parts (needs feature 4 merged)

### Task 13: Chains through series parts

**Files:**
- Create: `pcbnew/si/si_chain.{h,cpp}`
- Modify: `pcbnew/si/si_circuit_builder.cpp` (series parts → SI_LUMPED)
- Fixture: `qa/data/pcbnew/si/si_chain.{kicad_pcb,kicad_pro}`:
  - U1.1 → 20 mm NET_A → R1 (0402, Value `33R`) → 30 mm NET_B → U2.1;
  - DP_P/DP_N through C1/C2 (`100n`), 20 mm before the caps and 20 mm after;
  - R2 (`0R`) on a third chain; R3 (`DNP`) on a fourth.
- Test: `qa/tests/pcbnew/si/test_si_chain.cpp`

**Interfaces:**
- Consumes: feature 4's chain lookup (feature 4 plan, Tasks 3 and 6, `pcbnew/xsignals/net_chains.h`):
  `BOARD::GetNetChains().ForNet( netCode )` → `NET_CHAIN` {`members` (end A first), `bridges`
  {`footprint`, `padA`, `padB`} in the same order, `terminalA/B`, `coupledChain`}. DNP parts never bridge (feature 4
  treats them as open), so R3 (`DNP`) leaves its chain split — the test expects that.
- Produces: `SI_CHAIN SiChainForNet( const BOARD& aBoard, int aNetCode );`. A net with no chain → {that net}, no parts.
- **Rules** (pinned):
  - The value is `SiParseComponentValue( Value )`, unless `SI_SETUP::seriesValues[ref]` overrides it.
  - By reference prefix: R → R, C → C, L → L. Anything else (FB, JP, …) → 0 Ω, with the warning "<ref> treated as a
    short".
  - 0 Ω → R of 1 mΩ.
  - Unparseable → error "Set a value for <ref>".
  - Series pads are never endpoints: `SiDefaultSetup` leaves them out.

- [ ] **Step 1: Failing tests** (suite `SiChain`):
  - `ChainThroughSeriesResistor`: NET_A → 2 nets, 1 part. The circuit has an R of 33 between `R1_1` and `R1_2`, and
    SI_LINEs of 0.02 m and 0.03 m. Endpoints are U1-1 and U2-1 only.
  - `ZeroOhmIsShort`: R2 → an R of 1e-3.
  - `UnparseableValueNeedsOverride`: R3 → error contains "R3". With `seriesValues["R3"] = 22` → an R of 22.
  - `PairThroughAcCaps`: DP → 2 C of 1e-7, and 2 SI_COUPLED of 0.02 m.
  (The physics of a series termination is pinned at circuit level by Task 3 `SeriesTerminationIsClean`.)
- [ ] **Steps 2–4:** FAIL → implement → `qa_pcbnew -t SiChain` passes.
- [ ] **Step 5:** Commit `si: simulate through xSignal chains (series parts)`.

### Phase 5: IBIS endpoints

### Task 14: IBIS subcircuit service

**Files:**
- Modify: `eeschema/sim/si_spice_service.{h,cpp}`, `eeschema/eeschema.cpp` (the `KIFACE_SI_IBIS_SUBCKT` case)
- Test: `qa/tests/spice/test_si_ibis.cpp`

**Interfaces:**
- Produces:
```cpp
// Request  {"file","component","pin","model" ("" = the pin's model),"role":"driver"|"receiver",
//           "corner":"typ"|"min"|"max","inverted":bool,"delay":s,"duration":s,"cache_dir":str}
// Response {"ok","error","message","subckt_name","subckt","pins":["GND","PIN"]}
bool SiIbisSubckt( const std::string& aRequestJson, std::string& aResponseJson );
```
- **Behaviour:**
  - It takes the same guard as `SiSpiceRun`, because KIBIS runs ngspice for Ku/Kd (`kibis.cpp:742`).
  - `KIBIS kibis( file )`, with `m_cacheDir = cache_dir`.
  - `KIBIS_PARAMETER` gets every corner from "corner".
  - A driver uses `KIBIS_WAVEFORM_RECTANGULAR` with `m_ton = m_toff = duration`, `m_delay = delay`, `m_cycles = 1` and
    `inverted`, then `writeSpiceDriver`. A receiver uses `writeSpiceDevice`.
  - Missing component, pin or model → ok false, with the message naming it.

- [ ] **Step 1: Failing tests** (suite `SiIbis`; fixture `qa/data/eeschema/ibis_v1_1.ibs`, component `Virtual`):
  - `DriverSubckt`: pin "4", model "Output" → ok; the subckt contains `.SUBCKT` and `subckt_name`; pins = [GND, PIN].
  - `ReceiverSubckt`: pin "3", model "Input" → ok.
  - `UnknownPinFails`: pin "99" → ok false, and the message contains "99".
  - `DriverIntoMatchedLineIsMonotonic`. Drive a 50 Ω / 1 ns line into 50 Ω with the pin-4 driver (delay 1 ns,
    duration 20 ns, tStop 10 ns) through `SiSpiceRun`; let v = v(load):
    - v(0.5 ns) = 0 ± 0.1 V;
    - the final v is in (0.1, 5.0] V (the model's typ [Voltage range] is 5.0 V);
    - between the 10 % and 90 % crossings, v never drops more than 1 % of the final value.
- [ ] **Steps 2–4:** FAIL → implement → `qa_spice -t SiIbis` passes.
- [ ] **Step 5:** Commit `si: IBIS subcircuit service`.

### Task 15: IBIS endpoints in the builder

**Files:**
- Create: `pcbnew/si/si_ibis_provider.{h,cpp}`
- Modify: `pcbnew/si/si_circuit_builder.cpp`
- Test: `qa/tests/pcbnew/si/test_si_circuit_builder.cpp`

**Interfaces:**
- Produces:
```cpp
class SI_IBIS_PROVIDER { public: virtual ~SI_IBIS_PROVIDER() = default;
    virtual std::optional<SI_SUBCKT> Subckt( const SI_IBIS_REF& aRef, const wxString& aPin, bool aDriver,
                                             bool aInverted, double aDelay, double aDuration, wxString* aError ) const = 0; };
class SI_KIWAY_IBIS_PROVIDER : public SI_IBIS_PROVIDER { public: SI_KIWAY_IBIS_PROVIDER( KIWAY&, const PROJECT& ); … };
```
- **Rules:**
  - The IBIS file path goes through `ExpandEnvVarSubstitutions`; a relative path is relative to the project folder.
  - The cache dir is `PATHS::GetUserCachePath()/si`.
  - Pin = the pad number.
  - An IBIS driver replaces SI_STEP_SOURCE, and an IBIS receiver replaces cIn. Each becomes an SI_SUBCKT on nodes
    {0, pad}.
  - aIbis null with an IBIS endpoint → error.

- [ ] **Step 1: Failing tests** (suite `SiCircuitBuilder`):
  - `IbisEndpointUsesProvider`: a fake provider returns `.SUBCKT fake GND PIN` text. STRAIGHT with R2-1 as an IBIS
    receiver → 1 SI_SUBCKT with nodes {0, node(R2_1)}, and no C on `R2_1`.
  - `IbisWithoutProviderFails`.
- [ ] **Steps 2–4:** FAIL → implement → `qa_pcbnew -t SiCircuitBuilder` passes.
- [ ] **Step 5:** Commit `si: IBIS endpoints`.

### Phase 6: UI

### Task 16: Saving setups in `.kicad_pro`

**Files:**
- Modify: `pcbnew/si/si_setup.cpp` (JSON)
- Modify: the project-file hook. Use the same mechanism feature 2 uses for `kicad_custom_impedance`, which has the same
  "absent when unused" requirement; if that lives in `common/project/project_file.{h,cpp}`, add the
  `kicad_custom_si` key the same way.
- Test: `qa/tests/pcbnew/si/test_si_settings.cpp`

**Interfaces:**
- Produces: `nlohmann::json SiSetupsToJson( const std::vector<SI_SETUP>& )` and
  `std::vector<SI_SETUP> SiSetupsFromJson( const nlohmann::json&, wxString* aWarning )`.
- **Shape:**
  - `{"version":1,"setups":[{"net","diff_pair","rising","v_high","tr","copper_loss","series":{ref:value},
    "endpoints":[{"pad","role","model","rs","c_in","r_term"|null,"v_term","r_diff"|null,
    "ibis":{"file","component","model","corner"}}]}]}`.
  - Version > 1 → no setups, with a warning, and the key is preserved on save.

- [ ] **Step 1: Failing tests** (suite `SiSettings`):
  - `SetupJsonRoundTrip`: every field round-trips.
  - `NewerVersionIgnored`.
  - `AbsentWhenUnused`: load `si_topology.kicad_pro` (no key), save it to a temp dir → the JSON has no
    `kicad_custom_si`.
  - `RoundTripThroughProjectFile`: store one setup, save, reload → equal.
- [ ] **Steps 2–4:** FAIL → implement → `qa_pcbnew -t SiSettings` passes;
  `qa_common -t ProjectFile` still passes.
- [ ] **Step 5:** Commit `si: save setups in the project file`.

### Task 17: Session logic (non-wx part of the dialog)

**Files:**
- Create: `pcbnew/si/si_session.{h,cpp}`
- Test: `qa/tests/pcbnew/si/test_si_session.cpp`

**Interfaces:**
- Consumes: Tasks 8–16.
- Produces:
```cpp
struct SI_PROBE_RESULT { wxString label; bool isDriver; std::vector<double> t, v; SI_EDGE_METRICS metrics; };
class SI_SESSION {
public:
    SI_SESSION( BOARD& aBoard, PROJECT& aProject );
    bool SetNet( const wxString& aNet, bool aDiffPair, wxString* aError );  // chain + topology + saved/default setup
    SI_SETUP& Setup();      const SI_TOPOLOGY& Topology() const;     const SI_CHAIN& Chain() const;
    SI_BUILD_RESULT Build( const SI_LINE_PARAMS_SOURCE&, const SI_IBIS_PROVIDER* ) const;
    std::vector<SI_PROBE_RESULT> Analyse( const SI_BUILD_RESULT&, const SI_RUN_RESULT& ) const;
    void SaveSetup();
};
```
- **Rules:**
  - `SetNet` reconciles a saved setup with the board: pads that no longer exist are dropped (warning), and new pads are
    added as receivers.
  - In pair mode, `Analyse` produces one probe per footprint with v = v(P) − v(N), labelled "U7 (diff)".
  - aSourceT50 = delay + tr/0.8/2.
- [ ] **Step 1: Failing tests** (suite `SiSession`, fixture `si_topology`):
  - `SetNetLoadsDefault`: STRAIGHT → 2 endpoints, driver R1-1.
  - `SavedSetupReconciled`: a saved setup lists R2-1 and R99-1 → R99-1 is dropped, with a warning.
  - `PairModeNeedsPartner`: STRAIGHT with aDiffPair → false, and the error mentions the complementary net.
  - `AnalyseDifferential`: DP with a canned `SI_RUN_RESULT` (v(R18_1) = 1, v(R18_2) = 0.2) → a diff probe of 0.8.
- [ ] **Steps 2–4:** FAIL → implement → `qa_pcbnew -t SiSession` passes.
- [ ] **Step 5:** Commit `si: analysis session`.

### Task 18: Action, tool and menu entry

**Files:**
- Create: `pcbnew/tools/si_tool.{h,cpp}`
- Modify:
  - `pcbnew/tools/pcb_actions.{h,cpp}` (`static TOOL_ACTION siReflectionAnalysis;`);
  - `pcbnew/menubar_pcb_editor.cpp:374` (after `boardStatistics`);
  - `pcbnew/pcb_edit_frame.cpp:~961` (`RegisterTool( new SI_TOOL )`);
  - `pcbnew/CMakeLists.txt`.
- Test: `qa/tests/pcbnew/si/test_si_session.cpp` (+1 case)

**Interfaces:**
- **Action:** `.Name( "pcbnew.SiTool.ReflectionAnalysis" )`, `.Scope( AS_GLOBAL )`,
  `.FriendlyName( _( "Reflection Analysis..." ) )`,
  `.Tooltip( _( "Simulate reflections on the selected net or differential pair with ngspice" ) )`,
  `.Icon( BITMAPS::simulator )`.
- **Tool:** `int SI_TOOL::ShowReflectionAnalysis( const TOOL_EVENT& )` creates or raises one modeless
  `DIALOG_SI_REFLECTION` (Task 19). The initial net is the first selected `BOARD_CONNECTED_ITEM`'s net, else the
  highlighted net, else none.
- [ ] **Step 1: Failing test:** `SiSession/ActionRegistered`: `ACTION_MANAGER::GetActionList()` contains
  "pcbnew.SiTool.ReflectionAnalysis".
- [ ] **Steps 2–4:** FAIL → implement (with a stub dialog for now) → pass; `pcbnew_kiface` builds.
- [ ] **Step 5:** Commit `si: Inspect > Reflection Analysis action`.

### Task 19: The dialog with plot

**Files:**
- Create: `pcbnew/dialogs/dialog_si_reflection.{h,cpp}`. It is built in code (no `.fbp`) as a `DIALOG_SHIM` subclass.
- Modify: `pcbnew/CMakeLists.txt`

**Interfaces:**
- Consumes: `SI_SESSION`, `SI_STACKUP_LINE_PARAMS`, `SI_KIWAY_IBIS_PROVIDER`, `SiRunSpice`, `SiWriteNetlist`.
- **Layout:**
  - Net choice plus a "Differential pair" checkbox; a chain line ("CLK → R12 → CLK_R").
  - Endpoint `wxGrid`: Pad | Role | Model | Rs / R term (Ω) | C in (pF) | R diff (Ω) | V term | IBIS file | IBIS model |
    Corner. Role and Model use choice editors.
  - Series grid: Ref | Value.
  - Stimulus row: Rising/Falling, V high, t_r, "Copper loss".
  - Buttons: Run, Export netlist…
  - Plot: `mpWindow` with `mpScaleX` "Time (ns)", `mpScaleY` "Voltage (V)", one `mpFXYVector` per probe (driver
    dashed) and an `mpInfoLegend`.
  - Below the plot: a metrics grid (Probe | Delay | Overshoot | Ringback | Settling ±5 %) and a log text.
- **Behaviour:**
  - Run → `SaveSetup` → `Build` → `SiRunSpice` with a `WX_PROGRESS_REPORTER` (cancellable) → `Analyse` → plot.
  - A build or run error shows in a `WX_INFOBAR`. "busy" reads: "The schematic simulator is running; try again when it
    finishes."
  - Export writes `SiWriteNetlist` text to `<net>.cir`.

- [ ] **Step 1:** Build `pcbnew_kiface` and `eeschema_kiface`: `$NB kicad-custom/scripts/build.sh --no-install`. Expected:
  the build succeeds.
- [ ] **Step 2: Manual check** (`kicad-custom --build-tree`, or under Xvfb with a screenshot for the review). Open
  `qa/data/pcbnew/si/si_line_50ohm.kicad_pro`, select the track and choose Inspect ▸ Reflection Analysis…
  - Run (defaults: 25 Ω driver, 2 pF receiver) → two curves; the receiver overshoots, and the table shows a
    non-zero overshoot.
  - Set Rs = 50 and R2-1 R term = 50, then Run → no overshoot (≤ 2 %).
  - Export netlist → `ngspice -b <file>` runs without errors.
  - With eeschema's simulator open on any schematic, run there, then here: both keep working.
- [ ] **Step 3:** Commit `si: reflection analysis dialog`.

### Phase 7: Wrap-up

### Task 20: Full verification and docs

**Files:** Modify `kicad-custom/docs/roadmap.md` (row 5 status), `kicad-custom/AGENTS.md` ("Current status").

- [ ] **Step 1:** `$NB kicad-custom/scripts/build.sh --no-install --tests` → the router/DRC/identity tests pass.
- [ ] **Step 2:** `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew --report_level=short`:
  - expected exit 0, no failures; at least the baseline's 1146 cases plus features 2/4's and the new Si* cases;
  - compare with `/home/gabe/Documents/Project/KiCAD-Mods/worktrees/baseline-qa_pcbnew.log`.
- [ ] **Step 3:** Run the full `qa_spice` and compare it with `baseline-qa_spice.log` (Task 0): no new failures. Then
  run `qa_common -t 'SiModels:SiNetlistWriter:SiWaveformMetrics:ProjectFile'` → pass.
- [ ] **Step 4:** Update the roadmap and AGENTS.md. Then write Gabriel's summary: the changes, the limitations
  (§1 Out of scope, constant copper R, via formulas ±20 %) and the Task 19 manual recipe. Then stop.
- [ ] **Step 5:** Commit `si: docs and status`.

### Stretch (only if Gabriel says yes to question 4; its own plan, not scheduled here)

Eye diagram, ~500 lines:
- `SI_PRBS_SOURCE`: a PRBS7 PWL at a given bit rate, with tr, N bits.
- `SiFoldEye( t, v, ui, offset ) → vector of 2-UI traces`, plus `SiEyeMetrics` (height and width at the eye centre).
- A plot tab drawing the traces overlaid.
- Tests: an ideal matched line gives an eye height = swing ± 2 %; an open stub of td = UI/2 closes the eye height by
  ≥ 30 %.
