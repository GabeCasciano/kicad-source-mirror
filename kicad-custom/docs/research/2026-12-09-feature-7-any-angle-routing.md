# Feature #7 (any-angle routing with obstacle hugging): research notes

Tree: worktrees/custom @ custom/10.0 (10.0.8 + rotated grid). Line numbers are for that tree unless marked "master".
Master = upstream/master @ d74cd5af30 (2026-12-09). 10.0 branch = upstream/10.0 @ dcdc0f08d5.

## TL;DR

Upstream has **no any-angle router** and no MR working on one. "Free angle mode" works only in Highlight collisions:
a straight head from start to cursor that avoids nothing. Walkaround and shove are 45°/90° only: they trace
**octagonal hulls**, and their DIRECTION_45 optimizer skips lines with arcs. Reusable: NODE collision queries with rule
clearances, TOPOLOGY clusters, WALKAROUND's control flow, arcs end to end, and the fork's router test harness.
**Recommendation:** a new geometry module (a "pin" model of clearance disks, tangents, and a taut-string solver run as
an any-angle walkaround), hooked in by one early dispatch in LINE_PLACER when any-angle and Walkaround are both on.
Keep the 45° paths byte-identical, and record 45° golden tests before writing feature code.

## 1. What "free angle" does today

- Setting `ROUTING_SETTINGS::m_freeAngleMode` (`pns_routing_settings.h:125,170`); its dialog checkbox is enabled only
  for Highlight collisions (`dialogs/dialog_pns_settings.cpp:93-96`).
- Placement: `LINE_PLACER::buildInitialLine` (`pns_line_placer.cpp:2065`) does
  `if( GetFreeAngleMode() && Mode() == RM_MarkObstacles ) l = { m_p_start, aP }`. `rhMarkObstacles` (819-868) only
  snaps the end onto a hull when it is within half a track width. In Walkaround and Shove **the flag is ignored** and
  the head is 45°. Master is the same (master `pns_line_placer.cpp:1983`).
- Drag free angle (G, `DM_FREE_ANGLE`) calls `LINE::dragCornerFree` (`pns_line.cpp:857`). It moves one vertex and
  **forces mark-obstacles** (`pns_dragger.cpp:314-323, 939`). Free-angle segment drag is `assert(false)` (898-903).
- Corner styles are `DIRECTION_45::CORNER_MODE` {MITERED_45, ROUNDED_45, MITERED_90, ROUNDED_90} (kimath
  `direction45.h:66`, same on master), cycled in `router_tool.cpp:226-260, 616-658, 800-830`. NODE and OPTIMIZER also
  branch on it (`pns_node.cpp:303`, `pns_optimizer.cpp:692, 1112`), so a new enum value would silently fall into the
  45° branches. **Keep any-angle out of CORNER_MODE.** `ROUTER_MODE` picks the placer class (`pns_router.h:67`,
  `pns_router.cpp:420-440`). `PNS_MODE` (Mark / Shove / Walk) is a setting that LINE_PLACER branches on.

## 2. Walkaround internals, and why they can't hug arcs

- `rhWalkOnly` (748) calls `rhWalkBase` (560-745). It builds a DIRECTION_45 trace over tail + head and runs
  `WALKAROUND::Route` with the CW and CCW policies. It runs `OPTIMIZER` MERGE_SEGMENTS (and SMART_PADS) on each
  result, keeps the shorter, and applies the `cursorDistMinimum` and `splitHeadTail` heuristics. In
  `WALKAROUND::singleStep` (`pns_walkaround.cpp:94-300`), each step is: nearest obstacle →
  `TOPOLOGY::AssembleCluster` → `HullCache` (`pns_kicad_iface.cpp:840`) → `LINE::Walkaround(hull, path, cw)`
  (`pns_line.cpp:297`), which traces the hull polygon's edges. There is a 100 ms per-cluster timeout.
