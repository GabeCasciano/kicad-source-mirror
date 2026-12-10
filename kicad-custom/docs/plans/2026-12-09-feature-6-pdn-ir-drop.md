# Feature 6: PDN DC IR-drop analysis — design summary, questions, plan

Status: **approved with all defaults** (Gabriel, 2026-12-09). Branch `feature/pdn-ir-drop` from `custom/10.0`.
Inputs: roadmap item 6, `kicad-custom/AGENTS.md` working rules, the upstream research
(`scratchpad/research/feature-6-pdn-ir-drop.md`; copied into the fork in Task 1). Upstream has no
DC IR-drop solver on master or 10.0 and no open MR (MR !1210, sparselizard/PETSc/gmsh, closed unmerged).

## 1. Design summary

**What Gabriel gets**
- A dockable **IR Drop** panel in the PCB editor (an AUI pane like the Net Inspector), from View ▸ Panels ▸ IR Drop
  or Inspect ▸ IR Drop Analysis. Hidden by default.
- **Setup in the panel.** Each board can hold several named analyses (e.g. "3V3 rail"): power net, optional return
  net (GND), temperature (ρ scaled with α = 0.00393/K), via plating thickness, mesh size. Select footprints or pads
  on the canvas and click **+ Source** or **+ Sink**; a whole footprint means all its pads on the net. Sources take
  volts (pre-filled from the net name: +3V3 → 3.3); sinks take amps and an optional minimum voltage.
- **Run** works in the background with progress and Cancel in the panel. Out-of-date zones get a refill prompt, as DRC does.
- **Tables:** sinks (part, current, worst-pad V, drop in mV and %, min V, PASS/FAIL; click zooms to the part);
  sources (current delivered); vias and PTH barrels by current (click zooms); totals (I, I²R loss, max |J| and
  where, unknowns, time). CSV export.
- **Canvas heatmap** of voltage drop or current density |J| (A/mm²), one copper layer at a time (follows the active
  layer, or pinned), with opacity, a colour bar and a value-under-cursor readout in the panel. Results and heatmap
  are labelled "out of date" once copper changes.

