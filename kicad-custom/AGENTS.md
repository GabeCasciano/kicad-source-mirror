# Notes for agents working on kicad-custom

Gabriel's patched KiCad 10, **kicad-custom**: this fork
(`github.com/GabeCasciano/kicad-source-mirror`), based on upstream tag
`10.0.8`. Everything fork-specific that isn't KiCad source — notes, plans,
build/launch scripts, packaging tests — lives in this `kicad-custom/` folder
(upstream has its own root `AGENTS.md`; keep clear of it so rebases stay clean).

## Branches and checkouts (gabe-deb-desk)

- `custom/10.0` — integration branch, and the only checkout:
  `KiCAD-Mods/kicad-source-mirror` (build dir `build/`). Every feature branches
  from it as `feature/<name>` and merges back after Gabriel's review.
- One git worktree + build dir per feature while it is worked on:
  `KiCAD-Mods/worktrees/<name>` (build dir `build/`); remove both once it is
  merged. ccache is shared across worktrees (base dir `KiCAD-Mods`).
- **Installed (since 2027-01-02): `/opt/kicad-custom`, system-wide**, owned by
  root, libraries in `/opt/kicad-libraries/10.0`, commands in `/usr/local/bin`;
  by `build.sh` → `install-system.sh`. Where notes below say `~/opt/…`, that is
  how it was before. `rotgrid/10.0` and its install (`~/opt/kicad-rotgrid`) are
  retired: all its features are in `custom/10.0`.
- Push straight to the fork (Gabriel's personal account).

## Working rules (from Gabriel's feature spec, 2026-12-09)

- One feature at a time, in roadmap order (`docs/roadmap.md`). Before coding:
  search upstream KiCad (GitLab issues/MRs, master) for existing work and
  report it; write a short plan; **wait for Gabriel's OK**.
- Default behaviour must not change for existing designs (θ = 0, features off
  → identical to upstream). File-format additions are versioned and
  backward-compatible; boards without custom features open in KiCad 10.
- QA tests (qa/ unit tests + test boards) per feature; run the PNS and DRC
  suites before declaring done. Then summarise changes, limitations and a
  manual test recipe, and stop.

## Current status

- **Rename to kicad-custom: done** (2026-12-09), merged into `custom/10.0`,
  installed to `~/opt/kicad-custom` from the `worktrees/custom` checkout.
  Plan `docs/plans/2026-12-09-kicad-custom-rename.md`, design `…-design.md`.
- **kicad-custom replaces the flatpak** (Gabriel, 2026-12-09): it is the default
  app for KiCad files; libraries in `~/opt/kicad-libraries/10.0`. The flatpak
  (`org.kicad.KiCad` + 4 `.Library.*` packages) was **uninstalled 2026-12-09**
  with Gabriel's go-ahead; its settings folder `~/.var/app/org.kicad.KiCad` is
  kept. A fresh machine gets the libraries from GitLab via `install-libraries.sh`.
- **Feature 2 (impedance profiles): phases 1–4 built 2026-12-09** on
  `feature/impedance-profiles`, pushed, **awaiting Gabriel's review** (not
  merged, not installed). Plan `docs/plans/2026-12-09-feature-2-impedance-panel.md`,
  design `…-impedance-panel-design.md`. Code: `pcbnew/impedance/` (adapter,
  recompute, meter, cache, selection, panel model, routing meter, view item),
  `pcbnew/widgets/pcb_impedance_panel.*`, `pcbnew/tools/impedance_tool.*`,
  `pcbnew/pcb_edit_frame_impedance.cpp`, the router hook in `router_tool.cpp`;
  project data in `.kicad_pro` → `kicad_custom_impedance` (stock KiCad ignores
  it). Tests: qa_pcbnew `BoardImpedance:Impedance*`, qa_common
  `StackupImpedance:TranslineFieldSolver`.
  API for features 3 and 5 (`pcbnew/impedance/board_impedance.h`):
  `BOARD_IMPEDANCE::GetReferenceLayers( layer, netclass )`, static `DielectricHeight`,
  `Analyse( key )` / `AnalyseTrack( track )` → `LINE_IMPEDANCE` (Z0, Zdiff,
  εeff, delay).
- **Feature 3, return-path DRC: built, awaiting review** (branch
  `feature/return-path-drc`, worktree `worktrees/return-path`, not merged).
  New rule constraint `(constraint return_path [(layer ..)] [(net ..)]
  [(margin ..) | (margin_factor ..)] [(stitch_distance ..)])`, provider
  `pcbnew/drc/drc_test_provider_return_path.cpp`, geometry in
  `drc_return_path.{h,cpp}`, tests `qa_pcbnew -t 'DRCReturnPath*'` (also run
  by `build.sh --tests`). Plan `docs/plans/2026-12-09-return-path-drc.md`.
  Phase 4 / plan Task 7 (share h and references with feature 2's adapter):
  **done 2026-12-10** on `feature/return-path-impedance` (worktree
  `worktrees/rp-hookup`, from `integration/next`), pushed, not merged.
  `RETURN_PATH::DielectricGap` is `BOARD_IMPEDANCE::DielectricHeight`; the
  provider builds one `BOARD_IMPEDANCE` per run and takes h
  (`GetDielectricHeight`) and the tuning-profile references
  (`GetReferenceLayers( item, layer, &fromProfile )`) from it, so the DRC and
  the impedance panel can't disagree. No number changed (a negative
  thickness in a hand-edited stackup now counts as 0, as in the panel).
  Tests `qa_pcbnew -t DRCReturnPathImpedance`.
  Limits: stock KiCad 10 rejects rule files that use `return_path`; without
  `(layer ..)` or a tuning-profile row that names a reference, the reference
  is the nearest layer with a zone (the impedance panel models the adjacent
  copper layers for such a row instead: plan Change 2, on purpose);
  stitching looks at each side's primary plane only.
