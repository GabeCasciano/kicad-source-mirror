# Adjust Shape Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A Shape Modification action that replaces a stretch of a polygon's edge with a path drawn from edge to edge.

**Architecture:** A pure geometry module does all the shape work on `SHAPE_POLY_SET` and is unit-tested. A thin interactive loop in `DRAWING_TOOL`, modelled on `DrawZone`, collects the path with `POLYGON_GEOM_MANAGER`, previews with `POLYGON_ITEM` and commits in place.

**Tech Stack:** C++17, KiCad tool framework, kimath (`SHAPE_LINE_CHAIN`, `SHAPE_POLY_SET`), Boost.Test (`qa_pcbnew`).

**Spec:** `kicad-custom/docs/plans/2026-12-29-adjust-shape-design.md`

## Global Constraints

- Branch `feature/adjust-shape` from `custom/10.0`, worktree
  `~/Documents/Projects/KiCAD-Mods/worktrees/adjust-shape`.
- Build only through `../nice-build.sh kicad-custom/scripts/build.sh --no-install --target <t>`.
  Never install from this branch. Never touch `~/opt/kicad-rotgrid`.
- Run tests with `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t AdjustShape`.
- Mark each fork-specific block in KiCad sources `// kicad-custom Adjust Shape`
  (`# kicad-custom Adjust Shape` in CMake).
- No file-format change; no change to existing tools' behaviour.
- Finish distance: 10 screen pixels. Minimum result: half the original contour area.
- Strings, verbatim:
  - action "Adjust Shape", tooltip "Draw a new edge for a polygon, from one point on its edge to another"
  - commit "Adjust Shape"
  - "The new outline would cross itself."
  - "Start and finish at different points on the edge."
  - "The path crosses another edge of this shape."
  - "This would cut away more than half of the shape."

## Review Focus

1. **Path that weaves across the edge:** keeps the main body or is refused, never
   leaves only a fragment. Task 1, `WeavingPathNeverLeavesFragment`.
2. **Path spanning the outline's first/last vertex:** same result whichever vertex
   the outline starts at. Task 1, `ResultIndependentOfFirstVertex`.
3. **Graphic polygon with a slit-joined hole** (from Subtract Polygons): its edge
   overlaps itself, so a naive check refuses every path. Task 1, `FracturedPolygonIsEditable`.
4. **Rounded zone:** untouched corners stay arcs. Task 1, `UntouchedArcsSurvive`.
5. **Undo, or deleting the item, while the tool waits for its first click:** no stale
   pointer. Task 2 exits the tool on undo/redo/delete before a path starts; manual step 9.

---

### Task 1: Geometry

**Files:**
- Create: `pcbnew/adjust_shape/adjust_shape_geometry.h`, `pcbnew/adjust_shape/adjust_shape_geometry.cpp`
- Create: `qa/tests/pcbnew/adjust_shape/test_adjust_shape_geometry.cpp`
- Modify: `pcbnew/CMakeLists.txt`, `qa/tests/pcbnew/CMakeLists.txt` (each next to the `track_widths/` entries)

**Interfaces (produces):**

```cpp
namespace ADJUST_SHAPE
{
struct CONTOUR
{
    int m_Outline = 0;
    int m_Hole = -1;        // -1: the outer edge
};

struct EDGE_POINT
{
    CONTOUR  m_Contour;
    VECTOR2I m_Pos;
};

enum class RESULT { OK, SAME_POINT, NOT_ON_EDGE, CROSSES_ITSELF, CROSSES_OTHER_EDGE, CUTS_TOO_MUCH };

/// Copy to edit. Slit-joined holes become real holes; anything else is returned unchanged.
SHAPE_POLY_SET PrepareForEdit( const SHAPE_POLY_SET& aPoly );

/// Nearest point on any contour, or on aOnly if given. nullopt for an empty polygon.
std::optional<EDGE_POINT> NearestEdgePoint( const SHAPE_POLY_SET& aPoly, const VECTOR2I& aPos,
                                            const std::optional<CONTOUR>& aOnly = std::nullopt );

/// aLocked, then aLeader if it ends at aEnd, then aEnd. No duplicate neighbours.
SHAPE_LINE_CHAIN FinishPath( const SHAPE_LINE_CHAIN& aLocked, const SHAPE_LINE_CHAIN& aLeader,
                             const VECTOR2I& aEnd );

/// Replace part of aContour with aPath (first and last points on that contour).
/// aPoly is changed only when OK is returned.
RESULT AdjustPolygon( SHAPE_POLY_SET& aPoly, const CONTOUR& aContour, const SHAPE_LINE_CHAIN& aPath );
}
```

- [ ] **Step 1: Write the failing tests** in suite `AdjustShape`. Coordinates are mm
  (`pcbIUScale.mmToIU`); `SQUARE` is (0,0)-(10,10), area 100. Areas compare within 0.01 mm².

