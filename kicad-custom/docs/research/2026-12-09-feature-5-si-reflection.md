# Feature #5 (SI reflection analysis via ngspice): research notes

Tree: custom/10.0 (10.0.8 + fork); line numbers are for that tree. Master = upstream/master @ d74cd5af30 (2026-12-09);
10.0 = upstream/10.0 @ dcdc0f08d5 (10.0.9-rc1).

## TL;DR
Upstream has all the **engine** pieces and none of the **PCB** pieces:
- eeschema already drives libngspice, writes LTRA lines and converts IBIS to SPICE subcircuits (KIBIS).
- `common/` has a plot widget (mathplot).
- Nothing in master, 10.0 or GitLab extracts routed copper into a SPICE netlist, and no issue asks for it.
- The fork's libngspice 44.2 simulates LTRA, TXL and CPL correctly (checked by hand, §3).

**Recommendation:**
- Do extraction and netlist building in pcbnew.
- Run ngspice and KIBIS **inside the eeschema kiface** through two new `KIFACE_ADDR_ID` entry points.
- Model single lines as **TXL** and coupled pair sections as **CPL**. Not LTRA: it is ~30× slower on short segments
  and can't carry R and G together.

Biggest open dependency: series terminations (feature 4).

## 1. Upstream work
- **No PCB-side SI.**
  - `git grep -i 'ngspice\|spice\|ibis' upstream/master -- pcbnew` hits only the Allegro importer.
  - No simulator in `common/` or `kicad/cli`.
  - GitLab searches ("signal integrity", "reflection", "transmission line", "IBIS", "eye diagram", "TXL", "LTRA",
    "post-layout", "hyperlynx") find no request for it. Nearest: #8398 "FEM integrated into pcbnew" (open wishlist,
    2021), #12321 "Field solver integration" (closed 2022), #23610 (eeschema IBIS in/out pin, wishlist).
- **Reusable, all in 10.0:**
  - MR !1109 "SPICE: Add support for transmission lines" (2022-01).
  - MR !1159 "Ibis" (2022-06, "to be easily integrated to ngspice in the future"), plus !1304, !1329 (diff and PRBS)
    and !1339.
  - MR !2318 "IBIS 4.0/5.0 features" (2025-11).
- **MR !2176** "Ibis: update core model, don't use hardcoded stimuli" was **closed unmerged on 2026-11-13**. So KIBIS
  still simulates driver internals over the whole bitstream, and long PRBS eyes are slow.
- **Master only:** c4813ee934 and 1e24a966bf (IBIS `[Series]`), 86a39c32f3 (serialized ngspice callbacks), and the new
  simulator UI. Master has 90 commits in eeschema/sim, so keep fork edits there tiny.
