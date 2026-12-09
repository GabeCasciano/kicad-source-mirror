# Rotated grid for KiCad 10's PCB editor (patched native build) — plan

## Context

Gabriel's boards have parts at odd rotations (21°, 69°). KiCad's grid and
router only work at 0/45/90° to the board axes, and plugins can't change that
(the IPC API has no hooks into the grid, cursor or router; the Trace
Straightener plugin only cleans up afterwards). He wants the **whole grid
rotated to an angle about the grid origin**, with normal routing (shove,
walkaround, 45/90 corners, grid snapping) happening square to it. That needs a
patched KiCad 10.0.8, built natively from source, living alongside the
existing flatpak.

## Decisions (Gabriel, 2026-12-09)

- **Scope:** grid drawing + cursor snapping (all tools) + router follow the
  grid angle. Other tools' 45/90 line constraints (graphic lines, move axis
  lock) stay board-aligned.
- **Storage:** per board, in the project file **`.kicad_pro`** (committed, so it
  syncs through git; lobster ignores `*.kicad_prl`). Never in `.kicad_pcb`
  (stock KiCad rejects unknown `(setup …)` tokens).
- **Private patch on KiCad 10.0** (tag `10.0.8`, branch `10.0`), not master,
  so boards stay readable by the flatpak and colleagues.
- **I create the fork** in his **personal** GitHub `GabeCasciano` (not
  mecka-ai). `gh` is logged in as GabeCasciano (checked); upstream mirror
  `KiCad/kicad-source-mirror` has `10.0` and tag `10.0.8` (checked).
- Build/install scripts, docs and an exported patch series live in
  `~/Documents/KiCAD-Plugins` (no new repo); the KiCad source lives in the fork.

## Approach

One runtime source of truth: the GAL holds the grid origin already; add a grid
rotation θ beside it. Everything else reads θ + origin from there.

1. **Grid angle state, storage, UI.** `PROJECT_FILE` gets a uniquely named
   key (e.g. top-level `rotated_grid.angle_deg`; no schema-version bump).
   `PCB_EDIT_FRAME` loads it after board load and pushes it to the GAL; saves
   it back. UI: an **Angle** field in the Grid Origin dialog (pcbnew-specific
   handler for `ACTIONS::gridOrigin`), plus new actions **Set Grid Angle From
   Selected Footprint** (orientation; optionally its position as origin) and
   **Reset Grid Angle**, next to `gridSetOrigin` in the Place menu / origin
   toolbar group; status-bar indicator when θ ≠ 0. Footprint editor stays 0.
2. **Rotated grid drawing and snapping.** Draw the grid rotated about the
   origin in both backends; snap the cursor to rotated grid points in every
   tool (math in doubles: `q = R(−θ)(p−O)`, snap per axis, `O + R(θ)q`, one
   final round).