| Test | Input | Assert |
|---|---|---|
| `OutsidePathAdds` | path (10,2)(14,2)(14,6)(10,6) | OK, area 116, contains (12,4) |
| `InsidePathNotches` | path (10,2)(6,2)(6,6)(10,6) | OK, area 84, excludes (8,4) |
| `PathDirectionDoesNotMatter` | both paths above, reversed | same areas |
| `PathAroundCorner` | path (10,8)(12,8)(12,12)(8,12)(8,10) | OK, area 112, contains (11,11) |
| `ChopsCorner` | path (10,6)(6,10) | OK, area 92 |
| `ResultIndependentOfFirstVertex` | first two paths, for all 4 starting vertices and both windings | areas 116 and 84 |
| `WeavingPathNeverLeavesFragment` | path (10,2)(14,2)(14,4)(6,4)(6,6)(10,6) | not OK and unchanged, or area >= 50 |
| `CrossingFarEdgeRefused` | path (10,2)(-4,2)(-4,14)(5,14)(5,10) | not OK and unchanged, or area >= 50 |
| `SelfCrossingPathRefused` | path (10,2)(14,6)(14,2)(10,6) | `CROSSES_ITSELF`, unchanged |
| `SamePointRefused` | path (10,2)(14,2)(14,6)(10,2) | `SAME_POINT`, unchanged |
| `OffEdgeRefused` | path (11,2)(14,2)(10,6) | `NOT_ON_EDGE`, unchanged |
| `GrowsHole` | hole (4,4)-(6,6), its contour, path (6,4.5)(8,4.5)(8,5.5)(6,5.5) | OK, net area 94 |
| `NotchThroughHoleRefused` | same hole, outer edge, path (10,4.5)(5,4.5)(5,5.5)(10,5.5) | `CROSSES_OTHER_EDGE`, unchanged |
| `SwallowedHoleRemoved` | same hole, outer edge, path (10,3)(3,3)(3,7)(10,7) | OK, 0 holes, area 72 |
| `HoleThroughOuterEdgeRefused` | same hole, its contour, path (6,4.5)(12,4.5)(12,5.5)(6,5.5) | `CROSSES_OTHER_EDGE`, unchanged |
| `UntouchedArcsSurvive` | 10 mm square with four 2 mm corner arcs, path (10,4)(12,4)(12,6)(10,6) | OK, `ArcCount()` 4, area up by 4 |
| `PathEndingOnArc` | same rounded square, ending on the chain point nearest a corner arc's middle | OK, area within 0.05 mm² of the same edit after `ClearArcs()` |
| `FracturedPolygonIsEditable` | square with that hole after `Fracture()`, through `PrepareForEdit`, first path | 1 hole; OK; net area 112 |
| `PrepareKeepsArcs` | rounded square | `ArcCount()` still 4 |
| `NearestPointPicksHoleEdge` | square with hole, position (6.2,5) | hole 0, point (6,5) |
| `NearestPointHonoursContour` | same, position (6.2,5), outer only | hole -1, on the outer edge |
| `FinishPathUsesLeader` | locked (0,0), leader (0,0)(2,0)(4,2), end (4,2) | exactly those 3 points |
| `FinishPathIgnoresShortLeader` | locked (0,0), leader (0,0)(3,3), end (4,2) | (0,0)(4,2) |

- [ ] **Step 2: Add stubs** returning `NOT_ON_EDGE` / empty values, the CMake entries, then
  build target `qa_pcbnew` and run the suite. Expected: it links, and the tests fail on
  assertions. The first build configures a new folder.

- [ ] **Step 3: Implement.** The parts the tests don't determine:
  - `AdjustPolygon` works on a copy. `Split( p, true )` the contour at both path ends (-1
    gives `NOT_ON_EDGE`), then re-find both indices, since the second split shifts them.
  - Candidate 1 is the path plus the contour from path end forward to path start.
    Candidate 2 is the reversed path plus the contour from path start forward to path end.
    `Slice` cannot wrap, so join two slices when the stretch passes the last vertex.
  - After joining, compare each candidate's area with the same join made from an arc-free
    copy. If they differ by more than 0.05 mm², use the arc-free one.
  - Drop candidates where `SelfIntersecting()` is set. None left: `CROSSES_ITSELF`. Take the
    largest. If it is under half the original contour area: `CUTS_TOO_MUCH`.
  - Then check every other contour in the polygon set: `Intersect` with the new contour gives
    `CROSSES_OTHER_EDGE`. For an outer-edge edit, remove that outline's holes that are now
    outside. For a hole edit, remove other holes now inside it.
  - `PrepareForEdit` calls `Unfracture()` only when a contour already self-intersects, because
    it can drop arcs.

- [ ] **Step 4: Run the suite.** Expected: `*** No errors detected`.

- [ ] **Step 5: Commit** `adjust-shape 1/3: splice a drawn path into a polygon outline`.

---

### Task 2: Interactive tool, action and menu entry