- **Feature 4, xSignals: built, awaiting review** (2026-12-09) on
  `feature/xsignals` (worktree `worktrees/xsignals`), pushed, not merged,
  not installed. Plan `docs/plans/2026-12-09-xsignals.md`; see
  "Feature 4: xSignals" below.
- **`integration/next`** (worktree `worktrees/next`, 2026-12-09): `custom/10.0` +
  `feature/polish`, `feature/return-path-drc`, `feature/impedance-profiles`,
  `feature/xsignals`, merged in that order (`--no-ff`), not merged into
  `custom/10.0`. Conflicts kept both sides (the `.kicad_pro` params
  `rotated_grid` (as `PARAM_GRID_ROTATION`), `kicad_custom_impedance`,
  `kicad_custom_xsignals`; the DRC constraints `return_path` and the net-chain
  ones; all project-file tests). Verified: full qa_pcbnew (1406), qa_common
  (1148), qa_eeschema (811) and the `scripts/tests` all pass. Feature 5 branches
  from here.
- **Feature 5, SI reflection analysis: built, awaiting review** (2026-12-09) on
  `feature/si-reflection` (worktree `worktrees/si-reflection`, from
  `integration/next`), pushed, not merged, not installed. Plan
  `docs/plans/2026-12-09-feature-5-si-reflection.md`, research
  `docs/research/2026-12-09-feature-5-si-reflection.md`; see "Feature 5: SI
  reflection" below.
- **Feature 6, PDN DC IR drop: built, awaiting review** (2026-12-10) on
  `feature/pdn-ir-drop` (worktree `worktrees/pdn`, from `integration/next`),
  pushed, not merged, not installed. Plan
  `docs/plans/2026-12-09-feature-6-pdn-ir-drop.md`, research
  `docs/research/2026-12-09-feature-6-pdn-ir-drop.md`; see "Feature 6: PDN IR
  drop" below.
- **Feature 7, any-angle routing: built, in review** (2026-12-10) on
  `feature/any-angle-routing` (worktree `worktrees/any-angle`, from
  `integration/next` @ 8f34bfd9cf), pushed, not merged, not installed. Plan
  `docs/plans/2026-12-09-feature-7-any-angle-routing.md`, research
  `docs/research/2026-12-09-feature-7-any-angle-routing.md`; see "Feature 7:
  any-angle routing" below.
- **Feature 8a, Grid Angle panel: installed** (2026-12-10) from
  `feature/grid-angle-panel` (worktree `worktrees/grid-angle`, from
  `custom/10.0` @ 3a1a60a5b8); final review fixes in c6d5055721; `custom/10.0`
  fast-forwarded and installed as 10.0.8-160-gc6d5055721-custom. Spec
  `docs/plans/2026-12-10-grid-angle-panel-design.md`, plan
  `docs/plans/2026-12-10-grid-angle-panel.md`. Code: presets in
  `common/project/grid_angle_presets.cpp` (`rotated_grid.presets` in
  `.kicad_pro`), model `pcbnew/grid_angle/grid_angle_panel_model.cpp`, pane
  `pcbnew/widgets/grid_angle_panel.cpp` + `pcbnew/pcb_edit_frame_grid_angle.cpp`
  (View ▸ Panels ▸ Grid Angle). Tests: `qa_common -t GridAnglePresets:ProjectFile`,
  `qa_pcbnew -t GridAnglePanelModel`.
- **Feature 8b, Track Widths panel: installed** (2026-12-15) from
  `feature/track-widths-panel` (worktree `worktrees/track-widths`, from `custom/10.0` @
  c7ec99da53); final review fixes in 634f07d87e; `custom/10.0` fast-forwarded and installed
  as 10.0.8-168-g57810a8f5e-custom. Spec `docs/plans/2026-12-15-track-widths-panel-design.md`, plan
  `docs/plans/2026-12-15-track-widths-panel.md`. View ▸ Panels ▸ Track Widths: for the
  highlighted net(s) (else the selection's one net) the track width rule on every copper
  layer — recommended (opt), min, max, rule — active layer ▶. Code: `pcbnew/track_widths/`
  (`net_track_widths.*`: `ComputeNetTrackWidths` = `EvalRules( TRACK_WIDTH_CONSTRAINT )` per
  layer on a transient track outside the board; `track_widths_panel_model.*`: which nets,
  grouping, cap 8, text), pane `pcbnew/widgets/track_widths_panel.*` (HTML_WINDOW, a
  BOARD_LISTENER, idle while hidden) + `pcbnew/pcb_edit_frame_track_widths.cpp`; hook
  `PCB_BASE_FRAME::OnHighlightOrSelectionChanged()` called from `PNS::TOOL_BASE::highlightNets`,
  `BOARD_INSPECTION_TOOL` (HighlightNet / HighlightNetChain / ClearHighlight), the net
  inspector, the search pane, the appearance panel's net-class highlight, cross-probing and
  `PCB_CONTROL::UpdateMessagePanel`; layer in `SetActiveLayer`, rules in
  `CommonSettingsChanged`. The panel never keeps a `BOARD*` (a replaced board is deleted
  before `OnBoardLoaded`) and notifications only start a 30 ms one-shot timer
  (`InitEngine` notifies listeners before its rules are compiled). Tests: `qa_pcbnew -t 'TrackWidths*'`, board
  `qa/data/pcbnew/track_widths/`. Limits: the router does not highlight on hover, so the
  panel follows a route from its first click, not before; rule-area (`insideArea`) rules never
  show; a min-only custom rule keeps the net class's recommended value (that is what DRC and
  the router use).

