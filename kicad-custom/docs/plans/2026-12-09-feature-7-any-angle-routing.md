# Feature 7: any-angle routing with obstacle hugging

Status: **approved with all defaults** (Gabriel, 2026-12-09).

Proposal for Gabriel's approval, 2026-12-09. **No feature code until section 1 is approved.** Inputs: the research
report `research/feature-7-any-angle-routing.md` (upstream has no any-angle router and no MR; free angle works only in
Highlight collisions), roadmap item 7, `kicad-custom/AGENTS.md`. Code refs are `custom/10.0` @ d30d5b7255.

## 1. Architecture proposal

**What you get.** "Any angle", a corner style for Walk around: the track goes straight to the cursor and wraps
obstacles at exactly their clearance, with tangent lines and arcs centred on them (a taut string). Everything else as today.

**Obstacles become pins.** Each PNS obstacle is a convex core grown by a radius; a taut string touches only core
vertices. It yields *groups*, convex vertex lists sharing R = ρ + clearance + w/2 + 3 µm guard. The clearance is
`NODE::GetClearance( obstacle, line, false )` (no epsilon), so all rules apply; same-net items are not obstacles.

| PNS shape (obstacle) | core vertices | ρ |
|---|---|---|
| SHAPE_CIRCLE (round pad, via pad, round hole) | centre | radius |
| SHAPE_SEGMENT (track, oval pad, slot, board-edge line) | both ends | half width |
| SHAPE_RECT, SHAPE_SIMPLE (rect, rotated rect, trapezoid, custom pad, keepout triangle) | convex-hull corners | 0 |
| SHAPE_COMPOUND (roundrect, custom pad) | one group per sub-shape; contained disks dropped | per sub-shape |
| SHAPE_ARC (arc track, board-edge arc) | one group per ARC_HIGH_DEF chord, so a bend's inside stays routable | w/2 + 2.5 µm |

**Solver: a walkaround-style rubber band.** The path is start → pins → end. Each pin has a wrap sense; neighbouring
pins are joined by the outer tangent (same sense) or inner tangent (opposite), with an arc on each pin, so the length
is exact. For each side (every inserted pin wrapped one way, then the other):
1. Build the path and find its first collision, exactly: each segment or arc goes through `NODE::QueryColliding` as a
   PNS::SEGMENT/ARC at clearance − 0.5 µm DRC epsilon. No collision means done.
2. Insert the hit obstacle's pins that lie on this side of the hit edge, ordered along it.
3. Tighten: drop each pin whose obstacle its neighbours' tangent no longer touches, until stable. A self-crossing
   path is a loop (pins wrapped the wrong way), so the side is stuck.