**Files:**
- Modify: `pcbnew/tools/pcb_actions.h`, `pcbnew/tools/pcb_actions.cpp` (next to `simplifyPolygons`)
- Modify: `pcbnew/tools/drawing_tool.h`, `pcbnew/tools/drawing_tool.cpp`
- Modify: `pcbnew/tools/edit_tool.cpp` (`makeShapeModificationMenu`, before `editVertices`)

**Interfaces:**
- Consumes: everything in `ADJUST_SHAPE`.
- Produces: `static TOOL_ACTION PCB_ACTIONS::adjustShape;` named
  `pcbnew.InteractiveDrawing.adjustShape`, `AS_GLOBAL`, `AF_ACTIVATE`, icon
  `BITMAPS::add_graphical_polygon`, no default hotkey; `int DRAWING_TOOL::AdjustShape( const
  TOOL_EVENT& aEvent )`; `DRAWING_TOOL::MODE::ADJUST_SHAPE`, appended last in the enum.

- [ ] **Step 1: Register the action.** Add the `Go()` transition, and the menu entry with
  condition `selectionHasEditableCorners`. Add the new mode to `canUndoPoint` but not to
  `canCloseOutline`.

- [ ] **Step 2: Implement `AdjustShape`** from `DrawZone`'s loop, with these differences:
  - Get the item with `RequestSelection`, filtered as `EDIT_TOOL::EditVertices` does, then
    `ReportFilteredLockedItems()`. Return unless it is exactly one non-teardrop `ZONE` or one
    `SHAPE_T::POLY` `PCB_SHAPE`.
  - Work on `PrepareForEdit()` of its outline. Clear the selection while drawing, so the point
    editor's handles can't take the clicks, and reselect the item on every exit where it still exists.
  - Snap using the item's layers, not the active layer.
  - First click: `NearestEdgePoint( poly, cursorPos )`. Later clicks look only at that contour.
    The path finishes when the unsnapped mouse position is within `getView()->ToWorld( 10 )` of
    it and Shift is up; the finish point is the nearest edge point to the snapped cursor.
  - A double-click acts as a single click.
  - Preview: normally the locked and leader points. When a click would finish, run
    `AdjustPolygon` on a copy and, if OK, show that contour instead.
  - On finish, OK: `BOARD_COMMIT::Modify`, write the outline back (`*zone->Outline()`, then
    `HatchBorder()` and `SetNeedRefill( true )`; or `SetPolyShape()` and `SetHatchingDirty()`),
    push "Adjust Shape", reselect, post `EVENTS::SelectedItemsModified`, leave the tool.
  - On finish, refused: `ShowInfoBarError` with the matching string and keep the path.
    `NOT_ON_EDGE` uses the "Start and finish…" string.
  - Backspace on the start point drops the path. Undo, redo or delete before a path has
    started leaves the tool without touching the item pointer, and passes the event on.

- [ ] **Step 3: Build** targets `pcbnew_kiface`, `pcbnew` and `qa_pcbnew`. Expected: no errors
  and no new warnings in the touched files.

- [ ] **Step 4: Run suites** `AdjustShape`, `Zone*` and `PNS*:Pns*:DRC*`. Expected: `AdjustShape`
  passes; the others match `../baseline-qa_pcbnew.log`.

- [ ] **Step 5: Commit** `adjust-shape 2/3: Adjust Shape tool in the Shape Modification menu`.

---

### Task 3: Docs and the build to try

**Files:** Modify `kicad-custom/docs/manual-test.md`, `kicad-custom/docs/roadmap.md`,
`kicad-custom/README.md`, `kicad-custom/AGENTS.md`

- [ ] **Step 1: Add "Feature 8c: Adjust Shape" to the manual recipe:**
  1. Zone: add a bump, then a notch; Ctrl+Z once undoes each; net and layers unchanged.
  2. A path around a corner.
  3. The same on a rule area and on a graphic polygon.
  4. Grow a cutout from its own edge.
  5. Rounded zone (corner smoothing off, arcs in the outline): the other corners stay round.
  6. A path that crosses itself: message shown, Backspace continues it.
  7. Shift places a point close to the edge without finishing.
  8. Esc once drops the path, twice leaves the tool; the item is selected again.
  9. Start the tool, press Ctrl+Z before clicking: no crash.
  10. Locked polygon: the usual locked-item message.
  11. Grid Angle at 30°: the path follows the rotated grid.
  12. Footprint editor: works on a graphic polygon.
  13. Save and reopen: the shape is unchanged.
- [ ] **Step 2: Add roadmap row 8c** as built, awaiting review, and a line in the README's feature list.
- [ ] **Step 3: Replace `~/Documents/Project/` with `~/Documents/Projects/`** in `README.md` and
  `AGENTS.md`. Dated plans stay as written.
- [ ] **Step 4: Full build** (`--no-install`, no target), then check that
  `kicad-custom/scripts/kicad-custom --build-tree pcbnew` starts.
- [ ] **Step 5: Commit** `adjust-shape 3/3: manual recipe, roadmap, folder paths`. Hand over to
  Gabriel to try. Merging, installing and pushing wait for Gabriel's OK.