## What the rename changed (every place)

Names: product **KiCad Custom**, folder/app name **kicad-custom**, desktop app
id **org.kicad.kicad-custom**, version suffix **-custom**. File formats are
untouched: boards still say `(generator "pcbnew") (generator_version "10.0")`.

| Where | What |
|---|---|
| `CMakeLists.txt` | `KICAD_CONFIG_DIR` defaults to `kicad-custom`; new cache vars `KICAD_USER_DIR_NAME` (`kicad-custom`) and `KICAD_PRODUCT_NAME` (`KiCad Custom`), passed to C++ as compile definitions |
| `common/CMakeLists.txt` | `KICAD_VERSION_EXTRA` defaults to `custom` → full version `10.0.8-<n>-g<sha>-custom` |
| `include/paths.h` | Linux data/cache folder name (`KICAD_PATH_STR`) comes from `KICAD_USER_DIR_NAME` → `~/.local/share/kicad-custom`, `~/.cache/kicad-custom` |
| `include/build_version.h`, `common/build_version.cpp` | `GetProductName()`, `BrandAboutTitle()` (every standalone word "KiCad" → "KiCad Custom", also in translations; "KiCadette"/"KiCadu" untouched), `BrandWindowTitle()` (appends " — KiCad Custom" unless empty, the product name, or already ending with " — KiCad Custom" [+ version]) |
| `include/eda_base_frame.h`, `common/eda_base_frame.cpp` | every frame's About title goes through `BrandAboutTitle`; the constructor and a `SetTitle()` override brand window titles (so frames that never call `SetTitle()` — 3D viewer, CvPcb — are branded too) |
| `common/tool/tool_action.cpp` | Help > "About KiCad" shows "About KiCad Custom" (msgid unchanged, translations kept) |
| `kicad/kicad_manager_frame.cpp`, `kicad/kicad.cpp` | project manager title and app display name use the product name |
| `cmake/KiCadAppNames.cmake` | non-flatpak builds use app id / icon / MIME prefixes `org.kicad.kicad-custom` |
| `resources/CMakeLists.txt` | icons are renamed whenever `KICAD_ICON_PREFIX` is set (was flatpak only); product name passed to the metainfo step |
| `resources/linux/launchers/*.desktop.in` (6), `resources/linux/metainfo/org.kicad.kicad.metainfo.xml.in` | `Name=`/`<name>` use `@KICAD_PRODUCT_NAME@` |
| `qa/tests/common/test_custom_build_identity.cpp` | suite `CustomBuildIdentity` (folders, env overrides, version suffix, product name, About/window titles, shared instance checker) |
| `kicad/cli/command_version.cpp` | `kicad-cli version` / `--version` / `--format plain` print the full build version (`10.0.8-…-custom`) |
| `kicad-custom/scripts/` | `build.sh` (configure/build/test/install to `~/opt/kicad-custom`; refuses before building to install from a checkout not on `custom/10.0` (`--force`), into `~/opt/kicad-rotgrid`, from another build's folder or over a running instance — `--check-only`; registers desktop entries, KiCad file types + icons for the user, and kicad-custom as default app), `install-libraries.sh` (official libraries → `~/opt/kicad-libraries/10.0`), `kicad-custom` launcher (one-time settings import from `~/.config/kicad/10.0` into kicad-custom's settings folder, `$KICAD_CONFIG_HOME/10.0` if set; libraries from `~/opt/kicad-libraries/10.0`), `link-fixups.cmake`, tests (`tests/test_*.sh`) |
| KiCAD-Plugins `install.sh` | also links plugins into `~/.local/share/kicad-custom/10.0/plugins` |
| KiCAD-Plugins `kicad-build/kicad-rotgrid` | legacy launcher prefers `~/opt/kicad-libraries/10.0` over the flatpak's libraries |

Deliberately **not** renamed: file-format generator strings; the single-instance lock `/tmp/org.kicad.kicad` (shared, as
upstream); `.kicad_pro` and every other file extension and MIME type. Stock
config `~/.config/kicad` is only ever read (first-run copy), never written.

## History: rotated grid (branch `rotgrid/10.0`)

Plan (approved 2026-12-09): `docs/plans/2026-12-09-rotated-grid.md` (this folder). Whole
PCB grid rotated by θ about the grid origin; cursor snaps to it; the router
works in that frame. θ saved per board in `.kicad_pro`. θ = 0 = stock.

- Source: fork `github.com/GabeCasciano/kicad-source-mirror` (personal
  account, created 2026-12-09), clone `~/src/kicad`, branch `rotgrid/10.0`
  from tag `10.0.8`; `upstream` = KiCad's GitHub mirror.
- Build/run (KiCAD-Plugins repo): `kicad-build/build.sh` (deps check, configure, build, install to
  `~/opt/kicad-rotgrid`), `kicad-build/kicad-rotgrid` (launcher; flatpak
  libraries via `KICAD10_*_DIR`), `kicad-build/kicad-rotgrid.desktop.in`.
- Build deps installed on **gabe-deb-desk** (2026-12-09; `sudo` there works
  without a password). Source on that machine: the sibling checkout
  `~/Documents/Projects/KiCAD-Mods/kicad-source-mirror` (build dir `build/`);
  `build.sh` and the launcher find it automatically.