3. **Router in the rotated frame** (transform-layer design, medium risk, the
   router's geometry kernel untouched): board geometry enters PNS rotated by
   −θ about the grid origin; results/preview/cursor leave rotated by +θ. A
   **snap-back map** (PNS point → original board point, filled during sync)
   restores exact coordinates for untouched endpoints, because PNS joints match
   on exact position and ~4% of junctions would otherwise break at 69°.
   **θ = 0 bypasses everything** (stock behaviour byte-for-byte).

## Phases

Each phase ends with a build, its tests, a commit pushed to the fork branch, and
the patch series re-exported to KiCAD-Plugins. Gabriel can try any phase's build.

### Phase 0 — fork, toolchain, baseline build (~½ day incl. build time)
- `gh repo fork KiCad/kicad-source-mirror --clone=false` (lands in
  GabeCasciano). Partial clone to `~/src/kicad`
  (`git clone --filter=blob:none --branch 10.0 git@github.com:GabeCasciano/kicad-source-mirror.git`),
  branch `rotgrid/10.0` from tag `10.0.8`; add the upstream mirror as `upstream`.
- **Gabriel runs** (sudo): `sudo apt install build-essential cmake ninja-build
  pkgconf git swig libwxgtk3.2-dev libwxgtk-webview3.2-dev python3-wxgtk4.0
  libgtk-3-dev libocct-data-exchange-dev libngspice0-dev libboost-dev
  libboost-locale-dev libboost-test-dev libglm-dev libcairo2-dev
  libpixman-1-dev libcurl4-openssl-dev libprotobuf-dev libprotoc-dev
  protobuf-compiler libnng-dev libgit2-dev libsecret-1-dev libzstd-dev
  unixodbc-dev libpoppler-glib-dev libspnav-dev libwayland-dev
  libharfbuzz-dev libfontconfig-dev libfreetype-dev zlib1g-dev python3-dev
  python3-venv mold ccache` (all in trixie at OK versions; checked).
- `KiCAD-Plugins/kicad-build/build.sh`: configure
  `-G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_INSTALL_PREFIX=$HOME/opt/kicad-rotgrid
  -DCMAKE_INSTALL_RPATH=$HOME/opt/kicad-rotgrid/lib -DUSE_CCACHE=ON
  -DKICAD_USE_CMAKE_FINDPROTOBUF=ON -DKICAD_SPICE_QA=OFF -DKICAD_UPDATE_CHECK=OFF
  -DKICAD_INSTALL_DEMOS=OFF -DKICAD_VERSION_EXTRA=-rotgrid -DCMAKE_CXX_FLAGS=-fuse-ld=mold`,
  build (~25–45 min), install. Build **unmodified 10.0.8 first** as the
  baseline; record `qa_pcbnew -t 'PNS*'` results.
- Launcher `kicad-build/kicad-rotgrid` (sets `KICAD10_SYMBOL_DIR`,
  `KICAD10_FOOTPRINT_DIR`, `KICAD10_3DMODEL_DIR`, `KICAD10_TEMPLATE_DIR` to the
  flatpak's `/var/lib/flatpak/runtime/org.kicad.KiCad.Library.*/x86_64/stable/active/files/...`)
  + `.desktop` entry "KiCad (rotated grid)". Copy global lib tables from the
  flatpak config into `~/.config/kicad/10.0` on first run. Re-run the repo's
  `install.sh` so plugins link into `~/.local/share/kicad/10.0/plugins`.
- Check: baseline opens a **copy** of the lobster board; flatpak unaffected.

### Phase 1 — grid angle state, storage, UI (~½ day)
- `GAL`: `m_gridRotation` + `SetGridRotation/GetGridRotation`
  (`include/gal/graphics_abstraction_layer.h`; don't reuse `m_rotation`, which
  rotates the whole view). Carry it in `EDA_DRAW_PANEL_GAL::SwitchBackend`
  (`common/draw_panel_gal.cpp` ~763/844).
- `PROJECT_FILE` param (`common/project/project_file.cpp/.h`); load in
  `PCB_EDIT_FRAME::LoadProjectSettings` / `OnBoardLoaded`
  (`pcbnew/pcbnew_config.cpp`, `pcb_edit_frame.cpp`), save in
  `saveProjectSettings`; mark project modified on change.
- Actions in `pcb_actions.cpp/.h` + handlers in `PCB_CONTROL`
  (`pcbnew/tools/pcb_control.cpp`, beside `GridPlaceOrigin`/`DoSetGridOrigin`),
  Grid Origin dialog with angle, menu/toolbar entries
  (`menubar_pcb_editor.cpp`, `toolbars_pcb_editor.cpp`).
- Tests: settings round-trip (qa); **stock flatpak keeps the key**: inject it
  into a scratch project, open in the flatpak, save via the API
  (`board.save()`), confirm the key survives.

### Phase 2 — rotated grid drawing + snapping (~1–2 days)
- Drawing: `OPENGL_GAL::DrawGrid` (`common/gal/opengl/opengl_gal.cpp:1976`)
  and `CAIRO_GAL_BASE::DrawGrid` (`common/gal/cairo/cairo_gal.cpp:1756`,
  + `drawGridCross`): visible range from all 4 screen corners inverse-rotated
  about the origin; each grid point mapped `O + R(θ)·local` in doubles; DOTS
  stencil trick still works. Optionally rotate `ORIGIN_VIEWITEM` to show θ.
- Snapping: `GAL::GetGridPoint` (`graphics_abstraction_layer.cpp:226`, rotate
  about `m_gridOrigin`, not `m_gridOffset`); `GRID_HELPER::computeNearest` and
  the aux-axis block of `Align` (`common/tool/grid_helper.cpp:450, 464`);
  `PCB_GRID_HELPER::AlignToSegment/AlignToArc` test directions
  (`pcbnew/tools/pcb_grid_helper.cpp:348/403`); `SnapToConstructionLines`
  (grid_helper.cpp:163) and `SNAP_LINE_MANAGER::GetNearestSnapLinePoint`
  (`common/tool/construction_manager.cpp:561`); point-editor per-axis
  quantization (`pcb_point_editor.cpp:2486–2525`); arrow-key cursor moves
  (`COMMON_TOOLS::CursorControl`, `common_tools.cpp:108`).
  Left board-aligned by decision: `GetVectorSnapped45/90` users, move-tool
  45° snap lines / axis lock.
- Tests: unit tests for the rotated snap math (θ = 0 identical to stock; 21°,
  69°, negative, 381°); visual check in OpenGL and Cairo.

### Phase 3 — router in the rotated frame (~3–5 days; the core)
- New helper `pcbnew/router/pns_frame.h/.cpp` (`PNS::FRAME`): θ + pivot (grid
  origin), `ToFrame/ToBoard` for points, vectors, angles and shapes
  (`SHAPE_RECT` → `SHAPE_SIMPLE` before rotating — `SHAPE_RECT::Rotate` is only
  right for 90° steps), the snap-back map, and `IsIdentity()` for θ = 0. One
  instance per iface (two ROUTERs exist; the length-tuning generator keeps
  identity).
- Board → PNS (`pcbnew/router/pns_kicad_iface.cpp`): `syncPad` (pos, offset,
  orientation − θ, hole), `syncTrack`, `syncArc`, `syncVia`, `syncZone`,
  `syncTextItem`, `syncDimension`, `syncGraphicalItem` (+ anchor points),
  `syncBarcode`, edge exclusions in `SyncWorld`; record snap-back entries.
- PNS → board: `createBoardItem`, `modifyBoardItem`, `RemoveItem`, `Commit`
  (store footprint offsets in board space), `PNS_KICAD_IFACE_GENERATOR::RemoveItem`
  (`pcbnew/tools/generator_tool_pns_proxy.cpp`); apply snap-back.
- Rules: `PNS_PCBNEW_RULE_RESOLVER::getBoardItem`, the per-segment loops in
  `QueryConstraint`, `IsNetTieExclusion`; `HideItem` teardrop collide.
- Preview: `ROUTER_PREVIEW_ITEM::ViewDraw/ViewBBox`
  (`pcbnew/router/router_preview_item.cpp`) wrapped in GAL
  `Save/Translate/Rotate/Restore` — covers all display paths.
- Tools (`pcbnew/router/pns_tool_base.cpp`, `router_tool.cpp`): keep board and
  PNS copies of `m_startSnapPoint/m_endSnapPoint`; transform in
  `updateStartItem`, `updateEndItem`, `snapToItem`, `pickSingleItem`,
  `prepareInteractive`, `performRouting` (Move, UndoLastSegment →
  WarpMouseCursor, CurrentEnd/Start), `handleLayerSwitch`,
  `updateSizesAfterRouterEvent` (board point), `SetVisibleViewArea`,
  `RouteSelected`, `InlineBreakTrack`; never transform the `VECTOR2D()`
  "no position" sentinel. Grid snapping happens in board space via Phase 2
  (rotated grid), then converts to PNS.
- Resync the world when θ or the grid origin changes.
- Tests: new `qa/tests/pcbnew/test_pns_rotated_frame.cpp` on the
  `PNS_TEST_FIXTURE` / `MOCK_PNS_KICAD_IFACE` pattern from `test_pns_basics.cpp`:
  frame round-trip + snap-back exactness; route pad→pad at θ = 21°/69° gives
  only θ + k·45° segments; a new track joining an untouched track/via shares the
  exact point; footprint-drag offset correct; all existing PNS tests pass
  (θ = 0 path).

### Phase 4 — remaining router modes (~1–2 days)
- Interactive drag (D/G) and via drag (fan-out must stay attached);
  `InlineDrag` from the edit tool (mixed frames, footprint offset); diff pairs
  (add a few-nm tolerance to `checkDiagonalAlignment` / `BuildGeneric`,
  `pns_diff_pair.cpp`); length tuning documented as board-aligned (θ ignored).
  Consider cherry-picking master c2936a02 (walkaround hull-rounding
  tolerance) if walkaround misbehaves at odd angles.

### Phase 5 — packaging, docs, handoff (~½ day)
- `kicad-build/`: `build.sh` (clone/update fork, configure, build, install),
  `kicad-rotgrid` launcher, `.desktop`, `patches/` (`git format-patch
  10.0.8..rotgrid/10.0`), `README.md` (install on another machine, rebase onto
  a new 10.0.x, how to report router issues with `pns_debug_tool` logs).
  Update `AGENTS.md`. Push fork branch and KiCAD-Plugins `main`.

Rough total: ~1.5–2 weeks of agent work, with a usable build after each phase.

## Verification (end-to-end)

- `ninja -C ~/src/kicad/build pcbnew_kiface qa_pcbnew` then
  `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t 'PNS*'`
  (new + existing) and the Phase 1/2 unit tests.
- Scripted IPC checks on a **scratch copy** of a board in the patched build
  (never Gabriel's open board): set θ = 21°, route via the router-driving
  actions where possible, read tracks back, assert angles ∈ θ + k·45° and
  exact shared endpoints.
- Flatpak round-trip: a board/project saved by the patched build opens in the
  stock flatpak with no errors, the `.kicad_pro` angle key survives a stock
  save, DRC shows no new unconnected items.
- Manual checklist for Gabriel (Phase 2+): grid drawn rotated in OpenGL and
  Cairo; cursor snaps to rotated points; route from a 21° QFP pad gets
  21°/66°/111° with shove + walkaround; undo/redo; drag a via; θ = 0 behaves
  exactly like stock.

## Risks

- Rounding at the board↔frame boundary (mitigated by the snap-back map; tested).
- Breadth of boundaries in the tool layer (`InlineDrag` is the messiest) —
  phased, θ = 0 bypass limits blast radius.
- wx 3.2.8 / OCCT 7.8 (trixie) vs the flatpak's wx 3.3.4 / OCCT 8: UI may
  differ slightly; router code is unaffected.
- Upstream drift: each 10.0.x release needs a rebase (scripted). KiCad 11
  brings `PCB_GRIDITEM` (rotated local grids) and has frame-aware routing as
  an open item (#25573) — the natural later step is porting the router part
  there and offering it upstream.

## Needs from Gabriel

- Run the one `sudo apt install …` line (Phase 0).
- Try the build at phase checkpoints (anything visual: grid look, feel of
  routing).
