# Grid Angle panel: design

Agreed with Gabriel 2026-12-10. Branch `feature/grid-angle-panel` (worktree
`worktrees/grid-angle`), from `custom/10.0` @ 3a1a60a5b8. A small change.

## Why

The rotated grid (from `rotgrid/10.0`) is set through Place ▸ Grid Angle…, a dialog where
the angle is typed every time. Boards like lobster use a few angles over and over (footprints
at 21° and −21° and their 90° turns), one per section of the board, each section aligned to
its own footprint. Gabriel wants to switch between those with one click, without typing.

## Goals

- A docked **Grid Angle** panel in the PCB Editor, under Properties on the left.
- Saved entries: each holds a **name, an angle and a grid origin**. Clicking one sets both
  the grid angle and the grid origin.
- A **Reset angle** button (angle → 0°, origin unchanged, like Place ▸ Reset Grid Angle).

## Non-goals

- Hotkeys for single entries.
- The panel in the Footprint Editor (its grid angle isn't saved anywhere today).
- Any change to how the rotated grid, snapping or the router work.

## Anti-goals

- A project that never saves an entry must be byte-for-byte the file it is today (no new
  key), and stock KiCad 10 must open every board and project unchanged.

## Approaches

- **Native docked panel (chosen).** A wx panel registered with the frame's AUI manager like
  the Impedance and IR Drop panels; its buttons call the code the Place menu items already
  use (`PCB_CONTROL::DoSetGridRotation`, `DoSetGridOrigin`).
- Inside the Properties panel: rejected, Gabriel asked for a panel of its own under it.
- A toolbar dropdown: rejected, no room for origins or the reset button, and not a panel.
- A Python plugin: rejected, plugins can't add docked panels.

Upstream KiCad has no grid rotation (it is fork-only), so there is nothing upstream to reuse
or to collide with.

## The panel (as agreed)

```
┌ Grid Angle ────────────────────────────┐
│ Now: 21°   origin (102.50, 48.00)      │
│ Angle [ 21     ]°     [Align to footprint]
│ ────────────────────────────────────── │
│   Board axes   0°   (0.00, 0.00)       │
│ ▶ Left arm    21°   (102.50, 48.00)    │
│   Right arm  −21°   (157.50, 48.00)    │
│ ────────────────────────────────────── │
│ [Save current]  [Delete]  [Reset angle]│
└────────────────────────────────────────┘
```

- **Now** line: the current angle and grid origin (in the frame's units), always in step with
  however they changed: this panel, the Place menu, Align Grid to Footprint, undo/redo of the
  origin, loading a board.
- **Angle field**: type a one-off angle (Enter applies it). Same validation as the dialog.
- **Align to footprint**: runs the existing `PCB_ACTIONS::gridAlignToFootprint`.
- **Entries**: click (single click) applies angle and origin. Double-click renames. The entry
  matching the current angle and origin is marked (▶).
- **Board axes**: a built-in first row (0°, origin (0, 0)); not saved, can't be deleted or
  renamed. *(Builder's call, from the agreed sketch.)*
- **Save current**: adds the current angle and origin; the name defaults to the angle
  ("21°"). If an entry with the same angle and origin exists, it is selected instead.
- **Delete**: removes the selected entry (not Board axes).
- **Reset angle**: runs `PCB_ACTIONS::gridResetAngle`.
- **View ▸ Panels ▸ Grid Angle** shows/hides it; shown state and size are remembered in
  `pcbnew.json` like the other panels.

## Storage

Per board, in the `.kicad_pro`, next to the existing `rotated_grid.angle_deg`:

```json
"rotated_grid": {
  "angle_deg": 21.0,
  "presets": [
    { "name": "Left arm",  "angle_deg": 21.0,  "origin_mm": [102.5, 48.0] },
    { "name": "Right arm", "angle_deg": -21.0, "origin_mm": [157.5, 48.0] }
  ]
}
```

- No `presets` key until the first entry is saved; once present it is written as a whole
  (a deleted entry is gone from the file). Unknown fields in an entry are ignored.
- Angles stored as shown (normalised to (−180°, 180°]); origins in mm.
- Editing entries marks the project modified, like changing the angle does today.

## Left to the builder

- Exact AUI placement so it docks under Properties (`Left().Layer(5)`, next position).
- A UI-free model for the entry list (add, rename, delete, match, JSON) so it can be tested
  without a window, as the PDN and impedance panels do.
- Matching tolerance for "the current entry" (e.g. 1e-6° and 1 nm).
- Prior art in the same editor: the Appearance panel's Viewports list (save / restore / rename
  / delete) — follow its look and behaviour where they fit.

## Tests

- qa_common `ProjectFile`: presets round trip; no key without entries; deleted entries
  stay deleted after save and reload; stock-shaped file unchanged.
- qa_pcbnew: the entry-list model (add, duplicate save selects, rename, delete, match).
- Manual recipe added to `kicad-custom/docs/manual-test.md`.