- Progress log (newest last; keep it current so work can resume):
  - 2026-12-09 02:30 — fork created; partial clone of `10.0`; branch
    `rotgrid/10.0` at `10.0.8`; build/launcher scripts written. Waiting on
    the apt install to build. Code phases start without compiling.
  - 2026-12-09 02:47 — Phases 1–3 code written and pushed to the fork
    (commits 9c1e785 … 9e18819; patch series exported to
    `kicad-build/patches/`): grid angle state + `.kicad_pro` storage +
    actions (Place menu: Grid Angle…, Align Grid to Footprint, Reset Grid
    Angle); rotated grid drawing (OpenGL + Cairo) and snapping
    (GAL::GetGridPoint, GRID_HELPER, AlignToSegment/Arc, arrow keys);
    router frame (`pcbnew/router/pns_frame.*`, iface sync/commit/rules/
    preview, router tool boundary). Tests added: project-file round trip,
    rotated snapping, PNS::FRAME. **Nothing compiled yet.** A fresh-eyes
    compile/logic review was dispatched; apply its findings first.
  - 2026-12-09 03:09 — review done and applied (dbb0af5): the one compile
    blocker (`std::unordered_map<VECTOR2I>` — KiCad deletes that hash; now
    `std::map`), frame point-pairs kept across re-syncs, DRC conversions
    don't remember points, angle input validated. `pns_frame.cpp` and
    `test_pns_frame.cpp` pass `g++ -fsyntax-only -Wall` against the tree
    (stub config/wx headers in the job tmp dir); everything else still
    needs the real build. Diff-pair gateway tolerance added (521e108).
    Known, accepted: every `.kicad_pro` saved by this build gains
    `"rotated_grid": {"angle_deg": 0.0}`; undo of Align Grid to Footprint
    restores the origin but not the angle; construction-line and
    point-editor snapping still board-aligned; tuning patterns board-aligned;
    router debug dumps from a rotated session won't replay.
  - 2026-12-09 03:15 — point-editor quantization follows the rotated grid
    (f751e76). **Verified with the stock flatpak KiCad 10.0.8**: a scratch
    project with `"rotated_grid": {"angle_deg": 21.0}` opened in pcbnew and
    saved via the API keeps the key (file rewritten, key intact) — the
    per-board storage is safe for flatpak users/colleagues.
  - 2026-12-09 03:14 — router integration test added (399257d):
    `qa/tests/pcbnew/test_pns_rotated_routing.cpp` + board
    `qa/data/pcbnew/rotated_grid/rotated_pads.kicad_pcb` (two pads on parts
    rotated 21°, validated with kicad-cli): routes U1→U2 through the real
    router in frames of 21/69/0° and checks angles + exact pad endpoints.
  - 2026-12-09 03:27 — construction-line snapping follows the rotated grid
    (f30c481). Second fresh review (dbb0af5..399257d): no compile errors;
    traced the router's default path and confirmed the routing test's
    expectations (21° → segments at 21° and −24°, all within 4e-5°). Its
    fixes applied (0f33f25): test teardown order (iface must outlive
    router) + StopRouting, pivot away from the pads, settings pinned;
    point-editor single-axis re-snap; frame point-pair cap 200k.
    Patches: 11 in `kicad-build/patches/`.
  - 2026-12-09 06:25 — paused at Gabriel's request (he left at 06:30). Build
    deps still not installed (needs his `sudo apt install …`, printed by
    `kicad-build/build.sh`). Fork branch `rotgrid/10.0` at 0f33f25, clean.
  - 2026-12-09 ~12:00 (gabe-deb-desk) — **first build: compiles cleanly**,
    no source fixes needed. Fixed in `build.sh`: nng has no `.pc` file
    (CMake config only); test filter now
    `PNS*:PnsWalkaroundArcs:PnsRotatedFrame:PnsRotatedRouting` + qa_common
    `GridHelperTest:ProjectFile`; mold's order-insensitive archive pulls broke
    4 side targets → `link-fixups.cmake` links those with GNU ld. All 34
    router/rotated tests + 31 grid/project-file tests pass. Installed to
    `~/opt/kicad-rotgrid` (`kicad-cli version` → 10.0.8-…-rotgrid).
    Gabriel asked to "move traces normally on the rotated grid": move tool's
    45/90 snap lines + arrow-key axis lock now follow the grid (a3f8adf; the
    old board-aligned axis lock also bent rotated arrow-key moves). Router drag
    (D, click-drag, footprint drag) already went through the frame. Patches: 12.
  - Next: Gabriel's manual GUI check (checklist in `kicad-build/README.md`),
    then fix what he finds. Not covered by tests yet: Cairo grid drawing.
    (Drag and diff pairs in a 21° frame: covered since feature/polish,
    `PnsRotatedRouting`, boards `rotated_track` / `rotated_diff_pair`.)

## Feature 4: xSignals (branch `feature/xsignals`)

Chains of nets through series parts (2-pad R/C/L/ferrite, isolated resistor
array elements); chain totals for length and delay; DRC, matched groups,
tuner and net inspector on the totals. Upstream master's net-chain work
(MRs 2026: bridging, topology, chain DRC, tuner, inspector) is ported in
`port: …` commits; the fork's own logic is in `xsignals: …` commits. Mode Off
(the default for every project) builds no chains: stock behaviour, no file
changes. Nothing is written to `.kicad_pcb`; the settings live under the
`.kicad_pro` key `kicad_custom_xsignals` (stock KiCad keeps unknown keys),
written only once xSignals has been used and then replaced, not merged.