**Approach (the research's recommendation, kept).** A headless engine in `pcbnew/pdn/`: the net's copper per layer
(tracks, arcs, pads, vias, zone fills, copper shapes; unioned, never fractured) → constrained Delaunay mesh with
Ruppert refinement (CDT) → P1 FEM per layer with sheet conductance t/ρ, via and PTH barrels as resistors
R = ρh/(π(d+t)·t) between layers, pads and via landings as equipotential super-nodes → Eigen `SimplicialLDLT`
(conjugate gradients + incomplete Cholesky above 1.5 M unknowns). Why: accurate on curves and necks (error O(h²)),
no heavy dependencies (they sank MR !1210), and QA drives the engine directly (a kicad-cli command is easy later).
Where I differ from the research:
- Setup lives in the docked panel, not a modal dialog (Gabriel's feature-2 taste).
- The heatmap is a raster drawn with `GAL::DrawBitmap`: one path for OpenGL and Cairo, smooth V interpolation
  (the research had per-triangle polygons with a Cairo fallback).
- Barrel length runs mid-copper to mid-copper. `BOARD_STACKUP::GetLayerDistance` counts outer copper fully and
  inner copper by half, so the 1.6 mm via target is 1.339 mΩ, not 1.37 mΩ.
- A sink with several pads splits its current equally and reports its worst pad (question 5).
- The setup is a top-level `.kicad_pro` key (feature-2 and rotated-grid convention), not a `NESTED_SETTINGS`.

**Third-party additions** (all GPLv3-or-later compatible, listed in `LICENSE.README`)
- **Eigen 3.4.0**, byte-identical from upstream master (`git checkout upstream/master -- thirdparty/eigen`;
  344 files, 6.1 MB) plus one `add_subdirectory`; it vanishes on the v11 rebase. MPL-2.0 (the AMD/LDL code was
  relicensed MPL-2.0 by T. Davis); the solver file builds with `EIGEN_MPL2_ONLY`. Only `pdn_solver.cpp` includes it.
- **CDT 2.1.0** (github.com/artem-ogre/CDT, 2026-11-16), about 12 headers, header-only and unmodified. MPL-2.0;
  bundled `predicates.h` is BSD-3-Clause, `portable_nth_element.hpp` Apache-2.0 WITH LLVM-exception.
  Only `pdn_mesher.cpp` includes it.

**Stored setup (versioned, backward-compatible).** Top-level `.kicad_pro` key
`"kicad_custom_pdn": {"version": 1, "analyses": [...]}`. Nothing in `.kicad_pcb`; results are never saved. Stock
KiCad 10 keeps unknown top-level keys on save (verified with `rotated_grid`). With no analyses the key is `{}` and
never marks a project modified; a newer version is kept verbatim and the panel goes read-only. Parts are found by
footprint UUID with the reference as fallback, so re-annotation doesn't break the setup. **Default behaviour:** no
analyses or panel closed → nothing computed or drawn; boards load and save as upstream (an inert `{}` key at most).

**v1 limits.** DC at one temperature (no electro-thermal coupling); one net per analysis plus the optional return
net; pads equipotential within their outline; leads in non-port PTH pads not modelled (barrel only, conservative);
no solder on pads; zone fills used as they are on the board.

**Risks.** (1) CDT's refinement is young (Ruppert landed in 2.0.0, Sep 2026; fixes to 2.1.0): 1 µm minimum edge,
Steiner cap, Cancel, and a robustness test on the 70 awkward fills in `bad_triangulation_case.kicad_pcb`. (2) Mesh
size on dense boards (100×100 mm plane at h = 0.5 mm ≈ 90 k triangles per layer, LDLT in seconds): coarser h,
CG fallback, Cancel. (3) Stale zone fills: refill prompt plus a warning. (4) Merge conflicts with feature 2, which
also adds a dock panel (`pcb_edit_frame`, menus, `pcbnew_settings`): small and mechanical.

**Size: large.** About 5–6 k new lines plus vendored code (engine ~2 k, UI ~1.5 k, tests ~1.8 k), 14 tasks in
six phases (0–5). Phases 1–3 (engine + QA, checkable without UI) are about 55% and can merge on their own.

## 2. Questions for Gabriel

Answer "defaults are fine" to take all five.

1. **Where sources and sinks are defined.**
   - Default: in the IR Drop panel (select parts → + Source / + Sink), saved in `.kicad_pro`.
   - Reason: no schematic or library edits, works on any board, and suits the docked-panel style.
     Footprint fields could become an import later.
2. **Return net.**
   - Default: optional per analysis, pre-filled with GND when that net exists. Sink voltage =
     V(power pads) − V(the same part's return pads), with the source's return pads at 0 V.
   - Reason: on 2-layer boards the GND drop is often as large as the rail's. It costs one extra
     solve and about 5% more code.
3. **Vendoring CDT 2.1.0 (MPL-2.0) next to Eigen from master.**
   - Default: yes.
   - Reason: a real mesh is needed for round pads and annuli. The Eigen-only raster grid needs
     about 10× the unknowns and staircases curves (the annulus test at 2% would fail).
4. **What v1 outputs.**
   - Default: panel tables, a 2-D canvas heatmap (drop and |J|) and CSV. No 3-D viewer overlay
     and no kicad-cli command.
   - Reason: a CLI in 10.0 needs the jobs plumbing (about 15% more). The engine is headless, so a
     CLI is an easy follow-up.
5. **Sinks with several pads.**
   - Default: split the current equally across the pads and report the worst pad. The
     alternative ties all pads together as one equipotential.
   - Reason: tied pads short the package and understate the drop under BGAs and QFNs. An equal
     split is the usual conservative default.

---

# PDN DC IR-Drop Analysis Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A DC IR-drop solver for one power net (plus optional return net) in kicad-custom's PCB editor, with sources/sinks set up and results shown in a dockable panel and a canvas heatmap.

**Architecture:** Headless engine `pcbnew/pdn/` (extract copper → CDT mesh → P1 FEM + via barrels → Eigen solve → field/result), driven by QA directly and by a thin wx panel. Setup persists in a top-level `.kicad_pro` key; nothing changes in `.kicad_pcb`.

**Tech Stack:** C++20/wxWidgets 3.2 (KiCad 10.0.8 fork), CMake + Ninja + mold + ccache, Boost.Test (`qa_pcbnew`, `qa_common`), Eigen 3.4.0 (from master), CDT 2.1.0.

**Spec:** `kicad-custom/docs/roadmap.md` item 6 + Design summary and question answers above + research `kicad-custom/docs/research/2026-12-09-feature-6-pdn-ir-drop.md` (copied in Task 1). Read `kicad-custom/AGENTS.md` first.

## Global Constraints

- Worktree `/home/gabe/Documents/Project/KiCAD-Mods/worktrees/pdn-ir-drop`, branch `feature/pdn-ir-drop` from `custom/10.0`, build dir `build/`. Every build goes through `../nice-build.sh kicad-custom/scripts/build.sh --no-install [--target <t>]` (one build at a time, niced). Never install; never touch `~/opt/kicad-rotgrid` or `~/opt/kicad-custom`.
- Tests: `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/<suite>/qa_<suite> -t <Suite>`; passing output is `*** No errors detected`.
- Default behaviour identical to upstream: no analyses / panel closed → nothing computed or drawn; no `.kicad_pcb` change; `.kicad_pro` key `kicad_custom_pdn` holds `{}` when unused and must not mark a project modified.
- `.kicad_pro` format: `"kicad_custom_pdn": {"version": 1, "analyses": [ {"name", "net", "return_net", "temperature_c", "resistivity_ohm_m", "plating_mm" (0 = board default), "mesh_max_edge_mm", "sources": [{"ref","uuid","pads":[...],"volts"}], "sinks": [{"ref","uuid","pads":[...],"amps","min_volts"?}]} ]}`. Version > 1 → kept verbatim, read-only.
- Physics defaults: ρ20 = 1.72e-8 Ω·m (KiCad's calculators), ρ(T) = ρ20·(1 + 0.00393·(T − 20)), T = 20 °C; plating default `BOARD_DESIGN_SETTINGS::GetHolePlatingThickness()` (0.020 mm); barrel R = ρ·h / (π(d + t)·t), d = `GetDrillValue()`, h mid-copper to mid-copper; slots use mid-plating perimeter π(w + t) + 2(l − w).
- Mesh defaults: max edge h = 0.5 mm (area cap √3/4·h²), min angle 20°, anchor edges h/4, min edge 0.001 mm, ≤ 3 M Steiner points; arcs polygonised at 0.01 mm `ERROR_INSIDE`.
- Engine headers (`pcbnew/pdn/*.h`) include no wx GUI, no Eigen, no CDT. Eigen only in `pdn_solver.cpp` (compiled with `EIGEN_MPL2_ONLY`), CDT only in `pdn_mesher.cpp`. Engine code never touches `BOARD` after `PdnPrepare`.
- Units: SI in results (V, A, Ω, W), |J| in A/mm², geometry IU (nm) until the mesher, mm doubles inside mesh/solver.
- Third-party code unmodified; Eigen byte-identical to `upstream/master:thirdparty/eigen`.
- New files carry KiCad's GPLv3-or-later header. No new icons (reuse an existing bitmap).
- Done means: all `Pdn*` suites pass; full `qa_pcbnew`/`qa_common` show no failures beyond `../baseline-pdn.txt`; `build.sh --tests` (PNS + rotated grid + identity) passes.
- Every commit message ends with:
  `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`
  `Claude-Session: https://claude.ai/code/session_01TnYqLYATbjcuKJAeUEfADd`

## Review Focus

1. **Zones edited but not refilled.** A run must never silently use stale fills: Run prompts to refill, and if that is declined the results carry a warning. Pinned in Task 7 `StaleZoneReported` and Task 8 `StaleZonesWarn`.
2. **Board edited after a run.** The results and the heatmap must be labelled out of date, never silently mismatched. Pinned in Task 11 `StaleAfterCopperChange`.
3. **Parts renamed, deleted, or with pads moved to another net after setup.** The user gets a named error, nothing crashes, and the other parts are still solved. Pinned in Task 8 `MissingPartReported`, `UuidBeatsReference` and `PartWithoutNetPadsReported`.
4. **Large or dense boards.** The editor stays responsive, Run can be cancelled, the mesh is capped, and huge systems fall back to conjugate gradients. Pinned in Task 4 `MeshCancel`, Task 5 `IterativeMatchesDirect`, Task 8 `CancelStopsRun`, plus the manual check in Task 13.
5. **Awkward real copper** (thermal spokes, fills with many holes, rotated pads, arcs). It must mesh without cracks or exceptions, and R must move the right way. Pinned in Task 4 `MeshHoleNoCrack`, Task 7 `ThermalReliefKeepsSpokes` and `RotatedPadAnchorArea`, Task 8 `ThermalReliefRaisesDrop`, and Task 9 `RealFillsMeshWithoutFailure`.

## File structure

| File | Responsibility |
|---|---|
| `include/project/pdn_settings.h`, `common/project/pdn_settings.cpp` | Setup data + JSON (common lib, no pcbnew types) |
| `include/project/project_file.h`, `common/project/project_file.cpp` | `m_PdnSettings` + one `PARAM_LAMBDA` |
| `pcbnew/pdn/pdn_problem.h` | Plain data: layers, anchors, barrels, sources, sinks |
| `pcbnew/pdn/pdn_mesher.{h,cpp}` | Polygon partition → CDT mesh with anchor tags |
| `pcbnew/pdn/pdn_solver.{h,cpp}` | FEM assembly, Eigen solve, post-processing |
| `pcbnew/pdn/pdn_board_model.{h,cpp}` | Stackup spans, barrel segments, copper/port extraction from `BOARD` |
| `pcbnew/pdn/pdn_analysis.{h,cpp}` | Settings → prepared problem(s) → `PDN_RESULT` |
| `pcbnew/pdn/pdn_field.{h,cpp}` | Per-layer V/|J| field: probe, raster, colormap |
| `pcbnew/pdn/pdn_panel_model.{h,cpp}` | wx-window-free presenter: rows, formatting, selection → setup, stale flag, CSV |
| `pcbnew/pdn/pdn_heatmap_item.{h,cpp}` | `EDA_ITEM` drawing the raster via GAL |
| `pcbnew/widgets/pdn_panel.{h,cpp}` | The AUI panel (code-built, no .fbp) |
| `thirdparty/eigen/`, `thirdparty/cdt/` | Vendored |
| `qa/tests/pcbnew/pdn/pdn_test_utils.{h,cpp}` | Synthetic problems, test boards, stackups S2/S4 |
| `qa/tests/pcbnew/pdn/test_pdn_*.cpp` | Suites `Pdn*` |
| `qa/data/pcbnew/pdn/pdn_demo.kicad_{pcb,pro}` | Demo/manual-test board (Task 9) |
| Touched: `thirdparty/CMakeLists.txt`, `LICENSE.README`, `pcbnew/CMakeLists.txt`, `qa/tests/pcbnew/CMakeLists.txt`, `pcbnew/pcb_edit_frame.{h,cpp}`, `pcbnew/pcbnew_settings.{h,cpp}`, `pcbnew/tools/pcb_actions.{h,cpp}`, `pcbnew/tools/board_editor_control.{h,cpp}`, `pcbnew/menubar_pcb_editor.cpp`, `qa/tests/common/test_project_file.cpp`, `kicad-custom/AGENTS.md`, `kicad-custom/docs/roadmap.md` | |

Test stackups (helper `PDN_TEST::SetStackup( BOARD&, STACKUP )`): **S2** = F.Cu 35 µm / core 1.53 mm / B.Cu 35 µm. **S4** = F.Cu 35 µm / 0.2 mm / In1 35 µm / 1.0 mm / In2 35 µm / 0.2 mm / B.Cu 35 µm. Sheet resistance at 35 µm: R□ = 0.491429 mΩ. Barrel d = 0.3 mm, t = 0.020 mm: ρ/A = 0.855458 mΩ per mm of span.

---

## Phase 0 — Setup

### Task 1: Worktree, baseline, notes

**Files:**
- Create: `kicad-custom/docs/research/2026-12-09-feature-6-pdn-ir-drop.md` (copy of the research), `kicad-custom/docs/plans/2026-12-09-pdn-ir-drop.md` (this document)
- Create (not committed): `/home/gabe/Documents/Project/KiCAD-Mods/worktrees/baseline-pdn.txt`

- [ ] **Step 1:** `git -C /home/gabe/Documents/Project/KiCAD-Mods/worktrees/custom worktree add ../pdn-ir-drop -b feature/pdn-ir-drop custom/10.0` → `git worktree list` shows it.
- [ ] **Step 2:** In the worktree: `../nice-build.sh kicad-custom/scripts/build.sh --no-install --tests`. Expected: build completes, no "tests FAILED" line (cold build ≈ 25 min; ccache is shared).
- [ ] **Step 3:** Baseline: `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew --report_level=short --color_output=no` and the same for `build/qa/tests/common/qa_common`; save both summaries and failing test names (`--log_level=error`) to `../baseline-pdn.txt`.
- [ ] **Step 4:** Copy the two docs; commit `kicad-custom: feature 6 (PDN IR drop) research and plan`.

## Phase 1 — Foundations

### Task 2: Eigen and CDT in the tree

**Files:**
- Create: `thirdparty/eigen/**` (from `upstream/master`), `thirdparty/cdt/{CMakeLists.txt,README.kicad.md,include/*}` plus the licence files shipped with 2.1.0 (CDT's `LICENSE` and the bundled-code licences added in 2.0.1, #231), copied as-is
- Modify: `thirdparty/CMakeLists.txt` (`add_subdirectory( cdt )`, `add_subdirectory( eigen )`, alphabetical), `LICENSE.README` (MPL 2.0 section: eigen, cdt; BSD-3: `thirdparty/cdt/include/predicates.h`; Apache-2.0: `thirdparty/cdt/include/portable_nth_element.hpp`), `qa/tests/pcbnew/CMakeLists.txt` (add `pdn/test_pdn_thirdparty.cpp`; link `eigen cdt`; `EIGEN_MPL2_ONLY` on that file)
- Test: `qa/tests/pcbnew/pdn/test_pdn_thirdparty.cpp`

**Interfaces:**
- Produces: CMake INTERFACE targets `eigen`, `cdt` (SYSTEM include dirs; CDT used header-only via `#include "CDT.h"`, `CDT_USE_AS_COMPILED_LIBRARY` never defined).

- [ ] **Step 1: Failing tests** (suite `PdnThirdParty`)
  - `EigenLdltSolvesSpd`: sparse K = [[4,−1,0],[−1,4,−1],[0,−1,4]], b = K·[1,2,3]ᵀ; `SimplicialLDLT<SparseMatrix<double>, Lower, AMDOrdering<int>>` → `info() == Success`, each xᵢ within 1e-12 of 1,2,3.
  - `CdtRefinesSquareWithHole`: 10×10 square, centred 2×2 hole; `insertVertices`, `insertEdges`, `toErase = collectOuterTrianglesAndHoles()`, `refineTriangles( VertInd(10000), RefinementCriterion::SmallestAngle, degToRad(20.), &toErase )`, `finalizeTriangulation( toErase )` → Σ triangle area = 96 ± 1e-9; every min angle ≥ 20° − 1e-6; no centroid inside the hole.
- [ ] **Step 2:** `../nice-build.sh kicad-custom/scripts/build.sh --no-install --target qa_pcbnew` → FAIL: `Eigen/SparseCholesky: No such file`.
- [ ] **Step 3:** `git checkout upstream/master -- thirdparty/eigen`. CDT: download the `2.1.0` tag archive into a fresh empty scratch directory, copy `CDT/include/*` and the licence files, unmodified. `README.kicad.md` names the tag, the commit sha, "unmodified, header-only". `thirdparty/cdt/CMakeLists.txt` = `add_library( cdt INTERFACE )` + `target_include_directories( cdt SYSTEM INTERFACE include )`.
- [ ] **Step 4:** Rebuild `qa_pcbnew`; `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t PdnThirdParty` → `*** No errors detected`. `git diff upstream/master --stat -- thirdparty/eigen` → empty.
- [ ] **Step 5:** Commit `pdn: vendor Eigen 3.4.0 (from master) and CDT 2.1.0`.

### Task 3: Setup stored in `.kicad_pro`

**Files:**
- Create: `include/project/pdn_settings.h`, `common/project/pdn_settings.cpp`
- Modify: `include/project/project_file.h` (member), `common/project/project_file.cpp` (param next to `rotated_grid`), `common/CMakeLists.txt` (source)
- Test: `qa/tests/common/test_project_file.cpp` (suite `ProjectFile`)

**Interfaces:**
- Produces:
```cpp
struct PDN_PART_SETTINGS { wxString m_Ref; wxString m_Uuid; std::vector<wxString> m_Pads; // empty = all pads on the net
                           double m_Value = 0.0;   // volts (source) or amps (sink)
                           std::optional<double> m_MinVolts; };
struct PDN_ANALYSIS_SETTINGS { wxString m_Name, m_Net, m_ReturnNet; double m_TemperatureC = 20.0;
    double m_ResistivityOhmM = 1.72e-8; double m_PlatingMm = 0.0; double m_MeshMaxEdgeMm = 0.5;
    std::vector<PDN_PART_SETTINGS> m_Sources, m_Sinks; };
class PDN_SETTINGS { public: static constexpr int VERSION = 1;
    std::vector<PDN_ANALYSIS_SETTINGS> m_Analyses;
    nlohmann::json ToJson() const;              // {} when empty; verbatim copy when read-only
    void FromJson( const nlohmann::json& );     // skips malformed entries, never throws
    bool IsReadOnly() const; };                 // loaded version > VERSION
// PROJECT_FILE: PDN_SETTINGS m_PdnSettings;
// m_params: PARAM_LAMBDA<nlohmann::json>( "kicad_custom_pdn", getter=ToJson, setter=FromJson, nlohmann::json::object() )
```

- [ ] **Step 1: Failing tests**
  - `PdnSettingsRoundTrip`: a `.kicad_pro` with one analysis (net `+3V3`, return `GND`, 40 °C, plating 0.025, source U1 pads ["2"] 3.3 V, sink U5 pads [] 0.8 A min 3.135) loads into the fields. Set the sink amps to 1.2, `SaveProject()`, then parse the JSON: `["kicad_custom_pdn"]["version"] == 1`, `...["sinks"][0]["amps"] == 1.2`, `["meta"]` intact. Reloading gives 1.2.
  - `PdnSettingsAbsentIsEmptyAndClean`: a file without the key → `m_Analyses.empty()`; `projectFile.SaveToFile( dir )` returns false and the file is byte-identical (same pattern as the existing no-change test).
  - `PdnSettingsNewerVersionKeptVerbatim`: `{"version": 2, "analyses": [...], "future": 1}` → `IsReadOnly()`, `m_Analyses.empty()`; after `SaveProject()` the saved key equals the original JSON exactly.
  - `PdnSettingsMalformedEntrySkipped`: two sinks, one with `"amps": "lots"` → one sink loaded, no throw.
- [ ] **Step 2:** `../nice-build.sh kicad-custom/scripts/build.sh --no-install --target qa_common` → FAIL (no `m_PdnSettings`).
- [ ] **Step 3:** Implement as in the interface. Defaults apply to absent fields; `min_volts` is written only when set.
- [ ] **Step 4:** `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/common/qa_common -t ProjectFile` → `*** No errors detected` (old and new cases).
- [ ] **Step 5:** Commit `pdn: per-project IR-drop setup in .kicad_pro (kicad_custom_pdn, version 1)`.

## Phase 2 — Engine on synthetic geometry

### Task 4: Mesher

**Files:**
- Create: `pcbnew/pdn/pdn_problem.h`, `pcbnew/pdn/pdn_mesher.{h,cpp}`, `qa/tests/pcbnew/pdn/pdn_test_utils.{h,cpp}`
- Modify: `pcbnew/CMakeLists.txt` (`PCBNEW_PDN_SRCS`, link `eigen cdt` PRIVATE to `pcbnew_kiface_objects`), `qa/tests/pcbnew/CMakeLists.txt`
- Test: `qa/tests/pcbnew/pdn/test_pdn_mesher.cpp`

**Interfaces:**
- Produces (`pdn_problem.h`):
```cpp
struct PDN_ANCHOR { int m_Id; SHAPE_POLY_SET m_Shape; };                    // equipotential area, IU
struct PDN_LAYER_GEOMETRY { PCB_LAYER_ID m_Layer; double m_ThicknessMm;
                            SHAPE_POLY_SET m_Copper; std::vector<PDN_ANCHOR> m_Anchors; };
struct PDN_BARREL { int m_AnchorA, m_AnchorB; double m_ConductanceS; KIID m_Item; VECTOR2I m_Pos; };
struct PDN_TERMINAL { std::vector<int> m_Anchors; wxString m_Pad; };         // anchors tied (one pad, all layers)
struct PDN_SOURCE { wxString m_Label; KIID m_Item; double m_Volts; std::vector<PDN_TERMINAL> m_Terminals; };
struct PDN_SINK { wxString m_Label; KIID m_Item; double m_Amps;               // < 0 = current injected (return net)
                  std::optional<double> m_MinVolts; std::vector<PDN_TERMINAL> m_Terminals; };
struct PDN_PROBLEM { wxString m_Net; double m_ResistivityOhmM; std::vector<PDN_LAYER_GEOMETRY> m_Layers;
                     std::vector<PDN_BARREL> m_Barrels; std::vector<PDN_SOURCE> m_Sources; std::vector<PDN_SINK> m_Sinks; };
```
- Produces (`pdn_mesher.h`):
```cpp
struct PDN_MESH_OPTIONS { double m_MaxEdgeMm = 0.5; double m_MinAngleDeg = 20.0; double m_AnchorEdgeFactor = 0.25;
                          double m_MinEdgeMm = 0.001; size_t m_MaxSteiner = 3'000'000; };
struct PDN_MESH { std::vector<VECTOR2D> m_Nodes; /* mm */ std::vector<std::array<int,3>> m_Tris;
                  std::vector<int> m_NodeAnchor; /* anchor id or -1 */ bool m_Cancelled = false; bool m_FullyRefined = true; };
PDN_MESH PdnMeshLayer( const PDN_LAYER_GEOMETRY&, const PDN_MESH_OPTIONS&, const std::function<bool()>& aCancelled = {} );
```
- Produces (`pdn_test_utils.h`): `PDN_TEST::Rect( x0, y0, x1, y1 )`, `Disc( c, r, 720 )`, `Ring( c, r_in, r_out, 720 )` (SHAPE_POLY_SET, mm args); `StripLayer()` = F.Cu 52×10 mm, t 0.035, anchors 0 = [0,1]×[0,10], 1 = [51,52]×[0,10].

- [ ] **Step 1: Failing tests** (suite `PdnMesher`)
  - `MeshCoversArea`: rectangle 52×10 mm, h = 0.5 → Σ area = 520 ± 1e-6 mm²; every triangle area ≤ 0.10826 + 1e-9; every min angle ≥ 20° − 1e-6.
  - `MeshHoleNoCrack`: 20×20 mm square with a 5×5 mm hole → area 375 ± 1e-6. Edges used by exactly one triangle form exactly 2 closed loops of total length 100 ± 1e-6 mm (this proves there is no slit). No centroid in the hole.
  - `MeshTagsAnchors`: `StripLayer()` → nodes with x ≤ 1 + 1e-9 are tagged 0; x ≥ 51 − 1e-9 tagged 1; all others −1; both counts > 0. Anchors that share three edges with the copper boundary must mesh.
  - `MeshAnchorEdgesFiner`: every mesh edge on the anchor-0 interior boundary (x = 1) ≤ 0.125 + 1e-9 mm.
  - `MeshCancel`: a callback that returns true → `m_Cancelled`, empty mesh.
- [ ] **Step 2:** Build `qa_pcbnew` → FAIL (`pdn/pdn_mesher.h` missing).
- [ ] **Step 3: Implement `PdnMeshLayer`.** The partition is in integer IU, so it is exact:
  1. Constraint segments are the copper outlines and holes plus each anchor ∩ copper.
  2. Drop anchor segments that overlap the copper boundary collinearly (int64 cross product).
  3. Split copper segments at anchor vertices lying on them (spatial hash).
  4. Subdivide copper segments to ≤ h and anchor segments to ≤ h·factor, convert to mm relative to the bbox origin, and pass them to CDT (`IntersectingConstraintEdges::TryResolve`, min distance to a constraint edge = `m_MinEdgeMm`).
  5. Refine: `collectOuterTrianglesAndHoles`, then refine by `SmallestAngle`, then by `LargestArea` (√3/4·h²) with the same `toErase` set and `m_MaxSteiner`, then finalize. If the second refine call is rejected by 2.1.0, seed a jittered h-grid of interior points before `insertEdges` and refine by angle only.
  6. Any `Unrefined` left over sets `m_FullyRefined = false`.
  7. Tag nodes with point-in-anchor (inclusive of edges).
  8. Check cancel between stages.
- [ ] **Step 4:** `qa_pcbnew -t PdnMesher` → `*** No errors detected`.
- [ ] **Step 5:** Commit `pdn: copper mesher (CDT + Ruppert) with anchor tagging`.

### Task 5: Solver and analytic plane cases

**Files:**
- Create: `pcbnew/pdn/pdn_solver.{h,cpp}` (`EIGEN_MPL2_ONLY` via `set_source_files_properties`)
- Modify: `pdn_test_utils.{h,cpp}` (`StripProblem()`, `AnnulusProblem()`, `LBendProblem()`, `TwoLayerBarrelProblem()`)
- Test: `qa/tests/pcbnew/pdn/test_pdn_solver.cpp`

**Interfaces:**
- Consumes: `PDN_PROBLEM`, `PDN_MESH`, `PdnMeshLayer` (Task 4).
- Produces:
```cpp
struct PDN_SOLVER_OPTIONS { size_t m_DirectLimit = 1'500'000; double m_IterativeTolerance = 1e-10; };
struct PDN_SOLUTION { bool m_Cancelled = false;
    std::vector<std::vector<double>> m_NodeVolts;          // [layer][node]; NaN on unpowered copper
    std::vector<std::vector<double>> m_TriJ;               // [layer][tri] |J| A/mm²
    std::vector<double> m_BarrelAmps;                      // per PDN_BARREL, A→B
    std::vector<double> m_SourceAmps;                      // per PDN_SOURCE
    std::vector<std::vector<double>> m_SinkTerminalVolts;  // [sink][terminal]
    std::vector<bool> m_SinkConnected;
    double m_LossWatts = 0, m_KclResidual = 0; size_t m_Unknowns = 0;
    std::vector<wxString> m_Errors; };
PDN_SOLUTION PdnSolve( const PDN_PROBLEM&, const std::vector<PDN_MESH>& /* parallel to m_Layers */,
                       const PDN_SOLVER_OPTIONS&, const std::function<bool()>& aCancelled = {} );
```

- [ ] **Step 1: Failing tests** (suite `PdnSolver`, h = 0.5 mm, ρ = 1.72e-8, t = 35 µm unless stated)
  - `StripResistance`: source anchor 0 at 3.3 V, sink anchor 1 at 1 A → sink V = 3.3 − 2.4571e-3 (drop within 0.5%); source amps = 1.0 (1e-9 relative); |J| in the triangle containing (26, 5) mm = 2.8571 A/mm² ± 0.5%; loss = 2.4571 mW ± 0.5%.
  - `AnnulusResistance`: copper disc r = 11 mm, source disc r = 1, sink ring 10–11 mm (720-gons). R = ΔV/I = 0.180093 mΩ ± 2%, and R ≤ 0.180093 × 1.001 (FEM approaches from below).
  - `LBendCornerSquares`: W = 5 mm, arms 20 mm beyond the 5×5 corner square, full-width end anchors → R/R□ − 8 = 0.559 ± 0.02 squares (Hastings' 0.56-square corner).
  - `TwoLayerBarrel`: F.Cu strip with the source at [0,1] and an anchor at [51,52]; a barrel G = 1/1.33879e-3 S to a B.Cu anchor at [51,52]; a B.Cu strip back to the sink at [0,1] → drop = 2·2.4571 + 1.3388 = 6.2530 mV ± 0.5%; barrel amps = 1.0 ± 1e-9.
  - `KirchhoffBalance`: strip with sources at both ends (3.3 V) and sinks of 0.3 A (middle anchor) and 0.7 A (quarter anchor) → Σ source amps = 1.0, `m_KclResidual` < 1e-9.
  - `SourcelessIslandReported`: a second, disjoint rectangle carrying a 0.5 A sink → that sink has `m_SinkConnected[1] == false`, `m_Errors` names its label, and the first sink's drop is still 2.4571 mV ± 0.5%.
  - `FloatingIslandIgnored`: a disjoint rectangle with no ports → solved, its nodes NaN, `m_Errors` empty.
  - `IterativeMatchesDirect`: `StripResistance` with `m_DirectLimit = 0` → the same drop within 0.1%.
- [ ] **Step 2:** Build → FAIL (`pdn_solver.h` missing).
- [ ] **Step 3: Implement `PdnSolve`.**
  - **Unknowns.** Union-find over (layer, node). Nodes tagged with an anchor merge into that anchor; anchors of one terminal merge; anchors that overlap merge.
  - **Element stiffness.** Per triangle, add g·½cot θ_k to edge (i, j), with g = t/ρ (t and ρ in metres).
  - **Barrels and ports.** Barrels add G between anchor unknowns. Sources are Dirichlet. Each sink adds −I/n to the RHS of each of its n terminals.
  - **Islands.** Components come from triangle edges plus barrels. A component with no Dirichlet unknown is skipped; each of its sinks gets `connected = false` plus an error.
  - **Solve.** Reduce K_ff·u = f − K_fd·u_d. Use LDLT (AMD) when n ≤ `m_DirectLimit`, otherwise `ConjugateGradient<…, Lower|Upper, IncompleteCholesky<double, Lower, AMDOrdering<int>>>`.
  - **Post-processing.**
    - Source amps are the reactions.
    - KCL residual = |ΣI_src − ΣI_sink| / ΣI_sink.
    - |J| = |∇V| / ρ_mm (ρ_mm = ρ·1e3 Ω·mm).
    - Loss = Σ V_s·I_s − Σ V_k·I_k.
  - Check cancel between assembly, factorisation and post-processing.
- [ ] **Step 4:** `qa_pcbnew -t PdnSolver` → `*** No errors detected`.
- [ ] **Step 5:** Commit `pdn: FEM solver (P1 sheets, barrels, super-nodes) with analytic plane tests`.

## Phase 3 — Engine on boards

### Task 6: Stackup spans and via/PTH barrels

**Files:**
- Create: `pcbnew/pdn/pdn_board_model.{h,cpp}` (barrel part)
- Modify: `pdn_test_utils.{h,cpp}` (`SetStackup( BOARD&, STACKUP::S2|S4 )`)
- Test: `qa/tests/pcbnew/pdn/test_pdn_barrel.cpp`

**Interfaces:**
- Produces:
```cpp
double PdnCopperSpanMm( const BOARD_STACKUP&, PCB_LAYER_ID aA, PCB_LAYER_ID aB ); // mid-copper to mid-copper
struct PDN_BARREL_SEGMENT { PCB_LAYER_ID m_Top, m_Bottom; double m_SpanMm; double m_ResistanceOhm; };
std::vector<PDN_BARREL_SEGMENT> PdnBarrelSegments( const BOARD_ITEM& aViaOrPad, const BOARD_STACKUP&,
                                                   const LSET& aLandedLayers, double aRhoOhmM, double aPlatingMm );
```
- Segment rules:
  - Segments join consecutive landed layers within `LayerPair()` (vias) or the pad's copper layers (PTH).
  - Unlanded layers in between add their span to the segment.
  - A segment touching a layer where `IsBackdrilledOrPostMachined()` is true is dropped.

- [ ] **Step 1: Failing tests** (suite `PdnBarrel`; tolerance 1e-6 relative unless stated; via drill 0.3 mm, plating 0.020 mm)
  - `CopperSpan`: S2 (F, B) = 1.565; S4 (F, In1) = 0.235, (In1, In2) = 1.035, (F, B) = 1.505 mm.
  - `ThroughViaTwoLayer`: S2, landed on F and B → 1 segment, R = 1.338791 mΩ.
  - `ThroughViaFourLayerAllLanded`: S4 → R = 0.2010326, 0.8853988, 0.2010326 mΩ.
  - `ThroughViaSkipsUnlandedLayers`: S4, landed on F and B only → 1 segment, R = 1.287464 mΩ.
  - `BlindVia`: S4, blind F→In1 → 1 segment, R = 0.2010326 mΩ.
  - `BackdrilledStubDropped`: S4 through via landed on all layers, tertiary drill 0.5 mm from `B_Cu` to `B_Cu` → segments F–In1 and In1–In2 only.
  - `PthPadBarrel`: S2, PTH pad drill 1.0 mm → R = 0.4200130 mΩ.
- [ ] **Step 2:** Build → FAIL. **Step 3:** Implement. **Step 4:** `qa_pcbnew -t PdnBarrel` → `*** No errors detected`.
- [ ] **Step 5:** Commit `pdn: stackup spans and via/PTH barrel model (blind, backdrill)`.

### Task 7: Copper and port extraction from a board

**Files:**
- Modify: `pcbnew/pdn/pdn_board_model.{h,cpp}` (extraction), `pdn_test_utils.{h,cpp}`. Add these test boards, all built in code:
  - `MakeStripBoard( ZONE_CONNECTION )`: S2, +3V3 zone 52×10 mm on F.Cu; U1 pad "1" 1×10 at x = 0.5; U2 pad "1" at x = 51.5; filled with `KI_TEST::FillZones`.
  - `MakeViaBoard( int aVias )`: S2. U1 SMD pad on F.Cu and U2 SMD pad on B.Cu, both at the origin, 1×1 mm for one via and 2×2 mm for four. Vias 0.3/0.6 mm sit inside the pads (one at the origin, or four at (±0.5, ±0.5)).
- Test: `qa/tests/pcbnew/pdn/test_pdn_extract.cpp`

**Interfaces:**
- Consumes: `PdnBarrelSegments` (Task 6).
- Produces:
```cpp
struct PDN_EXTRACTED { std::vector<PDN_LAYER_GEOMETRY> m_Layers; std::vector<PDN_BARREL> m_Barrels;
                       std::map<KIID, PDN_TERMINAL> m_PortPads;   // pad → its anchors (one per copper layer)
                       std::vector<KIID> m_StaleZones; };
PDN_EXTRACTED PdnExtractNet( const BOARD&, int aNetCode, const std::set<KIID>& aPortPads,
                             double aRhoOhmM, double aPlatingMm );
```
- What is extracted:
  - **Copper:** tracks, arcs, vias, pads, net-assigned copper shapes and zone fills on the net, per copper layer. Each goes through `TransformShapeToPolygon( poly, layer, 0, 0.01 mm, ERROR_INSIDE )`, zone fills through an `Unfracture()`d copy, all `BooleanAdd`-ed together. Never call `Fracture()`.
  - **Port pads:** one anchor per copper layer, the pad shape on that layer.
  - **Via and non-port PTH pad landings:** a disc of radius d/2 + t on each layer where the net copper covers that disc, plus barrels from `PdnBarrelSegments`.
  - **Stale zones:** any zone on the net with `NeedRefill()` or `!IsFilled()`.

- [ ] **Step 1: Failing tests** (suite `PdnExtract`)
  - `StripCopperArea`: F.Cu has one outline, area 520 mm² ± 0.5%; B.Cu has no copper.
  - `PortPadsBecomeAnchors`: ports {U1.1, U2.1} → each has one anchor on F.Cu of area 10 mm² ± 1%.
  - `RotatedPadAnchorArea`: U2 rotated 30° → anchor area 10 mm² ± 0.5%.
  - `OtherNetExcluded`: a GND zone on B.Cu → +3V3 extraction has no B.Cu copper.
  - `StaleZoneReported`: `zone->SetNeedRefill( true )` → `m_StaleZones` holds its KIID.
  - `ThermalReliefKeepsSpokes`: `MakeStripBoard( THERMAL )` → one outline on F.Cu, area below the FULL board's.
  - `NetCopperShapeIncluded`: a filled 5×5 mm +3V3 `PCB_SHAPE` on F.Cu straddling the strip edge (2.5 mm outside) → area = 520 + 12.5 mm² ± 0.5%.
  - `ViaLandingsAndBarrel`: `MakeViaBoard( 1 )` → one barrel, `m_ConductanceS` = 1/1.338791e-3 ± 1e-6 relative; its two anchors lie on F.Cu and B.Cu.
- [ ] **Step 2:** Build → FAIL. **Step 3:** Implement. **Step 4:** `qa_pcbnew -t PdnExtract` → `*** No errors detected`.
- [ ] **Step 5:** Commit `pdn: copper, port and via extraction from the board`.

### Task 8: Analysis runner (settings → result)

**Files:**
- Create: `pcbnew/pdn/pdn_analysis.{h,cpp}`, `pcbnew/pdn/pdn_field.h` (data only; behaviour in Task 10)
- Modify: `pdn_test_utils.{h,cpp}`. Add these test boards:
  - `MakeReturnStripBoard()`: the power strip on F.Cu plus an identical GND strip on B.Cu. U1 and U2 each have pad "1" (+3V3, F.Cu) and pad "2" (GND, B.Cu) at the strip ends.
  - `MakeTwoPadSinkBoard()`: source U1 pad over [0,1]; sink U2 with pad "1" over [25.5,26.5] and pad "2" over [51,52], all full width.
- Test: `qa/tests/pcbnew/pdn/test_pdn_analysis.cpp`

**Interfaces:**
- Consumes: `PDN_ANALYSIS_SETTINGS` (Task 3), `PdnExtractNet` (Task 7), `PdnMeshLayer` (Task 4), `PdnSolve` (Task 5).
- Produces:
```cpp
struct PDN_RUN_OPTIONS { PDN_MESH_OPTIONS m_Mesh; PDN_SOLVER_OPTIONS m_Solver; };
PDN_RUN_OPTIONS PdnOptionsFromSettings( const PDN_ANALYSIS_SETTINGS& );
struct PDN_PREPARED { PDN_PROBLEM m_Power; std::optional<PDN_PROBLEM> m_Return; PDN_RUN_OPTIONS m_Options;
                      std::vector<wxString> m_Errors, m_Warnings; std::vector<KIID> m_StaleZones; };
struct PDN_SINK_RESULT { wxString m_Label; KIID m_Item; double m_Amps; wxString m_WorstPad;
    double m_WorstVolts; double m_DropVolts; std::vector<std::pair<wxString,double>> m_PadVolts;
    std::optional<double> m_MinVolts; std::optional<bool> m_Pass; bool m_Connected = true; };
struct PDN_SOURCE_RESULT { wxString m_Label; KIID m_Item; double m_Volts; double m_Amps; };
struct PDN_BARREL_RESULT { KIID m_Item; VECTOR2I m_Pos; double m_Amps; };      // max |I| over its segments
struct PDN_RESULT { bool m_Cancelled = false; std::vector<wxString> m_Errors, m_Warnings;
    std::vector<PDN_SINK_RESULT> m_Sinks; std::vector<PDN_SOURCE_RESULT> m_Sources;
    std::vector<PDN_BARREL_RESULT> m_Barrels;                                   // sorted by |I| desc
    double m_TotalAmps = 0, m_LossWatts = 0, m_KclResidual = 0, m_MaxJ = 0;
    PCB_LAYER_ID m_MaxJLayer = UNDEFINED_LAYER; VECTOR2I m_MaxJPos; size_t m_Unknowns = 0; double m_Seconds = 0;
    std::shared_ptr<const PDN_FIELD> m_PowerField, m_ReturnField; };
PDN_PREPARED PdnPrepare( const BOARD&, const PDN_ANALYSIS_SETTINGS& );          // UI thread; reads BOARD
PDN_RESULT   PdnCompute( const PDN_PREPARED&, const std::function<bool(double)>& aProgress = {} ); // any thread; false = cancel
PDN_RESULT   PdnRun( const BOARD&, const PDN_ANALYSIS_SETTINGS&, const std::function<bool(double)>& aProgress = {} );
// PDN_FIELD (data): struct LAYER { PCB_LAYER_ID m_Layer; PDN_MESH m_Mesh; std::vector<double> m_NodeVolts, m_TriJ; };
//                   std::vector<LAYER> m_Layers; double m_NominalVolts;
```
- Rules:
  - **Finding parts.** Look up `m_Uuid` first, then `m_Ref`. A reference that changed gives a warning; a part found by neither gives an error.
  - **Pads.** The listed pads, or all of the part's pads on the net. A part with none of its pads on the net is an error. A sink with 0 A is an error ("set a current for U5").
  - **Sinks.** A sink's n pads each take I/n. Worst pad = the lowest V.
  - **Drop** = the highest source voltage − the worst pad's V.
  - **Return net.** If set, the return problem has the sources' return pads at 0 V and each sink's return pads injecting I/n each (`m_Amps < 0`). Then worst V = min V(power pads) − max V(return pads).
  - **Pass/fail.** `m_Pass = worst ≥ min` when a minimum V is set.
  - **Physics inputs.** ρ is scaled to temperature, and plating 0 means the board default.
  - **Stale zones** go into `m_Warnings` as "Zones not refilled: …".
  - **Errors** suppress only the numbers they affect: unconnected sinks get `m_Connected = false`, and everything else is still solved.

- [ ] **Step 1: Failing tests** (suite `PdnAnalysis`, defaults unless stated)
  - `StripBoardSinkVoltage`: source U1 3.3 V, sink U2 1 A → worst V = 3.297543 (drop 2.4571 mV ± 0.5%); source amps 1.0 ± 1e-9 relative; loss 2.4571 mW ± 0.5%.
  - `ThermalReliefRaisesDrop`: the THERMAL board's drop > the FULL board's drop × 1.01.
  - `ViaBoardOneAndFour`: one via → drop 1.33879 mV ± 0.5%; four vias → 0.334698 mV ± 0.5%, with 4 barrel results of 0.25 A ± 1% each.
  - `ReturnNetAddsGroundDrop`: `MakeReturnStripBoard`, return net GND → worst V = 3.295086 (drop 4.9143 mV ± 0.5%); without a return net → 3.297543.
  - `MultiPadSinkEqualSplit`: 1 A → pad "1" drop 1.2040 mV, pad "2" drop 1.8060 mV (each ± 0.5%); worst pad "2".
  - `PadsListLimitsTerminals`: the same board with pads ["1"] → pad "1" drop 1.2040 mV ± 0.5%; one pad in `m_PadVolts`.
  - `TemperatureScalesResistivity`: 70 °C → drop = 2.4571 × 1.1965 mV ± 0.5%.
  - `MinVoltsPassFail`: min 3.298 → `m_Pass == false`; min 3.297 → `true`; unset → `nullopt`.
  - `MissingPartReported`: sink "U9" absent → `m_Errors` mentions "U9"; source U1 still reported; no throw.
  - `UuidBeatsReference`: U2 re-referenced to U7 after setup (UUID kept) → solved, and `m_Warnings` mentions "U2" and "U7".
  - `PartWithoutNetPadsReported`: a sink part whose only pad is GND → an error containing "has no pads on +3V3".
  - `ZeroCurrentSinkRefused`: sink with 0 A → an error containing "set a current".
  - `StaleZonesWarn`: zone set to `NeedRefill` → `m_Warnings` contains "Zones not refilled".
  - `CancelStopsRun`: progress callback returns false → `m_Cancelled`, `m_Sinks.empty()`.
- [ ] **Step 2:** Build → FAIL. **Step 3:** Implement. Progress goes 0–0.1 extract, 0.1–0.7 mesh (per layer), 0.7–0.95 solve, then post-processing.
- [ ] **Step 4:** `qa_pcbnew -t PdnAnalysis` → `*** No errors detected`.
- [ ] **Step 5:** Commit `pdn: analysis runner (ports, return net, sink table, cancel)`.

### Task 9: Mesh convergence, robustness, demo board

**Files:**
- Modify: `pdn_test_utils.{h,cpp}` with `MakePlaneBoard()`:
  - S2. F.Cu +3V3 zone 40×30 mm shaped as two 18×30 mm halves joined by a 4 mm long, 3 mm wide neck.
  - 12 GND vias inside the zone, so it gets clearance holes. B.Cu +3V3 zone 40×30 mm, stitched by 16 vias (0.3/0.6 mm).
  - Source U1: a 2×4 mm pad at the left edge, 3.3 V. Sinks U2/U3/U4: 2×2 mm pads on the right half, 0.5/1.0/1.5 A.
  - Project analysis "3V3": those parts, return net none.
- Create: `qa/data/pcbnew/pdn/pdn_demo.kicad_pcb` + `.kicad_pro` (written once by the disabled test `PdnWriteDemoBoard`)
- Test: `qa/tests/pcbnew/pdn/test_pdn_convergence.cpp`

- [ ] **Step 1: Failing tests** (suite `PdnConvergence`; each logs unknowns and seconds with `BOOST_TEST_MESSAGE`)
  - `AnnulusConverges`: run `AnnulusProblem` at h = 1.0, 0.5 and 0.25 mm.
    - Relative errors e_h against 0.180093 mΩ strictly decrease, and e_0.25 < 0.5%.
    - Observed order p = log2((R_0.5 − R_1)/(R_0.25 − R_0.5)) ≥ 1.5.
  - `LBendConverges`: run `LBendProblem` at the same three sizes.
    - The corner value's successive changes shrink.
    - The h = 0.25 corner value = 0.559 ± 0.015 squares.
  - `MinAngleIndependence`: annulus at h = 0.5 with minimum angles 15°, 20° and 28° → all three R values within 0.5% of each other.
  - `PlaneWithHolesConverges`: `MakePlaneBoard` worst-sink drop d at h = 1.0, 0.5 and 0.25.
    - |d_0.25 − d_0.5| < 1% of d_0.25.
    - |d_0.5 − d_1.0| ≥ |d_0.25 − d_0.5|.
    - KCL residual < 1e-9.
  - `RealFillsMeshWithoutFailure`: load `bad_triangulation_case` (`KI_TEST::LoadBoard`).
    - For every zone and layer, build a `PDN_LAYER_GEOMETRY` from its unfractured fill and mesh it at h = 1.0.
    - Expected: no exception, and Σ triangle area = fill area ± 0.1%.
    - If `m_FullyRefined` is false, only `BOOST_TEST_MESSAGE` it.
  - `PdnWriteDemoBoard` (`* boost::unit_test::disabled()`): saves `MakePlaneBoard()` and its project to `qa/data/pcbnew/pdn/pdn_demo.*`.
- [ ] **Step 2:** Build → FAIL (missing helpers). **Step 3:** Implement the helpers; fix the engine if a check fails; never loosen the numbers above without Gabriel's OK.
- [ ] **Step 4:** `qa_pcbnew -t PdnConvergence` → `*** No errors detected`. Then `qa_pcbnew -t PdnConvergence/PdnWriteDemoBoard` once (Boost runs a disabled case when named) to write the demo files; `build/kicad/kicad-cli pcb drc -o build/pdn_demo_drc.rpt qa/data/pcbnew/pdn/pdn_demo.kicad_pcb` → report shows 0 unconnected pads.
- [ ] **Step 5:** Commit `pdn: mesh convergence and robustness tests, demo board`. **Phase 1–3 review gate:** a fresh reviewer checks `git diff custom/10.0..HEAD` against this plan before the UI starts.

## Phase 4 — UI

### Task 10: Field — probe, raster, colormap

**Files:**
- Create: `pcbnew/pdn/pdn_field.cpp` (behaviour for the `pdn_field.h` from Task 8)
- Test: `qa/tests/pcbnew/pdn/test_pdn_field.cpp`

**Interfaces:**
- Produces:
```cpp
// PDN_FIELD members
enum class PDN_QUANTITY { DROP, CURRENT_DENSITY };
std::optional<double> VoltsAt( PCB_LAYER_ID, const VECTOR2D& aMm ) const;            // barycentric; nullopt off copper/NaN
std::optional<double> CurrentDensityAt( PCB_LAYER_ID, const VECTOR2D& aMm ) const;
std::pair<double,double> Range( PDN_QUANTITY ) const;                                  // over all layers
struct PDN_RASTER { int m_W = 0, m_H = 0; VECTOR2D m_OriginMm; double m_MmPerPx = 0;
                    std::vector<uint8_t> m_Rgb, m_Alpha; };                             // wxImage layout
PDN_RASTER Rasterise( PCB_LAYER_ID, PDN_QUANTITY, int aMaxPixels ) const;              // alpha 0 off copper
std::array<uint8_t,3> PdnColormap( double aT );                                       // viridis, clamped
```
- Point location uses a uniform bucket grid over triangle bboxes, built lazily. `Rasterise` does a scanline pass per triangle, interpolates V barycentrically (|J| is flat per triangle), and maps through `Range()`.

- [ ] **Step 1: Failing tests** (suite `PdnField`, strip board result from Task 8)
  - `ProbeStripLinear`:
    - `VoltsAt( F_Cu, (26, 5) )` = 3.2987714 ± 1e-6 V.
    - `CurrentDensityAt` = 2.8571 ± 0.5% A/mm².
    - At (60, 5) → `nullopt`; on B_Cu → `nullopt`.
  - `RasterStripGradient`: `Rasterise( F_Cu, DROP, 1040 )` gives W = 1040, H = 200 (0.05 mm/px).
    - The pixel at (26, 5) mm has the colour `PdnColormap( 0.5 )` ± 3 per channel.
    - The pixel at (0.5, 5) has `PdnColormap( 0 )` ± 1, and the pixel at (51.5, 5) has `PdnColormap( 1 )` ± 1.
    - Pixels outside the copper (grow the bbox by 1 mm) have alpha 0.
  - `ColormapEnds`: `PdnColormap( 0 ) == {0x44,0x01,0x54}`, `PdnColormap( 1 ) == {0xFD,0xE7,0x25}`, −1 → as 0, 2 → as 1.
- [ ] **Step 2:** Build → FAIL. **Step 3:** Implement. **Step 4:** `qa_pcbnew -t PdnField` → `*** No errors detected`.
- [ ] **Step 5:** Commit `pdn: result field (probe, raster, viridis map)`.

### Task 11: Panel model (no windows)

**Files:**
- Create: `pcbnew/pdn/pdn_panel_model.{h,cpp}`
- Test: `qa/tests/pcbnew/pdn/test_pdn_panel_model.cpp`

**Interfaces:**
- Consumes: `PDN_SETTINGS` (Task 3), `PDN_RESULT` (Task 8).
- Produces:
```cpp
enum class PDN_ROLE { SOURCE, SINK };
struct PDN_SINK_ROW { wxString m_Part, m_Pads, m_Current, m_WorstPad, m_Volts, m_Drop, m_DropPct, m_MinVolts, m_Status; KIID m_Item; };
class PDN_PANEL_MODEL {
public:
    explicit PDN_PANEL_MODEL( PDN_SETTINGS& );
    bool AddFromSelection( int aAnalysis, PDN_ROLE, const std::vector<BOARD_ITEM*>&, const BOARD&, wxString* aError );
    int AddAnalysis( const BOARD&, const wxString& aNet );   // name = net, return net "GND" if the board has it
    void SetResult( int aAnalysis, PDN_RESULT ); const PDN_RESULT* Result() const;
    void NoteBoardChange( const std::vector<BOARD_ITEM*>& ); bool IsStale() const;
    std::vector<PDN_SINK_ROW> SinkRows() const; wxString ToCsv() const;
    static std::optional<double> GuessVoltage( const wxString& aNetName );
    static wxString FormatVolts( double ); static wxString FormatAmps( double ); static wxString FormatCurrentDensity( double );
};
```
- Rules:
  - **Adding a footprint** adds it with pads `[]`; adding a pad adds its number; the footprint's other selected pads merge into the same entry.
  - **Defaults:** a source's volts come from `GuessVoltage` (else 0); a sink's amps default to 0.
  - **Duplicates** (same UUID) are ignored.
  - **Status** shows "PASS", "FAIL" or "—", or "not connected".

- [ ] **Step 1: Failing tests** (suite `PdnPanelModel`)
  - `FormatValues`:
    - `FormatVolts( 0.002457 ) == "2.46 mV"`, `FormatVolts( 3.297543 ) == "3.298 V"`.
    - `FormatAmps( 0.8 ) == "800 mA"`, `FormatAmps( 2.5 ) == "2.50 A"`.
    - `FormatCurrentDensity( 2.857 ) == "2.86 A/mm²"`.
  - `NewAnalysisDefaults`: `AddAnalysis( board, "+3V3" )` on a board with a GND net → name "+3V3", return net "GND", T = 20, mesh 0.5; on a board without GND → return net empty.
  - `GuessVoltage`: "+3V3"→3.3, "+3.3V"→3.3, "VCC_1V8"→1.8, "+5V"→5.0, "12V"→12.0, "/VDD"→nullopt, "GND"→nullopt.
  - `AddFootprintAsSink`: strip board, {U2} → one sink: ref "U2", U2's UUID, pads empty, amps 0.
  - `AddPadAsSource`: {U1 pad 1} on net "+3V3" → pads {"1"}, volts 3.3.
  - `AddPartWithoutNetPadsFails`: a GND-only part → returns false, error "U7 has no pads on +3V3".
  - `AddDuplicateIgnored`: U2 twice → one sink.
  - `StaleAfterCopperChange`: after `SetResult`, a silk `PCB_TEXT` leaves it not stale; a `PCB_TRACK` on F.Cu makes it stale; a new `SetResult` clears it.
  - `SinkRowsPassFail`: result with min V 3.298 → status "FAIL"; min unset → "—".
  - `CsvExport`: the first line is exactly `part,pads,current_a,worst_pad,worst_v,drop_mv,min_v,status`; one line per sink.
- [ ] **Step 2:** Build → FAIL. **Step 3:** Implement. **Step 4:** `qa_pcbnew -t PdnPanelModel` → `*** No errors detected`.
- [ ] **Step 5:** Commit `pdn: panel model (selection to setup, rows, CSV, staleness)`.

### Task 12: Dock panel, action, menus, setup UI

**Files:**
- Create: `pcbnew/widgets/pdn_panel.{h,cpp}`
- Modify:
  - `pcbnew/pcb_edit_frame.{h,cpp}`: `m_pdnPanel`, `PdnPanelName()` = "PdnIrDrop", `AddPane` (right, hidden, best size 420×640, caption "IR Drop"), `TogglePdnPanel()`, show state in Load/SaveSettings, `OnBoardChanged` → `m_pdnPanel->OnBoardChanged()`, language-change caption.
  - `pcbnew/pcbnew_settings.{h,cpp}`: `aui.show_pdn_panel`, default false.
  - `pcbnew/tools/pcb_actions.{h,cpp}`: `PCB_ACTIONS::showPdnPanel`, name `pcbnew.Control.showPdnPanel`, menu text "IR Drop", tooltip "Show or hide the DC IR-drop analysis panel".
  - `pcbnew/tools/board_editor_control.{h,cpp}`: `Go( &TogglePdnPanel, showPdnPanel )`.
  - `pcbnew/menubar_pcb_editor.cpp`: View ▸ Panels as CHECK, and the Inspect menu after Board Statistics.
  - `pcbnew/CMakeLists.txt`.
- Test: `qa/tests/pcbnew/pdn/test_pdn_ui.cpp`

**Interfaces:**
- Consumes: `PDN_PANEL_MODEL` (Task 11), `PROJECT_FILE::m_PdnSettings` (Task 3).
- Produces: `class PDN_PANEL : public wxPanel, public BOARD_LISTENER` with ctor `PDN_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame )` and methods `OnBoardChanged()`, `OnActiveLayerChanged()` and `ClearResults()`.
- Layout, built in code:
  - **Top row:** analysis choice with + / − / Rename.
  - **Nets:** net and return net choosers (`NET_SELECTOR`).
  - **Settings:** °C, ρ, plating mm, mesh mm.
  - **Sources grid:** Part, Pads, V. **Sinks grid:** Part, Pads, A, Min V.
  - **Buttons:** + Source, + Sink (from the current selection), Remove.
- Grid edits write `m_PdnSettings` and call `m_frame->OnModify()`. A read-only setup disables the editors and shows "Saved by a newer kicad-custom; read-only".

- [ ] **Step 1: Failing test** (suite `PdnUi`) — `PdnPanelHiddenByDefault`: a default-constructed `PCBNEW_SETTINGS` has `m_AuiPanels.show_pdn_panel == false`.
- [ ] **Step 2:** Build → FAIL. **Step 3:** Implement. **Step 4:** `qa_pcbnew -t PdnUi` → `*** No errors detected`; `../nice-build.sh kicad-custom/scripts/build.sh --no-install --target pcbnew_kiface` → builds.
- [ ] **Step 5: Manual check.** Run the build tree with `kicad-custom --build-tree` on Gabriel's desktop, or under `xvfb-run` with a screenshot. Open `qa/data/pcbnew/pdn/pdn_demo.kicad_pro`. Expected:
  - View ▸ Panels ▸ IR Drop docks the pane, which lists analysis "3V3" with U1, U2, U3, U4.
  - Selecting a footprint and clicking + Sink adds a row.
  - Saving and reopening keeps the edit.
  - A project that never opens the panel saves with `kicad_custom_pdn` absent or `{}`.
- [ ] **Step 6:** Commit `pdn: IR Drop dock panel with setup editing`.

### Task 13: Run, results tables, heatmap, cursor readout

**Files:**
- Create: `pcbnew/pdn/pdn_heatmap_item.{h,cpp}`
- Modify: `pcbnew/widgets/pdn_panel.{h,cpp}`; `pcbnew/pcb_edit_frame.cpp` (`SetActiveLayer` → `m_pdnPanel->OnActiveLayerChanged()`)
- Test: `qa/tests/pcbnew/pdn/test_pdn_ui.cpp`

**Interfaces:**
- Consumes: `PdnPrepare`/`PdnCompute` (Task 8), `PDN_FIELD` (Task 10), `PDN_PANEL_MODEL` (Task 11).
- Produces: `class PDN_HEATMAP_ITEM : public EDA_ITEM` (type `NOT_USED`, like `RATSNEST_VIEW_ITEM`), with members:
  - `SetField( std::shared_ptr<const PDN_FIELD> )`, `SetQuantity( PDN_QUANTITY )`, `SetLayer( PCB_LAYER_ID )`, `SetOpacity( double )`;
  - `PCB_LAYER_ID DrawnLayer() const`;
  - `ViewGetLayers()` returns `{ LAYER_GP_OVERLAY }`.

  `ViewDraw` caches a `BITMAP_BASE` built from `Rasterise( layer, quantity, 2048 )`, calls `SetPixelSizeIu( mmPerPx·1e6 )`, translates to the raster centre and calls `gal->DrawBitmap( bmp, opacity )`, the same way `pcb_painter.cpp` draws reference images (≈ 2500–2525).

**Run flow**
- If `m_StaleZones` is not empty, ask "Zones are out of date. Refill before analysing?". Yes → `ZONE_FILLER_TOOL::FillAllZones( this )`, then prepare again.
- `PdnPrepare` runs on the UI thread. `PdnCompute` runs on `GetKiCadThreadPool()` and reports progress to a gauge in the panel; Cancel sets an atomic flag.
- The result comes back with `CallAfter`. The worker holds a `shared_ptr` job, and the panel's destructor and `OnBoardChanged` cancel it and wait.

**Results notebook**
- **Sinks:** rows from the model; a click calls `m_frame->FocusOnItem( footprint )`.
- **Sources** and **Vias** (a click focuses the via or pad).
- **Summary:** total I, loss, max |J| with layer and position, unknowns, seconds, warnings and errors.
- **Export CSV…**

**Display controls**
- Quantity (Drop / |J| / Off), net (Power / Return), layer ("Active layer" or one copper layer), opacity slider (default 70%).
- A colour bar `wxPanel` with min and max labels.
- A 100 ms `wxTimer` reads `GetCanvas()->GetViewControls()->GetCursorPosition( false )` and shows "Cursor: 3.291 V (−9.1 mV), 4.2 A/mm²".
- `BOARD_LISTENER` events go to `NoteBoardChange`. When stale, an amber "Results out of date — Run again" bar appears and the heatmap stays drawn.

- [ ] **Step 1: Failing tests** (suite `PdnUi`)
  - `HeatmapItemBBox`: an item with the strip field → `ViewBBox()` equals the 52×10 mm copper bbox ± 0.05 mm.
  - `HeatmapItemFollowsLayer`: `SetLayer( B_Cu )` → `DrawnLayer() == B_Cu`, and the raster for a layer without copper is empty (W = 0).
- [ ] **Step 2:** Build → FAIL. **Step 3:** Implement. **Step 4:** `qa_pcbnew -t PdnUi` → `*** No errors detected`; `--target pcbnew_kiface` builds.
- [ ] **Step 5: Manual check** on `pdn_demo` (same launch as Task 12). Expected:
  - **Run results:** finishes in a few seconds; the sink table shows U2, U3 and U4 with the drops logged by `PlaneWithHolesConverges` at h = 0.5 (± 1%). Max |J| is at the neck.
  - **Heatmap:** visible on F.Cu, B.Cu when that layer is switched; same picture with View ▸ Fallback Graphics (Cairo); cursor readout changes along the plane.
  - **Staleness:** moving a stitching via makes the out-of-date bar appear.
  - **Cancel:** with mesh 0.05 mm, Run then Cancel stops within about 1 s, and the editor stays usable during the run.
  - **Pass/fail:** setting U4's min V above its worst V gives "FAIL".
  - **CSV:** Export CSV writes the header line.
- [ ] **Step 6:** Commit `pdn: run in background, results tables, canvas heatmap and cursor readout`.

## Phase 5 — Verification and hand-off

### Task 14: Full check, notes, review, push

**Files:**
- Modify: `kicad-custom/AGENTS.md` (status, a "What feature 6 changed" table, limitations, manual recipe), `kicad-custom/docs/roadmap.md` (row 6 status)

- [ ] **Step 1:** `../nice-build.sh kicad-custom/scripts/build.sh --no-install --tests` → no "FAILED".
- [ ] **Step 2:** `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t 'Pdn*'` → `*** No errors detected`. Then run the full `qa_pcbnew` and `qa_common` with `--report_level=short` → no failing test that is absent from `../baseline-pdn.txt`. This includes every `PNS*`, `DRC*` and `Drc*` case and `ProjectFile`.
- [ ] **Step 3:** Default-behaviour checks:
  - `git diff custom/10.0 --stat -- pcbnew/pcb_io common/io` → empty (no board format change).
  - Copy `qa/data/pcbnew/complex_hierarchy.kicad_pcb` into two scratch folders; re-save one with `build/kicad/kicad-cli pcb upgrade --force` and the other with `../custom/build/kicad/kicad-cli pcb upgrade --force` → `cmp` reports the two files identical. The `.kicad_pro` side is pinned by Task 3's tests.
- [ ] **Step 4:** Optional, Gabriel's call: cross-check the `pdn_demo` sink table against padne or KiPI (run outside the fork; GPL tools, don't copy code). Note the deltas in AGENTS.md.
- [ ] **Step 5:** Fresh whole-branch review (the reviewer gets the roadmap item, this plan and the diff, not my conclusions). Fix the findings, then rerun Steps 1–2.
- [ ] **Step 6:** Update AGENTS.md and the roadmap; commit `kicad-custom: feature 6 notes, limitations, manual recipe`; `git push -u origin feature/pdn-ir-drop`. Stop and report to Gabriel: changes, limitations, manual recipe. Merge into `custom/10.0` only after his OK.