4. Stop at 256 insertions or 100 ms (`m_PNSProcessClusterTimeout`, walkaround's limit): stuck; keep the prefix before
   the collision.

The shorter finished side wins (as `rhWalkBase`); '/' flips. Same contract as walkaround (sides, stuck, time limit)
with exact geometry; cost scales with obstacles touched. Rejected: a tangent visibility graph (O(n²) checked tangents
per move in a BGA; jumps corridors) and a CDT funnel (triangulates every NODE branch; points, not disks).

**Clearance and arcs.** Hug at clearance + 3 µm, detect at clearance − 0.5 µm, so the hugged obstacle is never found
again. The guard exists because the shared line checks (`NODE::CheckColliding( LINE )` in `FixRoute`, 45° code left
alone) see arcs as ARC_HIGH_DEF chords dipping 2.5 µm inward. The output is one SHAPE_LINE_CHAIN of segments and
SHAPE_ARCs, and arcs already work end to end: `NODE::Add( LINE )` makes ARC items, commit makes PCB_ARC via
`FRAME::ArcToBoard`, DRC is exact, Gerber/ODB++ export arcs, the tuner measures them. A PCB_ARC is three integer
points, so an arc is made only when its sagitta is ≥ 1 µm, else one corner where the tangents meet (outside the disk,
≤ ~1 µm bulge). Shared rounded tangent points make joints exact.

**Where it plugs into PNS.**
- New files, in both source lists of `pcbnew/router/CMakeLists.txt`: `pns_any_angle_geom.{h,cpp}` (tangents,
  tighten, build; pure maths), `pns_any_angle_pins.{h,cpp}` (shape/item → groups), `pns_any_angle_walkaround.{h,cpp}`
  (`ANY_ANGLE_WALKAROUND : ALGO_BASE`).
- `LINE_PLACER`, 3 guarded hooks: `routeStep()` dispatches to `routeStepAnyAngle()` when `AnyAngleActive()`;
  `buildInitialLine()` draws the straight line (today's free-angle branch); `FlipPosture()` flips the side. No state
  between Moves (empty tail, head = solver path from the last fixed point); it skips reduceTail, pullback, mergeHead,
  tail/head optimisation and OPTIMIZER (all DIRECTION_45). Start, FixRoute, Backspace, vias, layers, commit: shared.
- Setting: `ROUTING_SETTINGS::m_anyAngle` (JSON `any_angle`, default false); `AnyAngleActive()` is true only in
  RM_Walkaround. Not a `CORNER_MODE` value: NODE and OPTIMIZER branch on it, so a new value would hit 45° code.
- UI (`router_tool.cpp`): "Any angle" check item in Track Corner Mode, Ctrl+Shift+Alt+W (unused today). Choosing it
  switches to Walk around; a 45/90 style or Ctrl+/ clears it. Status bar "Any angle". Dialog and cycle unchanged.
- No file-format change: results are ordinary PCB_TRACK/PCB_ARC, so boards open in stock 10.0.

**v1 scope.** Supported: single tracks in Walk around; vias, layer switch, Backspace, finish route, Route Selected
(same LINE_PLACER); '/' picks the side; rule clearances; rotated grid. Unchanged and not any-angle: Shove and
Highlight (flag inactive, free angle as today), diff pairs, drag (D/G), length tuning (meanders already work on
any-angle tracks). Known effect: dragging or shoving an any-angle track re-45s the touched part (upstream #22361).

**Proof that 45°/90° are untouched.** (a) Before any feature code, on unmodified `custom/10.0`, suite `PnsGolden45`
writes out every committed segment/arc/via in board nm for 120 runs: 5 scripted routes on 2 boards × 4 corner styles ×
{Walk, Shove, Highlight} × frame {0°, 21°}. Goldens are checked in; a double run proves determinism. (b) Every later
task re-runs it unchanged (never re-recorded on this branch), with all PNS/Pns suites and full qa_pcbnew (1146-case
baseline). (c) The same runs with `any_angle = true` in Shove/Highlight must match: the flag is inert. (d) No diff in
pns_walkaround/shove/optimizer/node/dragger/diff_pair*/meander*/frame or kimath; LINE_PLACER only gets the 3 hooks.

**Rotated grid (PNS::FRAME).** The router already works in the frame; shortest paths don't depend on rotation, so the
solver ignores it and the board route matches 0° vs 21° within a few nm (tested). Rotated rects arrive as SHAPE_SIMPLE
(covered). Frame point memory keeps joints exact and the sagitta rule keeps `ArcToBoard`'s three-point rebuild
accurate, so `pns_frame.*` is untouched (fallback if the 21° test fails: a centre-keeping `ArcToBoard`, separately).

**Performance budget.** Per mouse move (RelWithDebInfo, gabe-deb-desk): median ≤ 5 ms, max ≤ 150 ms over a 4×4 via
field (tested). Each Route stops at 100 ms with a valid partial head; one iteration = a tighten + an R-tree query/piece.

**Risks.** (1) Greedy side choice can surprise, as walkaround's does; '/' flips, mouse-trail homotopy could be a
phase 2. (2) Dense areas and big keepouts (many triangles) hit the time limit; perf test. (3) Arc rounding: guard,
sagitta rule, DRC tests at 0°/21°. (4) Master rewrote `pns_line_placer.cpp`/`router_tool.cpp`: hooks ~40 lines,
logic in new files. (5) Goldens move when the base is rebased: re-record on `custom/10.0` only.

## 2. Questions for Gabriel

1. **True arcs at the corners?** Proposed: yes, a PCB_ARC around each obstacle, and a plain corner when the arc's
   sagitta is under 1 µm. Reason: arcs are what "wrapping clearance arcs" means and they already work end to end; a
   polyline would need its own rule for the number of segments.
2. **How is it switched on?** Proposed: "Any angle" in Track Corner Mode plus Ctrl+Shift+Alt+W. It also switches to
   Walk around, does nothing in Shove and Highlight, and is not in the Ctrl+/ cycle. Reason: CORNER_MODE and the
   existing cycle stay exactly as they are.
3. **Who chooses which side of an obstacle to pass?** Proposed: the router picks the shorter side on every mouse move,
   as walkaround does, and '/' flips it. Reason: following the side the mouse went round is a second solver mode,
   about 600 more lines of code.
4. **How close does it hug?** Proposed: the rule clearance plus a fixed 3 µm guard, with no user margin. Reason:
   netclass and custom rules can already add more clearance; a margin would mean another setting and dialog field.
5. **Single tracks only in v1?** Proposed: yes. Diff pairs, drag (D/G), shove and tuning stay 45°, and dragging or
   shoving an any-angle track turns the touched part back into 45°. Reason: any-angle diff pairs and drag each need
   their own solver, so they fit better as later features.

---

## 3. Any-Angle Routing Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A new "Any angle" corner style for Walk around, where the route is a taut string that wraps obstacles at
their clearance with tangent lines and arcs, while every 45°/90° route stays byte-identical.

**Architecture:** Section 1. A pure-geometry core (tangents, tighten, build), an obstacle → pin-groups layer, and a
walkaround-style solver class, wired into `LINE_PLACER` by three guarded hooks and a `ROUTING_SETTINGS` flag. Phase 0
records 45° golden routes before any production change.

**Tech Stack:** C++20, KiCad PNS router (`pcbnew/router`), kimath shapes, Boost.Test (qa_pcbnew), CMake/ninja.

**Spec:** `kicad-custom/docs/roadmap.md` item 7 + section 1 above, with Gabriel's answers to section 2 applied.

## Global Constraints

- Work in the worktree `~/Documents/Project/KiCAD-Mods/worktrees/any-angle` on branch `feature/any-angle-routing`,
  created from `custom/10.0`. Its build directory is `build/`. Run every command from the worktree root.
- Build: `/home/gabe/Documents/Project/KiCAD-Mods/worktrees/nice-build.sh kicad-custom/scripts/build.sh --no-install --target qa_pcbnew`
  (for UI: `--target pcbnew_kiface`). Never install. Never touch `~/opt/kicad-rotgrid` or `~/opt/kicad-custom`.
- Test: `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t <Suite>`. A pass prints `*** No errors detected`.
- Guard, run after every task: `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t 'PNS*:Pns*'` must
  print `*** No errors detected`. This includes PnsGolden45.
- Default `any_angle = false`. With it false, every PnsGolden45 run must match the goldens recorded in Task 2 byte for
  byte. The goldens are recorded once, in Task 2, and never again on this branch.
- Never modify `pns_walkaround.*`, `pns_shove.*`, `pns_optimizer.*`, `pns_node.*`, `pns_dragger.*`, `pns_diff_pair*`,
  `pns_meander*`, `pns_frame.*` or `libs/kimath`. Never add a `DIRECTION_45::CORNER_MODE` value.
- `HUG_GUARD = 3000` nm; `MIN_ARC_SAGITTA = 1000` nm; at most 256 pin insertions per side; each Route call is limited
  to `ADVANCED_CFG::GetCfg().m_PNSProcessClusterTimeout` ms (100 ms).
- No board or file-format change. The setting key is `any_angle` in kicad-custom's own `pcbnew.json`.
- Commit messages are titled `any-angle <phase>.<task>: …`. Push to the fork at the end of each phase, and get a
  review (superpowers:requesting-code-review) before starting the next phase.

## Review Focus

1. Shoving or dragging an existing any-angle track (with arcs) in 45° mode must not crash, and the result must be
   DRC-clean, though the touched part may turn 45° → Task 8 `ShoveIntoAnyAngleTrackStaysClean`.
2. Backspace after fixing an any-angle segment must resume from the previous fixed point and give the same final
   route → Task 8 `UnfixResumesFromPreviousPoint`.
3. A track wider than every gap must never be committed with a violation; it is stuck or takes a detour instead →
   Task 8 `TooWideForTheGapNeverViolates`.
4. A dense area that hits the time limit must leave a valid, collision-free partial head within the budget → Task 6
   `TimeLimitGivesValidPrefix`, Task 11 `ViaFieldMoveTime`.
5. With a rotated grid (21°), the committed arcs must be DRC-clean and match the 0° route → Task 9.

### File map

| File | Responsibility |
|---|---|
| `pcbnew/router/pns_any_angle_geom.{h,cpp}` (new) | PIN/GROUP, tangents, Tighten, Length, Realise; pure maths |
| `pcbnew/router/pns_any_angle_pins.{h,cpp}` (new) | SHAPE/ITEM → GROUPs with hug radius |
| `pcbnew/router/pns_any_angle_walkaround.{h,cpp}` (new) | `ANY_ANGLE_WALKAROUND`: insertion loop, sides, limits |
| `pcbnew/router/pns_line_placer.{h,cpp}` | three guarded hooks, `routeStepAnyAngle`, side state |
| `pcbnew/router/pns_routing_settings.{h,cpp}` | `m_anyAngle`, `AnyAngleActive()`, JSON `any_angle` |
| `pcbnew/router/router_tool.cpp` | action, submenu check item, status text |
| `qa/tests/pcbnew/router/pns_route_script.{h,cpp}` (new) | headless scripted routing, commit recording, DRC helper |
| `qa/tests/pcbnew/router/test_pns_golden45.cpp` (new) | 45° goldens, inertness of the flag |
| `qa/tests/pcbnew/router/test_pns_any_angle_{geom,pins,walk,routing}.cpp` (new) | unit, solver, router, frame, perf tests |
| `qa/data/pcbnew/any_angle/hug_obstacles.kicad_{pcb,pro,dru}`, `golden45.txt` (new) | test board, goldens |

---

## Phase 0: 45° golden baseline (test code only; can merge on its own)

### Task 1: Worktree, test board and scripted-routing harness

**Files:**
- Create: `qa/data/pcbnew/any_angle/hug_obstacles.kicad_pcb`, `hug_obstacles.kicad_pro`, `hug_obstacles.kicad_dru`
- Create: `qa/tests/pcbnew/router/pns_route_script.h`, `qa/tests/pcbnew/router/pns_route_script.cpp`
- Create: `qa/tests/pcbnew/router/test_pns_golden45.cpp` (the smoke tests only in this task)
- Modify: `qa/tests/pcbnew/CMakeLists.txt:219` (add the two `.cpp` files after `router/test_pns_walkaround_arcs.cpp`)
- Create: `kicad-custom/docs/plans/2026-12-09-any-angle-routing.md` (this approved document)

**Board.** Outline (90,80)–(150,120) mm. The default netclass has clearance 0.2, track 0.2 and via 0.6/0.3. Nets
are SIG, SIG2, OBS and OBS2. `.kicad_dru` holds
`(rule obs2_wide (condition "A.NetName == 'OBS2' || B.NetName == 'OBS2'") (constraint clearance (min 0.5mm)))`.
Pads are single-pad footprints with the pad's name as reference; all are SMD circles on F.Cu unless noted. Units are mm.

| Area | Contents |
|---|---|
| A round pad | TP1 (100,90), TP2 (110,90) SIG Ø0.6; P1 (105,90.1) OBS Ø1.0; TP15 (102,88.3), TP16 (108,88.3) SIG2 Ø0.6 |
| B pad row | 4 roundrect 0.6×1.5 ratio 0.25 OBS at y=100, x = 103.095 / 104.365 / 105.635 / 106.905; TP3 (100,101.5), TP4 (110,98.5) SIG |
| C via field | 16 OBS vias Ø0.6/0.3 at x∈{120..123}, y∈{90..93} pitch 1; TP5 (117,89), TP6 (126,94.5) SIG |
| D overlap | P2 (120,100), P3 (121.3,100) OBS Ø1.0; TP7 (120.65,97), TP8 (120.65,103) SIG |
| E rule | P4 (135,90.1) OBS2 Ø1.0; TP9 (130,90), TP10 (140,90) SIG |
| F arc, keepout | OBS arc track w 0.25 start (133,100) mid (135,98) end (137,100); TP11 (130,99), TP12 (140,99) SIG; keepout rule area (no tracks) triangle (143,111) (147,111) (145,114); TP17 (141,112.5), TP18 (149,112.5) SIG |
| G via hop | J1 (100,110), J2 (115,112) SIG THT Ø1.6/0.8; P5 (110,111.5) OBS Ø1.0 on B.Cu |
| H straight | TP13 (125,110), TP14 (134.563,107.076) SIG (10 mm at 17°) |

**Interfaces:**
- Produces (`pns_route_script.h`, namespace `KI_TEST`):
```cpp
struct ROUTE_STEP
{
    enum KIND { MOVE, FIX, FINISH, VIA, FLIP, UNFIX } kind;
    VECTOR2I     pos;                 // board nm: MOVE, FIX
    PCB_LAYER_ID layer = UNDEFINED_LAYER;   // VIA: target layer
};
struct ROUTE_SCRIPT
{
    std::string             name;     // "R2"
    wxString                board;    // "any_angle/hug_obstacles"
    wxString                startRef, endRef;
    std::vector<ROUTE_STEP> steps;
};
struct ROUTE_OPTIONS
{
    PNS::PNS_MODE             mode = PNS::RM_Walkaround;
    DIRECTION_45::CORNER_MODE corner = DIRECTION_45::CORNER_MODE::MITERED_45;
    double                    frameDeg = 0.0;   // pivot (3.3 mm, 7.7 mm), as test_pns_rotated_routing.cpp
    int                       trackWidth = 200000;
};
struct ROUTE_RESULT
{
    bool                                     fixed = false;  // last FIX/FINISH returned true
    std::vector<std::string>                 log;            // golden lines, sorted
    std::vector<std::unique_ptr<BOARD_ITEM>> added;          // PCB_TRACK/PCB_ARC/PCB_VIA, board coords
    std::vector<BOARD_ITEM*>                 removed;        // parents the commit removed
    std::vector<SHAPE_LINE_CHAIN>            planned;        // Placer()->Traces() after the last MOVE, board coords
    std::vector<double>                      moveMs;         // wall time of each MOVE
};
ROUTE_RESULT RunRouteScript( BOARD& aBoard, const ROUTE_SCRIPT& aScript, const ROUTE_OPTIONS& aOpts );
void         ApplyToBoard( BOARD& aBoard, ROUTE_RESULT& aResult );
std::vector<std::shared_ptr<DRC_ITEM>> CopperDrc( BOARD& aBoard );  // only CLEARANCE, HOLE_CLEARANCE,
                                     // EDGE_CLEARANCE, SHORTING_ITEMS, TRACKS_CROSSING violations
```
- Golden line format, in board nm and sorted: `ADD SEG x1 y1 x2 y2 w=<w> L=<layer>`,
  `ADD ARC x1 y1 xm ym x2 y2 w=<w> L=<layer>`, `ADD VIA x y d=<d> drill=<d> L=<a>-<b>`, and the same with `DEL`
  (`RemoveItem`) and `UPD` (`UpdateItem`).
- Behaviour: a `RECORDING_IFACE : PNS_KICAD_IFACE_BASE` overrides `AddItem`, `RemoveItem` and `UpdateItem` and
  builds the board items the way `PNS_KICAD_IFACE::createBoardItem` does (`RoutingFrame().ToBoard` / `ArcToBoard`). Router
  setup copies `routeAndCheck` in `test_pns_rotated_routing.cpp`, and the iface must outlive the router. `VIA`
  mirrors `ROUTER_TOOL` (`pcbnew/router/router_tool.cpp:1357-1365`): set via 0.6/0.3 THROUGH, `AddLayerPair`,
  `UpdateSizes`, `ToggleViaPlacement`. `FINISH` is `FixRoute( endPad, endItem, true, false )`. The run ends with
  `CommitRouting()` if routing is still in progress, then `StopRouting()`.

- [ ] **Step 1: Create the worktree and copy this plan in**
```bash
git -C ~/Documents/Project/KiCAD-Mods/worktrees/custom worktree add ../any-angle -b feature/any-angle-routing custom/10.0
```
- [ ] **Step 2: Write the board files and validate them** with
  `~/opt/kicad-custom/bin/kicad-cli pcb drc -o build/aa_drc.rpt qa/data/pcbnew/any_angle/hug_obstacles.kicad_pcb`.
  Expected: `Found 0 violations` and only unconnected items, all on SIG or SIG2.
- [ ] **Step 3: Write the failing smoke tests** in `test_pns_golden45.cpp`, suite `PnsGolden45`:
```cpp
BOOST_AUTO_TEST_CASE( HarnessRecordsACommittedRoute )   // R1 on rotated_grid/rotated_pads, walk, 45°, 0°
{
    ROUTE_RESULT r = RunRouteScript( *board, R1, {} );
    BOOST_CHECK( r.fixed );
    BOOST_REQUIRE( !r.log.empty() );
    for( const std::string& l : r.log ) BOOST_CHECK( l.rfind( "ADD ", 0 ) == 0 || l.rfind( "DEL ", 0 ) == 0 );
    BOOST_CHECK( anySegmentStartsAt( r, padOf( "U1" )->GetPosition() ) );
}
BOOST_AUTO_TEST_CASE( HarnessIsDeterministic )           // R2 twice → identical log
```
  `padOf( ref )` and the board loading are as in `test_pns_rotated_routing.cpp`. `anySegmentStartsAt( r, p )` is a
  file-local helper: true if some `ADD SEG` line starts at p. R1 and R2 are the scripts defined in Task 2.
- [ ] **Step 4: Build.** Expected: the build fails with `pns_route_script.h: No such file` until Step 5.
- [ ] **Step 5: Implement `pns_route_script.{h,cpp}`** as specified in the Interfaces block.
- [ ] **Step 6: Run** `-t PnsGolden45`. Expected: `*** No errors detected`.
- [ ] **Step 7: Commit** `any-angle 0.1: test board and scripted-routing harness` (board, harness, test, CMake, plan copy).

### Task 2: Record the 45° goldens on unmodified code

**Files:** Modify `qa/tests/pcbnew/router/test_pns_golden45.cpp`; Create `qa/data/pcbnew/any_angle/golden45.txt`;
Modify `kicad-custom/scripts/build.sh:198` (test filter → `'PNS*:Pns*'`).

**Interfaces:** Consumes `RunRouteScript`. Produces
`std::map<std::string, std::vector<std::string>> RunGoldenMatrix()`, keyed by run id
`<route>/<CORNER>/<WALK|SHOVE|MARK>/<0|21>`, for example `R3/ROUNDED_90/SHOVE/21`. It loads each board once. It also
produces the file-local helpers `GoldenPath()` (`KI_TEST::GetPcbnewTestDataDir() + "any_angle/golden45.txt"`),
`ReadGoldens`, `WriteGoldens` and `DiffLines` (want/got lines prefixed `-`/`+`).

Routes (pad references from Task 1):
- R1: rotated_pads U1 → U2, MOVE U2, FINISH.
- R2: TP1 → TP2, MOVE (110,90), FINISH.
- R3: TP3 → TP4, MOVE (110,98.5), FINISH.
- R4: TP5 → TP6, MOVE (121.5,91.5), MOVE (126,94.5), FINISH.
- R5: J1 → J2, MOVE (106,110.5), VIA B_Cu, FIX (106,110.5), MOVE (115,112), FINISH.

- [ ] **Step 1: Write the tests**:
```cpp
BOOST_AUTO_TEST_CASE( MatchesGoldens )
{
    auto got = RunGoldenMatrix();
    if( wxGetEnv( wxS( "KICAD_PNS_GOLDEN_RECORD" ), nullptr ) ) { WriteGoldens( GoldenPath(), got ); return; }
    auto want = ReadGoldens( GoldenPath() );
    BOOST_REQUIRE_EQUAL( want.size(), 120u );
    for( const auto& [id, lines] : got )
        BOOST_CHECK_MESSAGE( lines == want[id], id << " differs:\n" << DiffLines( want[id], lines ) );
}
BOOST_AUTO_TEST_CASE( MatrixIsDeterministic ) { BOOST_CHECK( RunGoldenMatrix() == RunGoldenMatrix() ); }
```
  The golden file has a header line `# recorded on custom/10.0 @ <sha>`. Then each run is a line `== <id> fixed=<0|1>`
  followed by its lines.
- [ ] **Step 2: Run** `-t PnsGolden45/MatchesGoldens`. Expected: FAIL `critical check want.size() == 120u has failed [0 != 120]`.
- [ ] **Step 3: Confirm no production code has changed.** `git diff --stat custom/10.0 -- pcbnew common libs include`
  must print nothing.
- [ ] **Step 4: Record** with `KICAD_PNS_GOLDEN_RECORD=1 KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t PnsGolden45/MatchesGoldens`,
  then run `-t PnsGolden45` three times. Expected: `*** No errors detected` each time. Skim the file: the R5 runs
  contain `ADD VIA`, and some MARK runs have `fixed=0`.
- [ ] **Step 5: Update the build.sh filter.** Run the Guard and check against
  `~/Documents/Project/KiCAD-Mods/worktrees/baseline-qa_pcbnew.log`: the full `qa_pcbnew` still passes all 1146
  cases plus the new ones.
- [ ] **Step 6: Commit** `any-angle 0.2: 45° golden routes, recorded on unmodified custom/10.0`. Push. **Phase 0
  review gate.**

## Phase 1: geometry core (pure maths)

### Task 3: Tangents and group clearance

**Files:** Create `pcbnew/router/pns_any_angle_geom.h`, `pcbnew/router/pns_any_angle_geom.cpp`; Modify
`pcbnew/router/CMakeLists.txt` (add `pns_any_angle_geom.cpp` to `PCBNEW_PNS_SRCS` and `PCBNEW_PNS_QA_SRCS`); Create
`qa/tests/pcbnew/router/test_pns_any_angle_geom.cpp`; Modify `qa/tests/pcbnew/CMakeLists.txt`.

**Interfaces:** Produces (`namespace PNS::ANY_ANGLE`, doubles in nm):
```cpp
struct PIN   { VECTOR2D c; double r = 0; int dir = 0; int group = -1; }; // dir +1: polar angle about c
                                     // (atan2 on stored x/y) increases going round; -1 decreases; 0 = end point
struct GROUP { std::vector<VECTOR2D> hull; double r = 0; const ITEM* item = nullptr; }; // convex core, grown by r
struct TANGENT { VECTOR2D a, b; };   // leaves aFrom at a, touches aTo at b
std::optional<TANGENT> Tangent( const PIN& aFrom, const PIN& aTo );  // outer if dirs equal, inner if opposite;
                                     // nullopt: point inside disk, nested disks, overlapping disks (inner)
double Clearance( const VECTOR2D& aA, const VECTOR2D& aB, const GROUP& aGroup ); // segment → grown hull, <0 = cuts
```

- [ ] **Step 1: Write the failing tests** (suite `PnsAnyAngleGeom`, mm = 1e6):
  - `PointToCircleTangent`: from (0,0) to disk (10,0) mm, r 6 mm, dir +1. Expect b = (6.4, −4.8) mm ± 1 nm and
    |b − a| = 8 mm ± 1 nm. With dir −1, b = (6.4, +4.8) mm.
  - `OuterTangentEqualRadii`: disks (0,0) and (10,0) mm, r 2 mm, both dir +1. Expect a = (0,−2), b = (10,−2) mm ± 1 nm.
  - `InnerTangentLength`: the same disks with dirs +1 and −1. Expect |b − a| = √(100 − 16) mm = 9.165151 mm ± 2 nm,
    and the segment crosses y = 0 at x = 5 mm ± 1 nm.
  - `NoInnerTangentWhenOverlapping`: second disk at (3,0) mm → nullopt. `NoOuterTangentWhenNested`: r 5 at (0,0),
    r 2 at (1,0) → nullopt. `NoTangentFromInsideDisk`: point (1,0), disk (0,0) r 2 → nullopt.
  - `GroupClearance`: segment (−5,3)→(5,3) mm against the group {(−1,0),(1,0)}, r 2 → 1 mm ± 1 nm. Against
    {(−1,0),(1,0)} with r 4 → −1 mm.
- [ ] **Step 2: Run** `-t PnsAnyAngleGeom`. Expected: the build fails (header missing).
- [ ] **Step 3: Implement** with the closed forms in doubles. Pick the tangent by
  `sign( cross( a − cFrom, b − a ) ) == aFrom.dir` at the departure point, and likewise at arrival (any sign for
  r == 0).
- [ ] **Step 4: Run** `-t PnsAnyAngleGeom`, then the Guard. Expected: `*** No errors detected` for both.
- [ ] **Step 5: Commit** `any-angle 1.3: circle tangents and group clearance`.

### Task 4: Tighten, length and integer realisation

**Files:** Modify `pcbnew/router/pns_any_angle_geom.{h,cpp}`, `qa/tests/pcbnew/router/test_pns_any_angle_geom.cpp`.

**Interfaces:** Produces:
```cpp
struct TAUT { std::vector<PIN> pins; bool loop = false; };  // loop: the realised path crosses itself
TAUT   Tighten( std::vector<PIN> aPins, const std::vector<GROUP>& aGroups ); // front/back = end points
double WrapAngle( const std::vector<PIN>& aPins, size_t aIndex );           // radians in the pin's sense, [0, 2π)
double Length( const std::vector<PIN>& aPins );                              // tangents + arcs, exact
constexpr int MIN_ARC_SAGITTA = 1000;                                        // nm
SHAPE_LINE_CHAIN Realise( const std::vector<PIN>& aPins );                   // segments + SHAPE_ARCs, integer nm
```
Tighten, which the tests below don't fully determine:
```
repeat:
  for i in 1 .. n-2:
    t = Tangent( pins[i-1], pins[i+1] )
    if t and Clearance( t.a, t.b, groups[pins[i].group] ) >= 0: erase pins[i]; restart
until no erase
loop = Realise( pins ).SelfIntersectingWithArcs().has_value()
```
Realise rounds each tangent point once. A pin whose arc sagitta is under `MIN_ARC_SAGITTA` becomes a single vertex at
the intersection of its two tangent lines. Otherwise it becomes `SHAPE_ARC( start, mid, end, 0 )`, with mid on the
bisector at radius r, and the next segment starts at the arc's realised end.

- [ ] **Step 1: Write the failing tests** (mm; s (−10,0), t (10,0) and pin dir +1 unless stated):
  - `OneDiskLength`: disk (0,0) r 3 mm.
    `Length` = 2√(a²−R²) + R(π − 2·acos(R/a)) = 20.906939 mm ± 2 nm. The realised chain length is the same ± 10 nm,
    with exactly 1 arc of radius 3 mm ± 2 nm.
  - `ReleasesPinTheStringClears`: disk (0,5) r 1 mm → `Tighten` keeps 2 pins and `Realise` gives 1 segment.
  - `TouchingDiskGivesNoArc`: disk (0,3) r 3 mm → 1 segment.
  - `SmallSweepBecomesCorner`: disk (0, 3 mm − 0.5 µm) r 3 mm → 0 arcs, 2 segments, and the corner is ≥ 3 mm from
    the centre. `LargeIntrusionGivesArc`: disk (0,2) r 3 → 1 arc.
  - `JointsAreExactAndSmooth`: an S-curve from s (−15,0) to t (15,0) round disks (−5,1) dir +1 and (5,−1) dir −1,
    both r 2. Both pins are kept; each segment end
    equals the next arc's `GetP0()` exactly, and the heading changes by less than 0.01° at every joint.
  - `UTurnAroundWallEndIsKept`: pins s (−10,−1), wall-end pin (0,0) r 0.5 mm, t (−10,1); group hull
    {(−20,0),(0,0)}, r 0.5. The pin is kept (the s–t line cuts the wall), with `WrapAngle` = 174.28° ± 0.01° and
    `loop == false`.
  - `LoopIsReported`: the same setup with the pin's dir −1. Arrival and departure tangents cross, so `loop == true`.
- [ ] **Step 2: Run** `-t PnsAnyAngleGeom`. Expected: the build fails (`Tighten` undeclared).
- [ ] **Step 3: Implement** as specified above.
- [ ] **Step 4: Run** `-t PnsAnyAngleGeom` and the Guard. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit** `any-angle 1.4: taut-string tighten and realisation`. Push. **Phase 1 review gate.**

## Phase 2: obstacles to pins

### Task 5: Groups from shapes and items

**Files:** Create `pcbnew/router/pns_any_angle_pins.{h,cpp}` (+ both CMake source lists); Create
`qa/tests/pcbnew/router/test_pns_any_angle_pins.cpp` (+ qa CMake).

**Interfaces:** Consumes `GROUP`. Produces:
```cpp
namespace PNS::ANY_ANGLE {
constexpr int HUG_GUARD = 3000;   // nm
std::vector<GROUP> GroupsForShape( const SHAPE* aShape, double aInflate );           // table in section 1
std::vector<GROUP> GroupsForItem( const ITEM* aObstacle, const LINE& aLine, NODE& aNode );
//   aInflate = aNode.GetClearance( aObstacle, &aLine, false ) + aLine.Width() / 2 + HUG_GUARD;
//   shape = aObstacle->Shape( aLine.Layer() ); group.item = aObstacle
}
```

- [ ] **Step 1: Write the failing tests** (suite `PnsAnyAnglePins`, inflate 303000 unless stated):
  - `CirclePad`: `SHAPE_CIRCLE( (0,0), 500000 )` → 1 group, hull {(0,0)}, r 803000.
  - `Segment`: `SHAPE_SEGMENT( (0,0), (1e6,0), 250000 )` → hull = both ends, r = 125000 + 303000.
  - `RectAndRotatedRect`: `SHAPE_RECT( (0,0), 2e6, 1e6 )` → 4 corners, r 303000. The same rectangle as a
    `SHAPE_SIMPLE` rotated 21° about (0,0) → the 4 rotated corners (± 1 nm), r 303000.
  - `RoundRectPadUsesCornerCircles`: a real `PAD` ROUNDRECT 1.5×0.6 mm with ratio 0.25, from
    `GetEffectiveShape( F_Cu )`. Every hull vertex is one of the 4 corner-circle centres, and no group has r == 303000.
  - `ArcTrackLeavesTheBayFree`: `SHAPE_ARC` centre (0,0), r 2 mm, 180° sweep, width 250000 → one group per chord of
    `ConvertToPolyline( ARC_HIGH_DEF )`, with r = 125000 + 2500 + 303000. `Clearance( (0,0), (0,0), g )` is > 0 for
    every group g.
  - `ConcavePolygonUsesHull`: an L-shaped `SHAPE_SIMPLE` with 6 vertices → 1 group with 5 hull vertices.
- [ ] **Step 2: Run** `-t PnsAnyAnglePins`. Expected: the build fails.
- [ ] **Step 3: Implement.** Hull with `BuildConvexHull` from `geometry/convex_hull.h`. Drop a disk contained in
  another disk of the same item.
- [ ] **Step 4: Run** `-t PnsAnyAnglePins` and the Guard. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit** `any-angle 2.5: obstacle shapes to pin groups`. Push. **Phase 2 review gate.**

## Phase 3: solver

### Task 6: ANY_ANGLE_WALKAROUND

**Files:** Create `pcbnew/router/pns_any_angle_walkaround.{h,cpp}` (+ both CMake lists); Create
`qa/tests/pcbnew/router/test_pns_any_angle_walk.cpp` (+ qa CMake).

**Interfaces:** Consumes `Tangent`, `Tighten`, `Realise`, `Length`, `GroupsForItem`. Produces:
```cpp
namespace PNS {
class ANY_ANGLE_WALKAROUND : public ALGO_BASE
{
public:
    enum class SIDE { NEG = -1, POS = +1 };   // the dir given to every inserted pin
    enum class STATUS { DONE, STUCK };
    struct RESULT { STATUS status = STATUS::STUCK; SIDE side = SIDE::POS; LINE line; };

    ANY_ANGLE_WALKAROUND( NODE* aWorld, ROUTER* aRouter );
    void   SetIterationLimit( int aInsertions );          // default 256
    void   SetTimeLimit( int aMilliseconds );             // default m_PNSProcessClusterTimeout; whole Route()
    void   SetPreferredSide( std::optional<SIDE> aSide ); // nullopt: shorter DONE side, ties → POS
    RESULT Route( const LINE& aInitialPath );             // 2-point line, net/width/layer set, optional via
    RESULT RouteSide( const LINE& aInitialPath, SIDE aSide );
};
}
```
RouteSide:
```
pins = [start, end]; groups = []
loop until DONE or limit/timeout (→ STUCK):
  chain = Realise( pins )
  hit = first piece k of chain (in order) whose PNS::SEGMENT / PNS::ARC (line's net, width, layer)
        has NODE::QueryColliding obstacles; among them, the one nearest the piece's start
  none → DONE( chain + via )
  the hit piece is adjacent to a pin of the same item → STUCK (numeric failure)
  gs = GroupsForItem( hit, line, node ), appended to groups; new pins = their hull vertices on aSide of piece k's chord,
       or within r of it, ordered by projection on the chord, dir = aSide
  insert them between the pins bounding piece k; pins = Tighten( pins, groups ); loop → STUCK
STUCK result line = chain up to the start of the first colliding piece (never colliding)
```
If the line ends with a via and the via collides (`CheckColliding( &via )`), the result is STUCK. The placer then
retries without the via (Task 8). `Route` runs both sides, or only the preferred side when that side finishes. When
neither finishes, it returns the stuck prefix whose end lies closest to the target.

Fixture `AA_NODE_FIXTURE` loads `any_angle/hug_obstacles` and syncs it like the rotated-routing test.
`makeLine( fromRef, to )` gives a LINE from that pad's PNS item, on that item's net, 0.2 mm wide, on F.Cu.

- [ ] **Step 1: Write the failing tests** (suite `PnsAnyAngleWalk`):
  - `HugsRoundPadExactly` (area A). Expect DONE, `world->CheckColliding( &res.line )` empty, exactly 1 arc, and
    `Length` = √(|s−c|²−R²) + √(|t−c|²−R²) + R·(π − 2·atan(0.1/5) − acos(R/|s−c|) − acos(R/|t−c|)) ± 10 nm, with
    R = 0.803 mm, c = (105,90.1); that is 10.099099 mm, with a 16.19° arc whose sagitta is 8.0 µm.
  - `SidesDifferAndRouteTakesTheShorter`: `RouteSide` NEG and POS are both DONE, with lengths differing by > 1 µm.
    `Route` returns the shorter one.
  - `GoesAroundOverlappingClearances` (D): no piece of the result intersects the segment P2–P3.
  - `EndInsideForeignClearanceIsStuck`: target = P1 centre → STUCK; the line doesn't collide and ends ≠ target.
  - `TimeLimitGivesValidPrefix` (C, `SetTimeLimit( 0 )`): STUCK; the line starts at TP5 and doesn't collide.
  - `IterationLimitRespected` (C, `SetIterationLimit( 1 )`): STUCK.
- [ ] **Step 2: Run** `-t PnsAnyAngleWalk`. Expected: the build fails.
- [ ] **Step 3: Implement** as specified above. Use `TIME_LIMIT` (`pcbnew/router/time_limit.h`) for the limit.
- [ ] **Step 4: Run** `-t PnsAnyAngleWalk` and the Guard. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit** `any-angle 3.6: walkaround-style taut-string solver`. Push. **Phase 3 review gate.**

## Phase 4: router integration

### Task 7: The `any_angle` setting

**Files:** Modify `pcbnew/router/pns_routing_settings.h:125` (accessors), `:170` (member);
`pcbnew/router/pns_routing_settings.cpp:49` (initialise to false), `:91` (param). Create
`qa/tests/pcbnew/router/test_pns_any_angle_routing.cpp` (+ qa CMake).

**Interfaces:** Produces `bool GetAnyAngle() const; void SetAnyAngle( bool aEnable );`
`bool AnyAngleActive() const { return m_anyAngle && m_routingMode == RM_Walkaround; }`, and
`PARAM<bool>( "any_angle", &m_anyAngle, false )`.

- [ ] **Step 1: Write the failing tests** (suite `PnsAnyAngleSettings`):
  - `DefaultsOff`: a fresh `ROUTING_SETTINGS( nullptr, "" )` → `!GetAnyAngle()` and `!AnyAngleActive()`.
  - `JsonRoundTrip`: `SetAnyAngle( true ); Store();` → `*Get<bool>( "any_angle" ) == true`. Then
    `Set<bool>( "any_angle", false ); Load();` → `!GetAnyAngle()`.
  - `ActiveOnlyInWalkaround`: the truth table over {false, true} × {RM_MarkObstacles, RM_Shove, RM_Walkaround}. Only
    (true, RM_Walkaround) is active.
- [ ] **Step 2: Run** `-t PnsAnyAngleSettings`. Expected: the build fails (`GetAnyAngle` missing).
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `-t PnsAnyAngleSettings` and the Guard. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit** `any-angle 4.7: any_angle routing setting`.

### Task 8: LINE_PLACER hooks and router-level tests

**Files:**
- Modify: `pcbnew/router/pns_line_placer.h` (members and methods below)
- Modify: `pcbnew/router/pns_line_placer.cpp`. Touch only these places:
  - `routeStep` (:1115): the first statement becomes the dispatch;
  - `buildInitialLine` (:2065): the condition becomes `( GetFreeAngleMode() && Mode() == RM_MarkObstacles ) || AnyAngleActive()`;
  - `FlipPosture` (:1267): guarded early return;
  - `Start`/`initPlacement`, and `FixRoute` after a successful fix: reset the side.
- Modify: `qa/tests/pcbnew/router/pns_route_script.{h,cpp}` (`ROUTE_OPTIONS::anyAngle`, passed to `SetAnyAngle`)
- Modify: `qa/tests/pcbnew/router/test_pns_any_angle_routing.cpp`, `qa/tests/pcbnew/router/test_pns_golden45.cpp`

**Interfaces:** Consumes `ANY_ANGLE_WALKAROUND`, `AnyAngleActive()`. Produces (LINE_PLACER, private):
`void routeStepAnyAngle( const VECTOR2I& aP ); bool rhAnyAngle( const VECTOR2I& aP, LINE& aNewHead );`
`std::optional<ANY_ANGLE_WALKAROUND::SIDE> m_anyAngleSide; ANY_ANGLE_WALKAROUND::SIDE m_lastAnyAngleSide = …::POS;`.
In the test harness, `ROUTE_OPTIONS` gains `bool anyAngle = false;` and `RunGoldenMatrix` gains
`bool aAnyAngle = false`.

`routeStepAnyAngle` clears the tail and calls `buildInitialLine( aP, l, RM_Walkaround, false )`. If the result's via
collides, it calls again with `aForceNoVia = true`, which matches the `aViaOk` loop in `rhWalkBase`. Then:
`m_head` = the result line, `m_lastAnyAngleSide` = the result side, `m_last_p_end = aP`. `FlipPosture` sets
`m_anyAngleSide` to the opposite of `m_lastAnyAngleSide`.

- [ ] **Step 1: Write the failing tests** (suite `PnsAnyAngleRouting`; `anyAngle = true`, walk, unless stated):
  - `StraightWhenNothingInTheWay` (H): 1 committed SEG from TP13 to TP14 exactly, at 17° ± 0.01°.
  - `HugsRoundPadWithOneArc` (A): committed kinds are [SEG, ARC, SEG]. 16 sampled arc points lie at 0.803 mm ± 5 nm
    from (105,90.1) mm, the arc midpoint has y < 90.1 mm, and the total length matches Task 6's formula ± 10 nm.
  - `ClearanceRuleSetsHugRadius` (E): arc radius = 0.5 + 0.5 + 0.1 + 0.003 = 1.103 mm ± 5 nm.
  - `GoesAroundOverlappingClearances` (D), and `RoutesAroundArcTrackAndKeepout` (F, TP11→TP12 and TP17→TP18):
    fixed, and `CopperDrc` is empty after `ApplyToBoard`.
  - `NoLongerThanWalkaround45` (B, C): the any-angle committed length is ≤ the MITERED_45 walk length of the same
    script.
  - `CommittedEqualsPlanned` (A, B): the committed geometry equals `planned` (FixRoute post-processing changes
    nothing).
  - `StopsBeforeForeignPad`: A with the last MOVE at (105,90.1). `planned` doesn't collide and its end ≠ (105,90.1).
  - `ViaHopIsClean` (G = R5): it has 1 VIA, and `CopperDrc` is empty.
  - `FlipPostureTakesTheOtherSide`: A with FLIP before FINISH → the arc midpoint has y > 90.1 mm.
  - `ShoveIntoAnyAngleTrackStaysClean`: apply A, then route TP15→TP16 in RM_Shove MITERED_45 with a MOVE at
    (105,89.2). No crash, and `CopperDrc` is empty.
  - `UnfixResumesFromPreviousPoint`: A with MOVE (103,88), FIX (103,88), UNFIX, MOVE (110,90), FINISH → log equals A's.
  - `TooWideForTheGapNeverViolates`: B with `trackWidth = 1000000` → `CopperDrc` is empty after `ApplyToBoard`,
    whatever `fixed` says.
  - `PnsGolden45/AnyAngleFlagIsInertOutsideWalkaround`: `RunGoldenMatrix( true )` restricted to the SHOVE and MARK
    ids equals the goldens.
- [ ] **Step 2: Run** `-t PnsAnyAngleRouting`. Expected: FAIL, for example `HugsRoundPadWithOneArc`: 0 arcs (the
  route is still 45°).
- [ ] **Step 3: Implement** the hooks and `routeStepAnyAngle`/`rhAnyAngle` as specified above.
- [ ] **Step 4: Run** `-t PnsAnyAngleRouting`, `-t PnsGolden45` and the Guard. Expected: `*** No errors detected`
  for all three.
- [ ] **Step 5: Check the forbidden files.**
  `git diff --stat custom/10.0 -- pcbnew/router/pns_{walkaround,shove,optimizer,node,dragger,frame}.* pcbnew/router/pns_diff_pair* pcbnew/router/pns_meander* libs/kimath`
  must print nothing. `git diff custom/10.0 -- pcbnew/router/pns_line_placer.cpp` must show only the hooks and the
  new functions.
- [ ] **Step 6: Commit** `any-angle 4.8: any-angle placement in LINE_PLACER`.

### Task 9: Rotated frame equivalence

**Files:** Modify `qa/tests/pcbnew/router/test_pns_any_angle_routing.cpp` (test only).

- [ ] **Step 1: Write the tests** (suite `PnsAnyAngleFrame`). `SameRouteInA21DegreeFrame` runs A, B and R5 with
  `frameDeg` 0 and 21. Both runs must commit the same number of items, of the same kinds, in the same order after
  sorting. Every coordinate must agree within 5 nm. `CopperDrc` must be empty for the 21° run.
- [ ] **Step 2: Run** `-t PnsAnyAngleFrame`. Expected: `*** No errors detected`. If an arc is off by more than 5 nm,
  stop and report to Gabriel: the fix (a centre-preserving `FRAME::ArcToBoard`) touches `pns_frame.*` and needs his
  OK.
- [ ] **Step 3: Commit** `any-angle 4.9: frame equivalence tests`. Push. **Phase 4 review gate.**

## Phase 5: UI

### Task 10: Corner-mode entry, hotkey, status bar

**Files:** Modify `pcbnew/router/router_tool.cpp`:
- `:253-260`: new static action after `ACT_SwitchCornerModeArc90`;
- `:620-658`: a submenu check item, `&& !AnyAngleActive()` added to the four existing check conditions, and a new
  condition;
- `:799-840`: `handlePnSCornerModeChange`;
- `:2987`: status text;
- the `setTransitions` entry that binds the other corner actions.

**Interfaces:** Consumes `SetAnyAngle`, `AnyAngleActive`. Produces the action
`pcbnew.InteractiveRouter.SwitchRoundingAnyAngle`. It has hotkey `MD_CTRL + MD_SHIFT + MD_ALT + 'W'`, friendly name
"Track Corner Mode Any Angle", and tooltip "Route at any angle, hugging obstacles at their clearance (walk around)".
Behaviour:
- Choosing it calls `SetAnyAngle( true )`, and `SetMode( RM_Walkaround )` if the mode is different.
- The four 45°/90° actions call `SetAnyAngle( false )` and then do what they do today.
- `ACT_SwitchCornerModeToNext`, while any-angle is on, only calls `SetAnyAngle( false )`.
- The status text is "Any angle" when `AnyAngleActive() && m_router->Mode() == PNS::PNS_MODE_ROUTE_SINGLE`.

- [ ] **Step 1: Check the hotkey is free.** `grep -rn "MD_SHIFT + MD_ALT + 'W'\|MD_ALT + MD_SHIFT + 'W'" pcbnew common`
  must print nothing before the change and only the new action after it.
- [ ] **Step 2: Implement**, then build `--target pcbnew_kiface`. Expected: ninja finishes with no errors.
- [ ] **Step 3: Run** the Guard. Expected: `*** No errors detected`.
- [ ] **Step 4: Manual check.** From the worktree root, Gabriel runs
  `kicad-custom/scripts/kicad-custom --build-tree pcbnew qa/data/pcbnew/any_angle/hug_obstacles.kicad_pcb` and goes
  through these:
  - the menu check marks are exclusive;
  - Ctrl+Shift+Alt+W switches to Walk around;
  - the route hugs P1 with an arc;
  - '/' flips the side;
  - Ctrl+/ returns to 45°;
  - Shove ignores the flag.
- [ ] **Step 5: Commit** `any-angle 5.10: Any angle corner style in the router UI`. Push. **Phase 5 review gate.**

## Phase 6: performance and wrap-up

### Task 11: Performance budget, full verification, docs

**Files:** Modify `qa/tests/pcbnew/router/test_pns_any_angle_routing.cpp`; Modify `kicad-custom/docs/roadmap.md`
(status of row 7) and `kicad-custom/AGENTS.md` (Current status: what changed, limitations, manual recipe).

- [ ] **Step 1: Write the test** `PnsAnyAnglePerf/ViaFieldMoveTime`. Run C with 40 MOVEs along the polyline
  (117,89) → (121.5,91.5) → (126,94.5), spaced evenly, then FINISH. Check `max( moveMs ) < 150` and
  `median( moveMs ) < 5`, and print both with `BOOST_TEST_MESSAGE`.
- [ ] **Step 2: Run** `-t PnsAnyAnglePerf`. Expected: `*** No errors detected`. Record the median and maximum in the
  AGENTS.md entry.
- [ ] **Step 3: Full verification.** Run all of `qa_pcbnew` and compare against
  `~/Documents/Project/KiCAD-Mods/worktrees/baseline-qa_pcbnew.log`: every baseline case still passes, and the only
  new cases are the PnsGolden45/PnsAnyAngle* ones. Also run
  `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/common/qa_common -t 'GridHelperTest:ProjectFile:CustomBuildIdentity'`,
  which must print `*** No errors detected`.
- [ ] **Step 4: Docs.** Add the summary, the v1 limitations from section 1 and the manual test recipe from Task 10
  to AGENTS.md, and set the roadmap row to "built, in review".
- [ ] **Step 5: Commit** `any-angle 6.11: performance test, docs`. Push, then stop for Gabriel's review before
  merging into `custom/10.0`.
