# Feature #6 (PDN DC IR drop): research notes

Tree: custom/10.0 (10.0.8 + rotated grid + rename). Master = upstream/master @ d74cd5af30 (2026-12-09);
10.0 = upstream/10.0 @ dcdc0f08d5. Line numbers are for 10.0.8 unless marked "master".

## TL;DR
Upstream has **no DC IR-drop / PDN solver** on master or 10.0, and no open MR for one. Closest prior art: **MR !1210**
(2022-23, sparselizard + gmsh + PETSc), closed unmerged, probably over its heavy dependencies; and 2026 out-of-tree
Python plugins (KiPI, padne, Z0 Suite). Reusable in-tree: per-net, per-layer copper polygons (connection-width DRC),
zone fills, stackup copper thickness and layer distances, via padstacks (backdrill, fill flags), a hole-plating setting,
and **Eigen 3.4 (master only, e6e8577796)**. 10.0 lacks **a sparse solver and a quality mesher**: KiCad's
triangulation is earcut ear-clipping with no interior points, so it can't serve as an FEM mesh.
**Recommendation:** a headless `pcbnew/pdn/` engine: (1) copper extraction per net and layer; (2) constrained Delaunay
mesh with Ruppert refinement (CDT, header-only, MPL-2.0); (3) P1 FEM per layer, vias as barrel resistors between
layers; (4) Eigen sparse Cholesky. Plus a setup dialog, a dockable results panel and a GAL heatmap overlay.