| Where | What |
|---|---|
| `include/project/xsignals_settings.h`, `common/project/xsignals_settings.cpp`, `project_file.{h,cpp}` | `XSIGNALS_SETTINGS` (mode off/auto/marked, chain-name overrides, end pads), versioned JSON; newer versions kept verbatim and read-only |
| `pcbnew/xsignals/net_chain_builder.*` | which parts bridge (mode, field `xSignal`=force/block/array, component class `xSignal`, `R_Array_Convex_*`/`R_Array_Concave_*`), chain naming, ends, P/N partners, notes |
| `pcbnew/xsignals/net_chains.*`, `board.{h,cpp}`, `netinfo*` | `BOARD::GetNetChains()` (`ForNet`, `Find`, `Coupled`), rebuilt on load, net sync, part edits, Board Setup OK |
| `pcbnew/net_chain_bridging.*`, `pcbnew/drc/drc_chain_topology.*` (port) | bridge delay, chain partition and trunk/stub topology |
| `pcbnew/xsignals/net_chain_totals.*` | one chain total (trunk measured like net length, + bridges), `ChainRemaining`; cached per board state (chains generation, time stamp, BOARD change notifications) |
| `pcbnew/xsignals/net_chain_path.*` | ordered chain path (trunk segments, stubs) for SI (feature 5) |
| `pcbnew/drc/*`, `common/drc_rules.keywords`, `pcbexpr_functions.cpp` | `net_chain_length`, `stub_length`, `net_chain_skew` (fork), `inNetChain()`, `hasNetChain()`; rules help pages |
| `pcbnew/router/pns_*meander*`, `pns_kicad_iface.*`, `pns_router.h` | tuners count the rest of the chain (`GetChainExtras`); P/N chain totals in skew and diff-pair tuners |
| `pcbnew/generators/pcb_tuning_pattern.*` | HUD chain total and "Remaining" (green inside the rule) |
| `pcbnew/widgets/pcb_net_inspector_panel*`, `tools/board_inspection_tool.*`, `pcb_selection_tool.*`, `pcb_actions.*` | inspector chain columns (hidden without chains), group by chain, highlight/select chain; none of it with xSignals Off (`XSignalsOn()`) |
| `pcbnew/xsignals/xsignals_inspector_columns.*` | inspector layout in stock 10's column numbers when Off, converted (not reset) on a mode change |
| `pcbnew/dialogs/panel_setup_xsignals.*`, `pcbnew/xsignals/xsignals_panel_model.*`, `dialog_board_setup.*` | Board Setup ▸ Design Rules ▸ xSignals (mode, names, ends, preview); Import Settings brings it with Custom Rules |
| `qa/tests/pcbnew/xsignals/`, `net_chains/`, `drc/test_drc_*chain*` | suites `XSignals*`, `NetChain*`, `DRCNetChain`, `DRCChainTopology`, …; boards in `qa/data/pcbnew/xsignals/` (`byte_lane` = DDR byte lane) |

