# Adjust Shape: design

Date: 2026-12-29
Status: approach and behaviour approved by Gabriel 2026-12-29. Points marked
**(call)** were settled while writing this up and are open to correction.

## Intent

Reshaping a polygon today means adding corners one at a time and dragging each
into place. Gabriel wants to draw the change instead: start on the edge, click
out a path, finish on the edge, and have the polygon take that shape. A simple
workflow is the goal.

KiCad has nothing that does this. Create Corner is the hassle described above,
Merge Polygons needs a second overlapping graphic polygon, and Add a Zone
Cutout only removes area from zones.

## Workflow

1. Select one zone, rule area or graphic polygon.
2. Right-click > Shape Modification > **Adjust Shape**.
3. The first click starts at the nearest point on the edge. Cutout edges work too.
4. Click out the path, with the usual grid, object and 45° snapping. Backspace
   removes the last point. Ctrl draws at any angle.
5. Click the edge again to finish. Esc drops the path; Esc again leaves the tool.

The polygon keeps its net, layers and settings. One undo reverts the change.

## Behaviour

- **The path becomes the new edge.** It splits the outline into two candidate
  shapes and the larger one is kept. An outside path adds; an inside path cuts
  a notch. On a cutout's edge the same rule applies to the cutout.
- **Never cuts away more than half.** If less than half of the original shape would
  be left in the result, the path is refused, however much it adds elsewhere. **(call)** This also stops a stray path
  from replacing a whole zone with a small piece.
- **Refused paths** leave the polygon alone, show a message, and keep the path so
  the last points can be removed: the outline would cross itself; the path starts
  and ends at the same point; the path crosses another edge of the same polygon.
- **Cutouts swallowed by a notch** are removed, since they are no longer inside
  the polygon. **(call)**
- **Finishing:** a click within 10 screen pixels of the edge finishes. Shift, which
  already turns object snapping off, also turns this off, so a point can be
  placed close to the edge. **(call)**
- **Preview:** the path is drawn as you go. When the cursor is on the edge, so
  that a click would finish, the resulting outline is shown. **(call)**
- **45° mode:** a one-segment path straight from edge to edge may be at any angle,
  because a 45° line from the start would usually miss the finish point. **(call)**
- **Rounded edges** outside the replaced stretch stay arcs.
- Zones are marked for refill, as when a corner is added.
- Locked items follow the normal locked-item handling. Teardrops are excluded.

## Non-goals

- Rectangles, circles and other non-polygon shapes.
- Drawing arcs in the path.
- A way to pick the smaller side.
- A toolbar button or default hotkey. One can be assigned in Preferences.
- Any file-format change, or any change to existing tools.

## Approaches

- **Splice the path into the outline (picked).** Keeps arcs and edits the
  polygon in place.
- **Reuse Merge / Cutout booleans.** Less new geometry, but it flattens arcs and
  the cutout code replaces the zone with a new one.
- **Script the existing corner tools.** No new geometry, but it keeps the
  per-corner work this is meant to remove.

## Verification

Unit tests cover the geometry. The interactive part gets a manual recipe, which
Gabriel runs from the build folder before anything is installed.