- Hulls (`pns_utils.cpp`): a circle becomes an octagon *circumscribing* the clearance circle
  (`BuildHullForPrimitiveShape`, 475). Rects use `OctagonalHull` with chamfer 0; segments use `SegmentHull` (178, an
  octagonal stadium); arcs use `ArcHull`; SH_SIMPLE uses `ConvexHull`. Compound shapes are unioned
  (`pns_solid.cpp:39-70`). In the fork's frame, rectangles become SH_SIMPLE. Hulls use the full clearance, and
  collision checks subtract the DRC epsilon (0.5 µm, `pns_kicad_iface.cpp:348, 981`), so a line lying on a hull is legal.
- `OPTIMIZER::Optimize` **skips MERGE_SEGMENTS, MERGE_OBTUSE, SMART_PADS and FANOUT_CLEANUP when a line has arcs**
  (`pns_optimizer.cpp:617-676`, "TODO: Fix for arcs"), and it rebuilds corners with DIRECTION_45. An any-angle path
  must bypass it; a taut path is already optimal.
- Arcs work end to end: `NODE::Add(LINE&)` splits a chain into ARC and SEGMENT items (`pns_node.cpp:685-735`),
  ROUNDED_45 already places arcs, commit goes through `m_frame.ArcToBoard` (`pns_kicad_iface.cpp:2887`), and
  `LINE::restoreUntouchedArcs` keeps arcs the walkaround doesn't touch (`qa/tests/pcbnew/router/test_pns_walkaround_arcs.cpp`).
- Missing: **no** tangent graph, visibility graph, funnel or bitangent code in the router or kimath. `CIRCLE` has
  intersections and "tangent to two lines" (`circle.h:44-136`), but no point-to-circle or circle-to-circle tangents.
  Thirdparty `delaunator` and Clipper2 `Triangulate` would only matter for a funnel or corridor approach (not recommended).

## 3. Upstream: master, GitLab, prior art

- Master router since 10.0.0: 238 commits, about 8.6k lines changed in `pcbnew/router`, **nothing any-angle**.
  Walkaround changes worth knowing: a67a397eab (first-complete policy), b240cbd4ad (optional clustering), 491a6e0aeb
  (collision filters), 5ae319d9a2 (clearance overrides), c2936a0201 (hull rounding). New-mode template: Spread Tracks
  (23fc472d9a, f380b0d27b, 72bb0746d3, 2026-10-29: a class file, `PNS_MODE_SPREAD_TRACKS`, a router_tool loop). Replay
  QA revived in 677955e643 (needs the JSON logs e46f6d13e0, 21a650e21b). Merge risk: master rewrote pns_line_placer.cpp
  (±430 lines), router_tool.cpp (±1229), pns_walkaround.cpp (±127) and pns_kicad_iface.cpp (±819), so keep hooks small.