Limitations: bussed or odd-pin arrays never bridge; arrays bridge only by
field `xSignal=array` or an `R_Array_Convex/Concave_*` footprint; a branched
chain's tuner extras are approximate (trunk total minus the tuned net); an
in-pad wiggle of several segments isn't straightened on the trunk; chains
tagged by hand (upstream's net attribute) are plain nets to `net_chain_skew`;
stock v11 ignores the fork's chains (it reads its own); the new rule tokens
are a rules error in stock 10 (the board itself opens fine). A termination
network across a P/N pair (split, RC, or a resistor after the AC caps) is
never a bridge (each net goes to the leg it is nearer to; parts between the
sides are refused with a note). The Board Setup page shows a chain's Total
only once the board has that chain as previewed ("after OK" otherwise). With
xSignals Off the editor is stock KiCad 10's: tuning HUD, net inspector
(columns, menus, CSV, layout saved in stock's numbers), Select menu, and the
files (no `.kicad_prl` `group_by_net_chain`, no `.kicad_pro` key). Remaining
Off-mode differences: Preferences ▸ Hotkeys lists the two chain actions (the
action list is app-wide, not per project), and the ported upstream fix to the
N leg's delay changes time-domain diff-pair tuning results.

Manual test recipe (fresh scratch config; `build/` binaries, run from build dir):
1. Open `qa/data/pcbnew/xsignals/byte_lane.kicad_pro`. Board Setup ▸ xSignals:
   Auto, 9 chains with totals (DQ5 39.2 mm, the rest 40.0 mm). Rename `DQ0` →
   `BL0_DQ0`, OK, save, reopen: the name stays. Field `xSignal=block` on R6
   (DQ5's part) → DQ5 leaves the list. Off → inspector chain columns vanish.
2. DRC (Auto): DQ5 `net_chain_length` (39.2 < 39.8 mm) and `net_chain_skew`
   (-0.8 mm vs DM0), each naming chain 'DQ5' and selecting its items.
   `kicad-cli pcb drc` on the board reports the same two.
3. Tune DQ5_R with the single-track tuner: HUD "DQ5_R | DQ5", chain 39.2 mm,
   39.8/40.2, Remaining +0.800 mm, turning green once inside the window.
4. Net inspector: Chain columns, Group by net chain. Right-click a DQ track ▸
   Net Chains ▸ Highlight Net Chain, and ▸ Select ▸ Select All Tracks in Net
   Chain. On a board without chains the Net Chains submenu and the chain
   columns don't show (Select ▸ Select All Tracks in Net Chain still does).

## Feature 5: SI reflection (branch `feature/si-reflection`)

Inspect ▸ Reflection Analysis… (`PCB_ACTIONS::siReflectionAnalysis`, `SI_TOOL`,
modeless `DIALOG_SI_REFLECTION`): a routed net or diff pair, through feature 4's
chains, becomes an ngspice transient — TXL lines (a coupled span as its even
and odd modes: two TXLs behind ideal mode transformers, because ngspice 44's
CPL corrupts memory across runs) with feature 2's Z0/delay per layer and
width plus DC copper R, vias as π models, drivers as a PWL step behind Rs or
an IBIS driver, receivers C_in / R_term / R_diff or IBIS — and the probed
pads are plotted with delay, overshoot, ringback and settling.

- pcbnew never links ngspice: it calls the eeschema kiface through KIWAY
  (`KIFACE_SI_SPICE_RUN`, `KIFACE_SI_IBIS_SUBCKT`; `eeschema/sim/si_spice_service.*`,
  `pcbnew/si/si_spice_client.*`). The one libngspice is shared with the
  schematic simulator: the service saves and restores its reporter, listener,
  current plot and loaded circuit (eeschema's tuners and multi-run steps rerun
  it without reloading), answers "busy" while that simulator runs, and fails a
  run that ends before its stop time ("incomplete").
- Run and Export rebuild the net from the board as it is then
  (`SI_SESSION::Build` refreshes; the dialog is modeless and the chain and
  topology hold board pointers), keeping the setup in the dialog.
- Code: `common/si/` (models, circuit, netlist writer, waveform metrics),
  `pcbnew/si/` (topology, coupled spans, line params, setup, circuit builder,
  chain adapter, IBIS provider, session), `pcbnew/dialogs/dialog_si_reflection.*`,
  `pcbnew/tools/si_tool.*`.
- Project data: `.kicad_pro` → `kicad_custom_si` (version 1), written only once
  the dialog has been run on a net (in memory; saved with the project). Stock
  KiCad ignores it; a newer version's section is kept untouched.
- Tests: qa_pcbnew `Si*` + `DiffPairGeometry`, qa_common
  `SiModels:SiNetlistWriter:SiWaveformMetrics:ProjectFile`, qa_spice (needs
  `KICAD_SPICE_QA=ON`, which `build.sh` passes through)
  `SiSpiceService:SiReflection:SiIbis`. Goldens in
  `qa/data/pcbnew/si/` (regenerate with `KICAD_SI_UPDATE_GOLDEN=1`; fixtures from
  `make_fixtures.py`).
- Limits: constant (DC) copper R, no dielectric or skin loss; via formulas
  ±20 %; no crosstalk, field solver, eye diagram, broadside pairs, plane
  effects or package parasitics; IBIS drivers add 0.5–2 s a run.

## Feature 6: PDN IR drop (branch `feature/pdn-ir-drop`)

View ▸ Panels ▸ IR Drop (also Inspect ▸ IR Drop; `PCB_ACTIONS::showPdnPanel`)
docks a pane in its own AUI column (`.Right().Layer(4).Row(2)`, beside the
impedance panel). An analysis is a power net, an optional return net (none =
ideal return), sources (parts at a voltage) and sinks (parts drawing a
current, optional min V). Run meshes the net's copper on every layer and
solves the DC voltage: P1 triangles (stiffness × t/ρ) per layer, via and PTH
barrels as resistors R = ρh/(π(d+t)t) between the layers they land on, each
port pad an equipotential super-node, sinks split I/n over their pads, the
voltage relative to the highest source. Results: sink table (worst pad,
drop, PASS/FAIL), sources, the busiest vias, a summary (total I, copper
loss, max |J| averaged over 0.5 mm, unknowns, time), CSV (C number format in
any locale); the drop or |J| drawn over the active or a chosen layer with a
cursor readout, only while the pane is open, only inside the viewport.

| Where | What |
|---|---|
| `thirdparty/eigen` (3.4.0 from master, MPL2 modules only), `thirdparty/cdt` (CDT 2.1.0, MPL2) | sparse LDLT / IC, constrained Delaunay + refinement |
| `include/project/pdn_settings.h`, `common/project/pdn_settings.cpp`, `project_file.*` | `.kicad_pro` → `kicad_custom_pdn` (version 1); no key until an analysis exists; a newer version is kept verbatim and the panel is read-only |
| `pcbnew/pdn/pdn_board_model.*`, `pdn_point_locator.h` | copper per layer (tracks, vias, pads, net shapes, fills), port-pad anchors, via/PTH landings and barrels (blind, buried, backdrill); `PdnRefillNetZones` (refill-and-compare fill check), `PdnStackupKey` |
| `pcbnew/pdn/pdn_mesher.*` | CDT + Ruppert (20°, area √3/4·h²), triangles kept by centroid in copper, anchor tagging; 3 M Steiner budget per layer |
| `pcbnew/pdn/pdn_solver.*` | FEM assembly, union-find super-nodes, LDLT ≤ 250 k unknowns else IC-preconditioned CG (polls cancel every 4 iterations), |J|, barrel currents, loss, KCL residual |
| `pcbnew/pdn/pdn_analysis.*` | `PdnPrepare` (reads the board) / `PdnCompute` (any thread; no exception escapes) / `PdnRun`; mesh floor 0.05 mm; refuses > 5 M estimated triangles |
| `pcbnew/pdn/pdn_field.*`, `pdn_heatmap_item.*` | probe V and |J| at a point, raster with viridis; the map is drawn as colour runs on `LAYER_GP_OVERLAY` |
| `pcbnew/pdn/pdn_panel_model.*`, `pcbnew/widgets/pdn_panel.*`, `pcb_edit_frame_pdn.cpp` | setup from the selection, rows, CSV, staleness, which nets' fills were checked; the dock panel, run on the thread pool, timer-driven gauge and readout |
| `pcb_edit_frame.cpp` | `OnModify()` tells the panel (Board Setup changes fire no item event); `SetActiveLayer()` moves the map |
| `pcbnew_settings.*` | `aui.show_pdn_panel` (false), `aui.pdn_panel_width` |

- Default behaviour: hidden panel, one new View ▸ Panels entry and one Inspect
  entry; no board-format change; no new DRC results; `.kicad_pro` unchanged
  until an analysis is added.
- Run: first the analysed nets' zones are refilled into an undoable commit and
  compared with their fills (KiCad flags a zone for refill only when the zone
  itself is edited, and its own check leaves no trace when declined); if they
  differ, "The zone fills of … are out of date. Refill them before
  analysing?" — Yes keeps the refill (one undo step), No keeps the old fills
  and the results say "Zones not refilled". Skipped while no copper, outline
  or Board Setup change happened since the last check. Then the board is read
  on a worker behind a modal progress window (only shown after 300 ms; 2.6 s
  for GND on `vme-wren`, 12 layers); meshing and solving run in the
  background while the editor stays usable; Cancel stops within a few CG
  iterations.
- Out of date ("Results out of date — Run again"): copper, footprint or outline
  edits, a stackup change in Board Setup, an edit of the shown analysis' setup.
  Setup edits mark the board modified (saved with it, in `.kicad_pro`) without
  `OnModify()`, so they do not mark zone fills dirty.
- Tests: qa_pcbnew `Pdn*` (92 cases: `PdnThirdParty`, `PdnMesher`,
  `PdnSolver`, `PdnBarrel`, `PdnExtract`, `PdnAnalysis`, `PdnConvergence`,
  `PdnField`, `PdnPanelModel`, `PdnUi`), qa_common `ProjectFile`. Analytic
  targets: strip 5 squares 2.4571 mV; annulus R 0.17998 mΩ at h = 0.25
  (−0.06 %, errors 0.74/0.09/0.06 % at h = 1/0.5/0.25); L-bend corner 0.555
  squares; 1 via 1.339 mV, 4 vias 0.335 mV each. Demo board
  `qa/data/pcbnew/pdn/pdn_demo.kicad_pro` (regenerate:
  `KICAD_PDN_WRITE_DEMO=1 qa_pcbnew -t PdnConvergence/PdnWriteDemoBoard`).
  `PdnPanelModel/GuessVoltageIgnoresLocale` and `CsvIgnoresLocale` need a
  decimal-comma locale and warn "skipped" without one; this machine has
  none installed: `localedef -i de_DE -f UTF-8 <dir>/de_DE.UTF-8` and run
  with `LOCPATH=<dir>`.
- Limits:
  - DC only, isothermal (one temperature for all copper), copper ρ only;
    no self-heating, no AC/PDN impedance, no current-limit DRC.
  - Linear triangles underestimate the drop slightly: ≈1 % at the default
    0.5 mm mesh on the demo plane (2.495/2.514/2.525 mV at h = 1/0.5/0.25);
    PASS/FAIL near the limit is not conservative — refine the mesh there.
  - Port pads are ideal equipotentials (no pad-to-die or solder resistance);
    sink current splits evenly over its pads.
  - The |J| map scale ends at the 0.5 mm-averaged peak; single triangles at
    copper corners (singular) saturate.
  - The map is 1024 px over the layer's copper with 32 levels per channel;
    it draws over every layer (overlay), so a non-active layer's map covers
    the copper above it.
  - Mesh size per analysis; boards over ~5 M estimated triangles are refused
    (raise the mesh size).
  - Not done: worker-thread `_()` strings, partly connected sinks still draw
    on their powered pads, isolated via rings on other-net layers are meshed
    (harmless), no warning when a via's layers are missing from the stackup.
- Manual recipe (after install): open `qa/data/pcbnew/pdn/pdn_demo.kicad_pro`
  → View ▸ Panels ▸ IR Drop → analysis "3V3" (U1 source 3.3 V; U2/U3/U4
  sinks 0.5/1/1.5 A) → Run: U2/U3/U4 drop ≈ 2.17/2.38/2.51 mV, the map on
  F.Cu, the cursor readout follows the mouse, PgDn shows B.Cu. Show ▸ |J|:
  hot spots at U1's pad and the neck. Set U4's Min V to 3.3 → amber "Results
  out of date" bar; Run → FAIL. Delete a GND via inside the 3V3 pour → amber
  bar; Run → "The zone fills of +3V3 are out of date…": No → Summary warns
  "Zones not refilled"; Yes → no warning, Ctrl+Z undoes the refill. Close the
  pane → the map leaves the canvas; reopen → it is back. Setup ▸ Mesh 0.05,
  Run, Cancel → stops within a second. Export CSV… writes
  `part,pads,current_a,…`. On a real board: select the regulator, + Source,
  select the loads, + Sink, set currents, Run.

## Feature 7: any-angle routing (branch `feature/any-angle-routing`)

Track Corner Mode ▸ Any Angle (Ctrl+Shift+Alt+W, router context menu) is a
corner style for Walk around: the track runs straight to the cursor and wraps
obstacles at their clearance with tangent lines and arcs centred on them (a
taut string). Choosing it switches the router to Walk around; a 45°/90° style
or Ctrl+/ turns it off; the status bar says "Any angle". '/' puts the wrap on
the other side; otherwise the shorter side wins. Results are plain
PCB_TRACK/PCB_ARC items, so boards open in stock 10.0.

| Where | What |
|---|---|
| `pcbnew/router/pns_any_angle_geom.*` | pins (disk centre, radius, wrap sense, group), tangents, `Tighten` (drops a pin only if its neighbours' tangent clears its own group and every other known group but the neighbours', within 1 nm), `BuildPieces`/`Realise` (integer chain; an arc only when sagitta ≥ 1 µm, else a corner 1 nm outside the disk) |
| `pcbnew/router/pns_any_angle_pins.*` | obstacle shape → convex groups of disks; hug radius = `GetClearance( obs, line, false )` + w/2 + 3 µm guard; circle/segment/rect/polygon/chain/arc (ARC_HIGH_DEF chords)/compound |
| `pcbnew/router/pns_any_angle_walkaround.*` | `ANY_ANGLE_WALKAROUND : ALGO_BASE`: per side, first collision → insert the hit group's wrap chain → tighten; a loop or 256 insertions or 100 ms (`m_PNSProcessClusterTimeout`) is STUCK with the prefix before the collision; sides within 1 µm tie to POS; a route end at the rule clearance (inside the guard) pulls that obstacle's hug radius in to it |
| `pcbnew/router/pns_line_placer.*` | guarded hooks: `routeStep` → `routeStepAnyAngle`, the straight initial line, `FlipPosture` side, side reset, and in `FixRoute`, for a head built by any-angle (whatever the mode is by then), a non-arc segment after an arc is committed as a segment (`ArcIndex()` files it under the arc) |
| `pcbnew/router/pns_routing_settings.*` | `any_angle` (JSON, default false); `AnyAngleActive()` = flag && Walk around |
| `pcbnew/router/router_tool.cpp` | the action `pcbnew.InteractiveRouter.SwitchRoundingAnyAngle`, exclusive check marks, status text |

- Default behaviour: unchanged. `PnsGolden45` replays 120 recorded 45°/90°
  routes (5 scripts × 2 boards × 4 corner styles × Walk/Shove/Highlight × 0°/21°
  frame, recorded on unmodified `integration/next`) and they still match; the
  same runs with `any_angle = true` in Shove/Highlight match too (80 runs).
  No diff in pns_walkaround/shove/optimizer/node/dragger/diff_pair*/meander*/
  frame or kimath.
- Tests: qa_pcbnew `PnsAnyAngleGeom` (19, incl. rows and polygon chains at
  every 1° rotation), `PnsAnyAnglePins` (6), `PnsAnyAngleWalk` (7),
  `PnsAnyAngleSettings` (3), `PnsAnyAngleRouting` (16: each route applied to
  the board and copper-DRC'd; shoving and dragging (walk, shove) an any-angle
  track, a route end at exact clearance, a mode change before commit), `PnsAnyAngleFrame`
  (0° vs 21° within 1.41 nm), `PnsAnyAnglePerf`, `PnsGolden45`; board
  `qa/data/pcbnew/any_angle/hug_obstacles.kicad_pcb`. `build.sh --tests` now
  runs `PNS*:Pns*`.
- Performance (RelWithDebInfo, gabe-deb-desk, `PnsAnyAnglePerf/ViaFieldMoveTime`,
  40 moves through the 4×4 via field): median 0.16 ms, max 8 ms per move
  (budget 5 / 150 ms).
- Limits:
  - Single tracks in Walk around only. Shove and Highlight ignore the flag
    (45° as before); diff pairs, drag (D/G) and length tuning stay 45°.
    Dragging or shoving an any-angle track re-45s the touched part (upstream
    #22361). The flag survives mode changes: back in Walk around it is on
    again.
  - Greedy side choice, like walkaround; '/' flips. No mouse-trail homotopy.
  - Dense areas or big keepouts can hit 256 insertions / 100 ms: the head
    stops before the first collision (as walkaround's stuck case).
  - Tracks sit 3 µm beyond the minimum clearance (the guard).
  - Pads with several sub-shapes (roundrect, custom) reach the router as one
    polygon, so they are hugged at its corners, not at round corners; arc
    tracks are hugged per ARC_HIGH_DEF chord.
  - The Router Settings dialog does not show the style; Ctrl+/ does not cycle
    into it.
  - The kimath `ArcIndex()` bug is worked around only for any-angle commits;
    45° rounded modes are untouched.
- Manual recipe (after install, or `kicad-custom/scripts/kicad-custom
  --build-tree pcbnew qa/data/pcbnew/any_angle/hug_obstacles.kicad_pcb`): hover
  TP1, X, Ctrl+Shift+Alt+W → status "Any angle / Walk around"; move to TP2 →
  the track bends over P1 with one small arc at clearance; '/' → under P1,
  '/' again → back; right-click ▸ Track Corner Mode → only Any Angle checked;
  click TP2 → seg-arc-seg committed, DRC clean. New route, Ctrl+/ → "45-degree".
  Router Settings (Ctrl+<) ▸ Shove → 45° posture, the menu shows 45 checked.
  Highlight collisions + Ctrl+Shift+Alt+W → back to Walk around, Any angle.

## Environment facts (gabe-deb-desk, checked 2026-12-09)

- Debian trixie, 32 cores, Sway (Wayland; KiCad under XWayland). Launcher
  menu is `bemenu-run` (lists executables on Sway's PATH, which includes
  `~/.local/bin`).
- Build deps installed; `sudo` works without a password. Linker: mold, with
  four side targets linked by GNU ld (`link-fixups.cmake`).
- No stock KiCad any more: the 10.0.8 flatpak was removed 2026-12-09 (its
  libraries were copied to `~/opt/kicad-libraries/10.0` first). KiCad's file types
  are defined by kicad-custom's MIME files in `~/.local/share/mime`.
- MIME defaults: kicad-custom for all KiCad types (explicit in
  `~/.config/mimeapps.list`, written by `build.sh`). Before: `.kicad_pcb`/`.kicad_sch`
  → flatpak, `.kicad_pro` → `kicad-rotgrid.desktop` (implicit).
- Full cold build ≈ 25 min; build dir ≈ 26 GB.