## 1. Upstream work
- `git log --grep` on master and 10.0 finds no IR drop, voltage drop, current density, PDN or power-integrity work.
  Only pcb_calculator hits: cable-size current density (ed6a56cb57, #14802) and a voltage-drop label fix (d4ed387eb1).
- **MR !1210 "Sparselizard: FEM simulations"** (https://gitlab.com/kicad/code/kicad/-/merge_requests/1210): Drinausaur,
  opened 2022-05-17, **closed unmerged 2026-11-13**, 58 notes (login needed, so the closing reason wasn't read).
  DC power analysis and plane capacitance under Inspect → Simulation; needed PETSc, gmsh (private API), sparselizard
  and `LD_PRELOAD`. Abstraction worth copying: `FEM_DESCRIPTOR` (board, ports, results; 2D/2.5D/3D), `FEM_PORT`
  (SOURCE/SINK/PASSIVE on a `BOARD_ITEM`, VOLTAGE/CURRENT/POWER constraint), `FEM_RESULT_VALUE` (V/I/R/P between
  ports), `FEM_RESULT_VIEW` (J, V, P maps). Analytic QA in `qa/fem_proto/`.
- MR !2457 "Draft: pdn analyzer" (2026-02, closed 2026-08-27, https://gitlab.com/kicad/code/kicad/-/merge_requests/2457):
  eeschema **AC PDN impedance** (decoupling caps in ngspice), not DC IR drop.
- Issue #8398 "FEM integrated into pcbnew" (https://gitlab.com/kicad/code/kicad/-/work_items/8398): open, wishlist,
  96 upvotes; lists DC power integrity first (current density, voltage drop, resistance, heating). No dev commitment.
- Out-of-tree plugins (2026, all GPL; read for method and validation ideas, **don't copy code**):
  - **KiPI** (https://github.com/drewsum/KiPI; GPLv3, author also forbids commercial use): Python IPC plugin; Shewchuk's
    Triangle (non-free licence) mesh, SciPy or PARDISO solve; sidecar `<board>.kipi-setup.yml` (VRM and load tables,
    per-via-type plating rules); zone *fills* only; load PASS/FAIL, vias by current, I²R loss. Its validation boards
    are a good test list: skinny_traces, right_angle, layer_change, planes, power_chain.
  - **padne** (https://github.com/atx/padne, NLnet-funded, GPL-3.0): 2.5D FEM, apparently CGAL meshing (needs GMP, MPFR,
    Boost). Schematic directives, e.g. `!padne VOLTAGE v=3.3V p=U1.VCC n=U1.GND`; multi-pad endpoints via a 1 mΩ star.
  - **Z0 Suite** (https://gitlab.com/egloff-studio/z0-suite, GPL-3.0-only, KiCad 10): `irdrop.py` is a **raster
    resistive grid** (g = t/ρ per link, SciPy `spsolve`); `irdrop3d.py` joins layers with barrels
    R = ρh/(π(r_o² − r_i²)), r_o = d/2 + 25 µm.
  - Forum plugins: kicad-zone-resistance (within ~20% of measurement), kicad-copper-thermal, kicad-irdrop.

## 2. Sparse solver / Eigen
- **custom/10.0 and upstream/10.0: no Eigen, no sparse solver** (`git grep -i eigen` hits only pybind11; no
  `find_package(Eigen3)`; `/usr/include/eigen3` absent).
- **Master `thirdparty/eigen` = Eigen 3.4.0** (344 files, 6.1 MB, MPL2), added for planegcs in e6e8577796 (2026-07-10,
  "pcbnew: add geometric constraint solver"): `add_library( eigen INTERFACE )`, SYSTEM includes, `add_subdirectory(
  eigen )` at `thirdparty/CMakeLists.txt:48`. Sparse modules present (SparseCore, SparseCholesky,
  IterativeLinearSolvers, OrderingMethods); no master code uses them yet.
- **Backport:** `git checkout upstream/master -- thirdparty/eigen` + the one-line `add_subdirectory`. Don't cherry-pick
  e6e8577796 (a 259-file feature commit). Byte-identical to master, so it disappears on the move to v11.
- Not recommended: the already-linked ngspice (`.op`, KLU): 10^5–10^6-element netlists, slow, no per-element J.

## 3. Copper geometry and meshing
- **Template:** `pcbnew/drc/drc_test_provider_connection_width.cpp:329-530` keys `ITEMS_POLY` by `{netcode, layer}`,
  collects zones (`m_DRCCopperZones`, rule areas skipped), vias, tracks, arcs and pads, and calls
  `TransformShapeToPolygon( poly, layer, 0, ARC_HIGH_DEF, ERROR_OUTSIDE )` in a thread pool. Copy it, but **don't
  `Fracture()`** (bridges are zero-width slits a mesher treats as cracks); use `Simplify()` or `Unfracture()`
  (`shape_poly_set.h:1108`).
- Inputs: `ZONE::GetFilledPolysList( layer )` (`zone.h:602`; fractured; thermal spokes already in the fill);
  `ZONE::IsFilled()`/`NeedRefill()` (`zone.h:293-297`; prompt to refill as DRC does);
  `CONNECTIVITY_DATA::GetNetItems( net, types )` (`connectivity_data.h:270`). Union-find islands; a sink on a
  sourceless island is an error, not a singular solve.
- **Existing triangulation is not an FEM mesh.** `CacheTriangulation()` (`shape_poly_set.h:581`) and
  `TRIANGULATED_POLYGON` (75-200) use earcut (`polygon_triangulation.h`): boundary vertices only, no Steiner points,
  many slivers; a rectangle becomes 2 triangles. Master's Lawson flips (f98cadad0f; also 516fb040b7, e83988bf40,
  94fc13aa5a) cut slivers but add no interior points. `thirdparty/delaunator` (ratsnest only) is unconstrained.
- **Option A (recommended): CDT + Ruppert, P1 FEM.** CDT (https://github.com/artem-ogre/CDT): header-only, MPL-2.0, no
  dependencies; `insertEdges`, `refineTriangles` (min angle, max area), `eraseOuterTrianglesAndHoles`. Constrain to
  copper outlines and holes plus **pad and via-ring outlines** (ports become node sets); grade h finer near ports and
  necks. Stiffness = cotangent weights × σt; conforming boundaries; error in R is O(h²).
- **Option B: raster resistive grid** (Z0 Suite). Trivial, result is already an image, but staircases curves; 0.2 mm
  tracks need h ≤ 50 µm = 4 M nodes/layer on a 100 mm square without a quadtree. Prototype-grade; weak on the annulus.
- **Option C: gmsh, CGAL or Triangle.** Heavy dependencies (why !1210 stalled) or a non-free licence. Avoid.
- Tracks: v1 meshes them inside the union; later, isolated track runs could become 1-D resistors R = ρL/(w·t).

## 4. Physical data
- **Copper thickness:** walk `GetStackupOrDefault().GetList()`; `BS_ITEM_TYPE_COPPER` → `GetBrdLayerId()`,
  `GetThickness()`. **Barrel span:** `BOARD_STACKUP::GetLayerDistance( L1, L2 )` (`board_stackup.h:311`; counts half
  of each inner copper layer, which suits node-to-node spans).
- **Resistivity** isn't in the stackup; 1.72e-8 Ω·m is hard-coded in `panel_track_width.cpp:45`,
  `panel_via_size.cpp:145`, `panel_setup_tuning_profile_info.h:256`. Put ρ (and optional temperature, α = 0.00393/K)
  in the analysis settings.
- **Hole plating:** `BOARD_DESIGN_SETTINGS::GetHolePlatingThickness()` (`board_design_settings.cpp:1686`) reads the
  global advanced-config `HoleWallPlatingThickness` (default 0.020 mm); use it as the per-analysis default.
- **Barrel model:** R = ρh / (π(d + t)·t), d = `GetDrillValue()` as the finished hole. Matches the pcb_calculator via
  panel (`panel_via_size.cpp:226-229`) and the 3D viewer, which plates outward (`hole_outer_radius = drill/2 + plating`,
  `create_layer_items.cpp:566`).
- **Via topology:** a chain of conductances between per-layer ring super-nodes, following `LayerPair()` for
  blind/buried; backdrilled stubs carry no current (`pcb_track.h:410-423`); `PADSTACK::IsFilled()` (`padstack.h:395`)
  is an optional copper-fill flag; PTH pads are barrels too.
- **Ports:** each pad or via ring on a layer is **one equipotential super-node** (merged DOFs): voltage source =
  Dirichlet, current sink = RHS entry; multi-pad parts get one super-node per pad.

## 5. Display and UI hooks
- No heatmap/colormap infrastructure on master or 10.0; nothing stores a "current" on nets or netclasses. GAL has
  polygons, triangles, `DrawBitmap` (`graphics_abstraction_layer.h:242-266`), no per-vertex gradient: flat ~32 bins.
- View item like `RATSNEST_VIEW_ITEM` (`ratsnest_view_item.h:41`) on `LAYER_GP_OVERLAY` (`layer_ids.h:279`) or a new
  GAL layer, one copper layer at a time; OpenGL caches it in a group; on Cairo fall back to a rasterised bitmap.
- Results panel: AUI dock like `pcbnew/widgets/pcb_net_inspector_panel.cpp`; tables for sinks (V, drop, margin,
  PASS/FAIL), sources (I), vias by current, I²R loss.
- Entry: new `PCB_ACTIONS::pdnIrDrop` in `BOARD_INSPECTION_TOOL`, next to `boardStatistics`/`inspectClearance`
  (`pcb_actions.cpp:2213-2220`), plus an Inspect menu entry (`menubar_pcb_editor.cpp`).

## 6. Recommended architecture
```
PDN_ANALYSIS_SETTINGS (.kicad_pro NESTED_SETTINGS "pdn_analyses", like TUNING_PROFILES)
   net, ref_net (opt. GND), sources[{ref,pads,V}], sinks[{ref,pads,I,min_V}], rho, temp, plating_t, mesh_h
PDN_GEOMETRY  (no wx)  BOARD+net → per layer: copper poly (unfractured), port outlines, via/PTH barrels, islands
PDN_MESHER    (CDT)    poly + ports + h → triangles (nm → µm doubles), node→port map
PDN_SOLVER    (Eigen)  P1 σt stiffness + barrel conductances + super-nodes; Dirichlet sources;
                       SimplicialLDLT (AMD); ConjugateGradient + IncompleteCholesky above ~1e6 DOF
PDN_RESULT             V per node, J per triangle (−σ∇V), via currents, sink table, KCL residual
UI   DIALOG_PDN_IR_DROP (setup, worker thread + PROGRESS_REPORTER), PDN_RESULTS_PANEL, PDN_HEATMAP_VIEW_ITEM (+legend)
```
Headless (QA drives it; a later `kicad-cli pcb pdn` is easy). A configured GND net is a second system; sink voltage =
V_pwr − V_gnd. New files only, apart from CMake, the action and the menu.

## 7. Key files
- New: `pcbnew/pdn/{pdn_settings,pdn_geometry,pdn_mesher,pdn_solver,pdn_result,pdn_heatmap_view_item}.{h,cpp}`,
  `pcbnew/dialogs/dialog_pdn_ir_drop{,_base}.{h,cpp,fbp}`, `pcbnew/widgets/pdn_results_panel.{h,cpp}`,
  `thirdparty/eigen/` (from master), `thirdparty/cdt/`, `qa/tests/pcbnew/pdn/test_pdn_*.cpp`.
- Touched: `thirdparty/CMakeLists.txt`, `pcbnew/CMakeLists.txt`, `qa/tests/pcbnew/CMakeLists.txt`,
  `pcbnew/tools/{board_inspection_tool,pcb_actions}.{h,cpp}`, `pcbnew/menubar_pcb_editor.cpp`,
  `common/project/project_file.{h,cpp}` (if settings live in .kicad_pro), `LICENSE.README`.
- Copy patterns from (don't refactor): connection-width DRC, `board_stackup.*`, `padstack.h`, `ratsnest_view_item.*`.

## 8. Test plan (Boost tests on the headless engine; boards built in code)
1. **Strip** 50 × 10 mm, t = 35 µm, full-width end pads: R = ρL/(tW) = 2.457 mΩ; pass within 1% (spec 5%).
2. **Annulus**, source pad r1 = 1 mm, ring sink r2 = 10 mm: R = ρ·ln(r2/r1)/(2πt) = 0.180 mΩ; within 5% (curved
   boundaries, super-nodes).
3. **Via**, drill 0.3 mm, t = 20 µm, 1.6 mm span, copper = via rings only: R = ρh/(π(d+t)t) = 1.37 mΩ. N vias in
   parallel → R/N; a 4-layer blind via sums its spans; a backdrilled stub carries zero current.
4. **Two stitched planes** (F.Cu, B.Cu): R ≈ R_plane/2 + via terms.
5. **Kirchhoff:** Σ I_src = Σ I_sink to 1e-9 relative; a sourceless island is reported, not solved singular.
6. **Mesh convergence:** h, h/2, h/4 on tests 1-2 and a real board's sink voltages; last step < 1% change, observed
   order ≈ 2, no dependence on the CDT refine angle.
7. **Manual cross-check:** one board's sink table against KiPI or padne.

## 9. Dependencies, size, risks
- **Feature 2: no hard dependency.** BOARD_STACKUP gives copper thickness and layer distances directly; reuse a
  feature-2 headless stackup helper if one lands. Roadmap: feature 6 depends only on feature 0.
- **Size: large**, ~4–5 k lines plus Eigen (6 MB) and CDT (~10 headers): mesher + ports ~1.2 k, UI ~1.5 k, solver +
  geometry ~1 k, tests ~0.8 k. An engine + QA milestone (text sink table) is ~40% and could merge first.
- **Risks:** mesh size on dense boards (grade h, one net at a time); stale zone fills; fractured polygons;
  equipotential pads slightly underestimate pin current crowding; Cairo heatmap speed. Merge with v11: low (additive;
  Eigen identical to master).

## 10. Open questions for Gabriel
1. **Sources/sinks:** a project-file table edited in a dialog (recommended), footprint fields (`PDN_Sink=0.8A`),
   padne-style schematic directives, or a mix?
2. **One net or two?** Single-net drop with an ideal return, or power + GND solved together, reporting V_pwr − V_gnd?
3. **Vendor CDT next to Eigen?** Or a raster-grid v1 with Eigen only (no mesher dependency, less accurate, more nodes).
4. **Output:** is a 2D-canvas heatmap enough for v1 (3D viewer later)? CLI or report output wanted for CI?