- Issues (https://gitlab.com/kicad/code/kicad/-/issues/N):
  - Open: **9611** (wishlist since 2021, no activity: "make free angle a corner mode; enable inside shove/walk"),
    16729 (no free-angle diff pairs), 14487 (polar corner mode), 22361 (confirmed; G-drag turns free-angle tracks
    into 45°).
  - Closed: 17287 (2026-09, walkaround over-hugs hulls: octagon artefacts), 24096 (hotkey), 8691 (2021 free-angle fix).
- MRs: none for any-angle, free-angle or topological routing. The nearest is !2188 (open): walkaround when dragging footprints.
- Prior art: Altium's "Any angle" corner style with "Hug" mode
  (https://resources.altium.com/p/any-angle-routing-when-should-you-use-it). The algorithm is rubber-band (topological)
  routing: shortest homotopic paths among disks, i.e. pins with a wrap direction joined by bitangents. gEDA PCB's
  toporouter (GPL, unmaintained) did this with a CDT plus a rubber band.

## 4. Composition with PNS::FRAME

- The fork rotates the whole router world into the frame (717a40aee9, cc6038d942). A taut string doesn't depend on
  rotation, so **the solver needs no knowledge of the frame**. `FRAME::ToBoard` caches point pairs, so a segment end
  and the next arc start land on the same board point.
- **Risk:** `FRAME::ArcToBoard` (`pns_frame.cpp:163`) rebuilds arcs from three separately rounded points. For short,
  large-radius arcs the centre and radius can move by far more than 1 nm and eat into the hug clearance. Fix: a minimum
  arc sweep (below it, emit the tangent-intersection corner, which lies outside the circle), and/or a centre-preserving
  ArcToBoard. Pin extraction must handle SH_SIMPLE as well as SH_RECT.

## 5. Gaps vs the spec

- Missing: the taut-string solver (tangents, bitangents, pins); wrapping the true clearance *arcs* (hulls are
  polygons, so a new obstacle model is needed); the placement mode itself (a setting and UI).
- Fits: "walkaround-style only" reuses WALKAROUND's policy and cluster scheme, with no shove.
- "No 45° regression" is feasible if the 45° code is untouched. But the replay suite is **disabled in 10.0**
  (`qa/tools/pns/CMakeLists.txt:171`), so new golden tests are needed.

## 6. Recommended approach (architecture proposal)

1. **Pin model** (new `pcbnew/router/pns_any_angle.{h,cpp}`). Every PNS primitive is a convex core (point, segment
   or convex polygon) Minkowski-summed with a disk: circle, oval, rect, rotated rect, roundrect (SH_SIMPLE + 4
   SHAPE_SEGMENT), via, hole, track and keepout triangle. A taut path touches only the core's vertices, inflated by
   `R = ρ + clearance(item, line) + w/2` plus a nm margin; `NODE::GetClearance` applies the netclass and custom rules.
   Arc tracks: the outer arc over its span. MVP: endpoint disks plus a sampled outer arc (conservative).
2. **Taut-string solver.** The string is start → pins (disk + CW/CCW) → end, with outer bitangents between pins that
   wrap the same way, inner bitangents between pins that wrap opposite ways, and arcs along each pin. The loop:
   - find the first collision (`NODE::NearestObstacle` / `CheckColliding`, exact SHAPE_ARC geometry);
   - insert the obstacle's cluster (`TOPOLOGY::AssembleCluster`) as pins on the policy's side;
   - drop pins whose wrap angle is ≤ 0, and repeat.

   Bounded by the walkaround iteration and time limits. Overlapping disks have no inner bitangent, so they are forced
   to the same side.
3. **ANY_ANGLE_WALKAROUND driver**, shaped like `WALKAROUND::Route`: CW, CCW and shortest policies, best result chosen
   as in `rhWalkBase`. It is stateless per Move (re-solve from the last fixed point to the cursor). Optional phase 2:
   take the homotopy from the mouse trail (rubber band of the gesture) instead of the greedy policy choice.
4. **Output**: segments plus `SHAPE_ARC(center, start, angle)`. Arcs below a minimum sweep become one corner
   (optionally a circumscribed polyline). Validate with `CheckColliding`; on failure, stop at the last valid prefix,
   as walkaround does.
5. **Placer hook**: one early dispatch at the top of `LINE_PLACER::routeStep()`
   (`if( anyAngleActive() ) { routeStepAnyAngle( aP ); return; }`).
   It skips reduceTail, handlePullback, mergeHead and optimizeTailHeadTransition (DIRECTION_45 logic).
   `buildInitialLine` returns a straight segment, as free angle does. Start, FixRoute, UnfixRoute, vias, layer switch
   and commit stay shared. The alternative, a separate `ANY_ANGLE_PLACER : PLACEMENT_ALGO` chosen in
   `ROUTER::StartRouting`, never touches LINE_PLACER but duplicates about 500 lines that would drift from upstream fixes.
6. **Setting and UI**: a new `ROUTING_SETTINGS::m_anyAngle` (JSON `any_angle`), not a CORNER_MODE value.
   "Track Corner Mode → Any angle" menu entry, hotkey, place in the cycle, and status-bar text. Active only in
   Walkaround. Existing free angle is unchanged.
7. Out of scope: diff pairs, draggers (they keep their current behaviour), shove, length tuner (meanders already work
   at any angle).

**Key files:** new `pcbnew/router/pns_any_angle.{h,cpp}` (+ `pcbnew/router/CMakeLists.txt`). Hooks in
`pns_line_placer.{h,cpp}`, `pns_routing_settings.{h,cpp}`, `router_tool.cpp`, `tools/pcb_actions.{h,cpp}` and
`dialogs/dialog_pns_settings.cpp`. Possibly `pns_frame.cpp` (centre-preserving ArcToBoard) and kimath circle tangents.

## 7. Test plan sketch

- **45° non-regression, written first on unmodified custom/10.0.** A golden-geometry Boost suite on the
  `qa/tests/pcbnew/test_pns_rotated_routing.cpp` harness (`PNS_KICAD_IFACE_BASE` + `ROUTER`, scripted
  Start/Move/Fix). Run 3-4 boards (rotated pads, SOIC/QFN fan-out, via field) × {MITERED_45, ROUNDED_45,
  MITERED_90, ROUNDED_90} × {Walk, Shove, Highlight} × frame {0°, 21°}, and serialise the committed segments and arcs.
  With any-angle off they must match the pre-change goldens exactly. Reviving `qa_pns_regressions` would mean
  backporting 677955e643 and the JSON logs: large, optional.
- **Geometry units:** point/circle and circle/circle tangents (outer, inner, overlapping, nested). One disk between
  s=(−a,0) and t=(a,0): L = 2√(a²−R²) + R(π − 2·acos(R/a)), within 2 nm. S-curve between two disks; pin release;
  collinear degenerate case.
- **Router on boards:**
  - no obstacle → one segment at 17°;
  - round pad in the way → segment–arc–segment, arc centre = pad centre, R = r + cl + w/2 (+≤1 µm), tangent break < 0.01°;
  - SOIC row hug; overlapping clearances go around the cluster, not through it; a `.kicad_dru` clearance changes the
    hug radius; an unreachable target gets stuck, as walkaround does; via at the end, and a layer switch;
  - **DRC on the committed board: zero clearance or unconnected violations**; a 21° frame matches identity within
    ±2 nm; Move time on a dense BGA field stays under the walkaround time limit.

## 8. Dependencies, size, risks

- Feature 2: **none**. Per-layer widths already reach the router through SIZES_SETTINGS. Feature 0: build only.
- Size: geometry and solver about 1.0-1.3k LOC; placer hook and via/layer handling about 200; settings and UI about
  150; tests about 700, plus 2-3 small boards. **About 2.5-3k LOC, 2-3 focused weeks.**
- Risks: speed on dense boards (cluster-local pins, existing time limits); rounding at exact hug distance (nm margin
  plus the 0.5 µm epsilon); the greedy CW/CCW choice picking a surprising side (phase 2); router churn on master (small hooks).

## 9. Questions for Gabriel

1. Corners: true arcs (PCB_ARC) around obstacles, or a circumscribed polyline? If arcs, what minimum sweep or radius
   should fall back to a plain corner?
2. Selection: a new "Any angle" corner-mode entry (hotkey, in the cycle), or "Free angle checkbox + Walkaround"? If the
   user is in Shove or Highlight, fall back to walkaround or grey it out?
3. Steering: in phase 1 may the router choose the side (the shortest path, like walkaround), or must it follow the
   side the cursor went round (rubber band of the mouse trail) from the start?
4. Hug distance: exactly the minimum clearance (+0.5 µm epsilon), or clearance plus a user margin?
5. Single tracks only, or diff pairs too (#16729)? Is it OK that dragging an any-angle track uses the existing draggers?