- **Already in the fork:** 7e118fe56f (ngspice 46 changed the PULSE PER default, so always emit PER and NP),
  520451893c (CPL parsing, #22105), 75e4ed9efa (ControlledExit).
- **Prior art:** Z0 Suite (https://gitlab.com/egloff-studio/z0-suite, GPL-3.0 Python IPC plugin, Oct 2026) does TDR,
  crosstalk and a PRBS7 eye with its own lossless 1-D FDTD, without ngspice or IBIS. Its validation cases (stub notch,
  series-L) are worth copying. Antmicro's openEMS flow is a field solver (out of scope).

## 2. What exists in-tree
- **ngspice wrapper** `eeschema/sim/ngspice.{h,cpp}`:
  - dlopens libngspice (`init_dll`, 480-650); `LoadNetlist` → `ngSpice_Circ`; `Run()` = `bg_run` (349); vectors come
    back through `GetRealVector`.
  - `SIMULATOR::CreateInstance` (`spice_simulator.cpp:33-37`) is a **per-kiface static singleton**. libngspice has one
    global instance per process, and both kifaces share that process. A second NGSPICE compiled into pcbnew would
    re-run `ngSpice_Init` and steal eeschema's callbacks. **Don't link the sim sources into pcbnew.**
  - The fork loads system libngspice 44.2 (`NGSPICE_BUILD_VERSION=44.2`).
- **T-lines** `sim_model_tline.{h,cpp}`:
  - TLINE_Z0 → LTRA(l=td·Z0, c=td/Z0, len=1); TLINE_RLGC → LTRA (`sim_model.cpp:269-270`).
  - QA: `Tlines`, `qa/tests/spice/test_netlist_exporter_spice.cpp:109`.
  - Upstream bug: LTRA supports only RLC, RC, LC and RG, so RLGC with both r and g set is wrong.
- **IBIS** `eeschema/sim/kibis/` (~6.3k lines):
  - Mostly std:: C++, but it includes `widgets/wx_html_report_panel.h` and runs ngspice itself for Ku/Kd
    (`CreateInstance("ng-kibis")`, `kibis.cpp:742`).
  - `writeSpiceDriver`/`Device` emit `.SUBCKT <name> GND PIN` with an internal ideal supply (`kibis.cpp:1251,1353`).
    Diff variants emit `GND PIN_P PIN_N` (1396).
  - Drivers: DC, RECT, PRBS (PRBS7 only, kibis.h:129). Corners typ/min/max.
  - `GetComponent()->GetPin(padNumber)` maps IBIS pins directly to pad numbers.
  - Fixtures: `qa/data/eeschema/ibis_v1_1.ibs`, `ibis_v5_1.ibs`.
- **Fields:** eeschema uses `Sim.Library`, `Sim.Name` and `Sim.Ibis.{Pin,Model,Diff}` (`sim_library_ibis.h:36-38`).
  Non-private symbol fields reach footprints, but eeschema's IBIS model is one pin per symbol, which doesn't fit a
  multi-pin IC footprint.
- **Cross-kiface calls already exist:** `include/kiface_ids.h` and `IfaceOrAddress` (`eeschema.cpp:397`). pcbnew already
  calls `eeschema->IfaceOrAddress(KIFACE_NETLIST_SCHEMATIC)` (`pcbnew_jobs_handler.cpp:2383`).
  `KIFACE_FILTER_FOOTPRINTS` is the JSON-in/JSON-out pattern to copy.
- **Plot:** `common/widgets/mathplot.cpp` is common; `SIM_PLOT_TAB` is eeschema-only.
- **Board side:**
  - Connectivity: `CN_ITEM::Anchors()` and `ConnectedItems()` (`connectivity_items.h:156,234`); `FROM_TO_CACHE`.
  - Lengths: `LENGTH_DELAY_CALCULATION` + `PATH_OPTIMISATIONS` (`length_delay_calculation.h:72-85`); `StackupHeight`
    for via spans; pad-to-die length and delay (`pad.h:588-591`).
  - Diff-pair coupling: `commonParallelProjection` and `extractDiffPairCoupledItems` are static in
    `drc/drc_test_provider_diff_pair_coupling.cpp:66,108,295`.
  - Via L/C formulas are inline in the wx panel `pcb_calculator/calculator_panels/panel_via_size.cpp:250-258`.
  - `exporters/export_hyperlynx.cpp` already walks net geometry and the stackup.
  - Master's `drc/drc_chain_topology.{h,cpp}` (trunk/stubs, T-junction split) is a design reference; not in 10.0.

## 3. ngspice capability (system libngspice 44.2, batch runs from stdin)
- **LTRA (O)** is correct: a 50 Ω/1 V source on a 50 Ω line gave 0.500 V into 50 Ω, 1.000 V open and 0.333 V into
  25 Ω (Γ). But:
  - `len` is model-only (an instance `LEN=` errors), so each segment needs its own `.model`.
  - It handles RLC, RC, LC and RG only.
  - The time step is capped at the line delay: a 4-segment net with a 0.5 mm piece took **6.2 s, against 0.2 s for TXL**.
- **TXL (Y)** `Y1 a 0 b 0 mod LEN=…`: constant RLGC, recursive convolution, transient only. Lossless and RLGC are
  correct, short segments are fine, and peaks equal LTRA's.
- **CPL (P)** `P1 a1 a2 0 b1 b2 0 mod LEN=…`: Maxwell R/L/G/C matrices, up to 8 lines, transient only. Odd-mode into
  100 Ω is correct; 0.5 mm segments are fine.
- None of the three has frequency-dependent loss (manual §6.4.2), so use R and G at f_knee = 0.35/tr.
- XSPICE `tline`, `cpline`, `mlin` and `cpmlin` are ngspice 45+ and absent from 44.2's `.cm` files.

## 4. Gaps vs the spec
1. **No net/pair → segment extractor** (layer, width, length, coupled spans, topology with stubs and T-junctions).
2. **No per-segment model.** Feature 2 gives Z0, delay, Z0e/Z0o and odd/even delay. Missing: R and G (from the
   calculator's `LOSS_CONDUCTOR`/`LOSS_DIELECTRIC`, dB at FREQUENCY, or ρ/(w·t)) and the CPL matrix conversion.
3. **No headless via model** (barrel L, pad/antipad C, unused stub).
4. **No PCB endpoint description** (role, IBIS file/component/model, simple Thevenin source, receiver RC).
5. **No pcbnew UI or plot**, and no sim service that pcbnew can call.

## 5. Recommended approach and architecture
- **pcbnew, new `pcbnew/si/`:**
  - `SI_NET_TOPOLOGY`: a graph from CN items. Nodes are pads, vias and junctions; edges are merged same-layer,
    same-width track/arc runs. It reuses the pad/via clipping in LENGTH_DELAY_CALCULATION, splits mid-segment Ts, and
    marks coupled spans with the DRC coupling helper (moved to a shared file).
  - `SI_SEGMENT_MODEL`: feature 2 `Analyse(layer, w[, gap])` → RLGC.
    - Single line: L = Z0·τ, C = τ/Z0, R = 2·Z0·α_c, G = 2·α_d/Z0 at f_knee.
    - Pair: L_e/o = Z0e/o·τe/o and C_e/o = τe/o/Z0e/o, then L11 = (Le+Lo)/2, L12 = (Le−Lo)/2, C11 = (Ce+Co)/2,
      C12 = −(Co−Ce)/2.
    - Edges with td < tr/10 become lumped LC π sections.
  - `SI_VIA_MODEL`: a π (C/2, L, C/2) over the traversed span, plus the stub C. Uses the calculator's formulas (moved to
    a pure common function) and `StackupHeight`.
  - `SI_NETLIST_BUILDER`: pure text output (TXL/CPL, via π, endpoint subckts, `.tran`, `.save`), so golden tests work.
  - `SI_TOOL`: a dialog or dock with net/pair pick, endpoint table, stimulus (tr, bit rate) and mathplot plots.
- **eeschema kiface:** two additive entry points in `kiface_ids.h` and `eeschema.cpp`.
  - `KIFACE_SPICE_RUN`: JSON {netlist, vectors, tstop} → {time, vectors, log, error}. It takes the `SIMULATOR` mutex,
    refuses while the sim frame is running, then calls `LoadNetlist` → `Command("run")` → `GetRealVector`.
  - `KIFACE_IBIS_SPICE`: JSON {file, component, pin, model, role, waveform, corner} → subckt text.
  - pcbnew reaches both through `Kiway().KiFACE(FACE_SCH)->IfaceOrAddress()`. This also works standalone, as the
    netlist job does.
- **Rejected:** spawning `ngspice -b -r raw` (crash-isolated, but needs the CLI binary and rawfile parsing; keep it as
  a QA helper), and moving NGSPICE and KIBIS into kicommon (cleaner, but a large diff against master's sim churn).
- **Eye diagram (stretch):** run a PRBS source over a long `.tran` and fold it modulo the UI into a density image.
  Default to an ideal PWL PRBS source, because KIBIS PRBS is slow (!2176).

## 6. Key files
- **New:** `pcbnew/si/{si_net_topology,si_segment_model,si_via_model,si_endpoint,si_netlist_builder}.{h,cpp}`,
  `pcbnew/tools/si_tool.{h,cpp}`, `pcbnew/dialogs/dialog_si_reflection{,_base}.{h,cpp,fbp}`,
  `eeschema/sim/kiface_spice_service.{h,cpp}`.
- **Edited:** `include/kiface_ids.h`, `eeschema/eeschema.cpp`, `pcbnew/tools/pcb_actions.{h,cpp}`,
  `pcbnew/menubar_pcb_editor.cpp`, both CMakeLists.
- **Refactored:** the coupling helpers out of `drc_test_provider_diff_pair_coupling.cpp`; via L/C out of
  `panel_via_size.cpp`.
- **Tests:** `qa/tests/pcbnew/test_si_*.cpp`, `qa/data/pcbnew/si_*.kicad_pcb`, `qa/tests/spice/test_si_reflection.cpp`.

## 7. Test plan sketch
- **Extractor (qa_pcbnew, no ngspice), each with a golden netlist:** a 100 mm track → one edge of 100 mm ± 1 µm; a
  via → 2 edges plus a via of the right span; a T-stub → the right topology; a neck-down → 2 widths; a diff pair →
  the right coupled and uncoupled spans.
- **Numeric (qa_spice, which already links eeschema and libngspice), on builder output for fixture boards:**
  - **A matched 50 Ω line doesn't ring.** Width from feature 2, Rs = RL = 50 Ω, tr = 100 ps. Pass: overshoot < 2 %, no
    zero-crossings of v − v_final after 3·td, and arrival = length × ps/mm ± 1 step.
  - **A mismatch gives the expected reflection.** RL = 25 Ω, 100 Ω or open: plateau (1+Γ)/2·V within 2 %, and the echo
    reaches the source at 2·td. Rs = 10 Ω with an open load: the first three bounce-diagram levels.
  - A 50→75 Ω width step: the source goes from 0.5 V to 0.6 V at 2·td1.
  - Via dip ≈ Z0·C/(2·tr) within 10 %.
  - A short edge lumped and as a line agree within 1 %. TXL equals LTRA on a lossless net.
  - A CPL pair terminated at 2·Z0o doesn't ring.
- **IBIS:** a fixture driver into a matched line gives a monotonic edge, and DC levels at the model's typ range.

## 8. Dependencies and size
- **Feature 2 (hard):** needs `Analyse(layer, w[, gap]) → {Z0, Z0e, Z0o, τ, τe, τo, α_c, α_d}` and the reference
  layers; ask now for the loss outputs and odd/even delays. The only fallback (profile delay + target Z) is valid
  only at the profile width.
- **Feature 4 (soft):** source-series terminations split the net, so real boards need SI to follow the xSignal chain.
- **Size:** ~3–3.5k lines over 2–3 weeks. The eye adds ~500 lines and 3–4 days.
  Split: topology ~700, segment/via/netlist ~600, KIWAY service ~300, endpoints+IBIS ~400, UI+plot ~900, tests ~700.

## 9. Open questions for Gabriel
1. **Endpoints.** Simple models by default (Thevenin V/Rs/tr; receiver R‖C) with IBIS optional, or IBIS only? Should
   the IBIS file come from the schematic's `Sim.Library`/`Sim.Name`, or from new footprint fields?
2. **Series terminations.** Wait for feature 4 (simulate across 2-pin series parts), or ship net-only first with a
   per-endpoint series R?
3. **Losses.** Is constant R/G at f_knee OK for v1? TXL/CPL have no skin effect.
4. **Where it runs.** In-process through the eeschema kiface (recommended), or an external `ngspice` process?
5. **UI.** A dialog with a plot, or a dockable panel like feature 2?

Sources: GitLab REST issue/MR searches (2026-12-09); ngspice manual "Version 47+" §6.2, §6.4, §8.5
(https://ngspice.sourceforge.io/docs/ngspice-manual.pdf); local ngspice 44.2 runs; upstream git history;
https://forum.kicad.info/t/z0-suite-0-99-3-a-test-release-of-an-impedance-and-signal-analysis-plugin-for-kicad-10/72139
