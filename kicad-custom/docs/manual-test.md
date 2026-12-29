# kicad-custom: manual test recipes (features 2–7 and the polish pass)

Run these once `integration/next` is installed (`update`). Test boards live in the source tree
(`qa/data/pcbnew/...`) of the checkout that was installed. Each recipe is short; together they
take about an hour.

## Polish pass (branding, launcher, install guard)
1. Open the PCB editor and the 3D viewer: both window titles end with "— KiCad Custom".
2. Help menu: "About KiCad Custom".
3. Open and re-save a project that never used the rotated grid: its `.kicad_pro` has no
   `rotated_grid` key.

## Feature 2: Impedance panel
Use a 6-layer JLC06161H-3313 board (dielectric εr 4.3, as in JLCPCB's calculator).
1. View ▸ Panels ▸ Impedance; + New "SE50", Single, 50 Ω → F.Cu ≈ 0.151 mm and In2.Cu ≈
   0.142 mm, both ✓.
2. Board Setup: link a netclass to SE50; route one of its nets → a green ≈ 50 Ω meter next to
   the cursor.
3. Board Setup: change the L1–L2 prepreg to 0.12 mm, OK → an info bar and "Stackup changed:
   F.Cu 0.151 → 0.17x mm".
4. Set the minimum track width to 0.2 mm → the F.Cu row shows "✗ min".
5. Select a few tracks → one bar per group; a USB pair shows Zdiff.
6. Open the Fabrication section: etch 0.5 mil, mask 0.6 mil over the trace, 1.0 mil between
   traces (JLCPCB's values), with a JLCPCB reset button.
7. Save; the `.kicad_pro` has widths in `tuning_profiles` and the rest in
   `kicad_custom_impedance`.

## Feature 3: Return-path DRC
1. On a 4-layer board (F / In1 GND / In2 PWR / B), cut a 1 mm slot in the In1 GND pour under a
   track; refill.
2. Custom rule: `(rule rp (condition "A.NetName == '<net>'") (constraint return_path (stitch_distance 1mm)))`.
3. Run DRC → one "Return path gap" with its outline. Move the track over solid plane → gone.
4. Add an F→B via on that net → "Missing return-path stitching" (GND→PWR). A GND–PWR capacitor
   within 1 mm clears it.
5. Board Setup ▸ Violation Severity: both items under Signal Integrity, as warnings.
6. If the track's netclass has an impedance profile, the DRC uses the same reference layers as
   the Impedance panel.

## Feature 4: xSignals
Open `qa/data/pcbnew/xsignals/byte_lane.kicad_pro`.
1. Board Setup ▸ xSignals: 9 chains (DQ5 39.2 mm). Rename DQ0 → BL0_DQ0, OK, save, reopen: the
   name stays. Field `xSignal=block` on R6 → DQ5 leaves the list.
2. DRC → DQ5 `net_chain_length` and `net_chain_skew`, both naming chain "DQ5".
3. Tune DQ5_R → HUD "DQ5_R | DQ5", 39.2 mm, window 39.8/40.2, Remaining +0.800 mm, green once
   inside.
4. Net inspector: chain columns, Group by net chain, right-click a DQ track ▸ Net Chains ▸
   Highlight/Select.
5. Set xSignals to Off: chain columns and menu items gone, HUD as stock, no chain keys saved.
6. Resistor arrays: an `R_Array_Convex_4x0402` (or field `xSignal=array`) bridges pads
   1–8, 2–7, 3–6, 4–5.

## Feature 5: Reflection analysis
1. Open `qa/data/pcbnew/si/si_line_50ohm.kicad_pro`, select the track, Inspect ▸ Reflection
   Analysis…, Run → R2-1 overshoot ≈ 36 %.
2. Rs 50, R term 50, Run → 0 %.
3. Rs 2, Run → settling "—", the log notes the ringing.
4. Dialog open: delete the track, Run → "not fully routed"; undo, Run → plots again.
5. Export Netlist…, then `ngspice -b SIG50.cir`.
6. `si_chain.kicad_pro`, net DP_P, tick Differential pair, R diff 100, Run.

## Feature 6: IR drop
1. Open `qa/data/pcbnew/pdn/pdn_demo.kicad_pro`, View ▸ Panels ▸ IR Drop, Run → U2/U3/U4
   drops ≈ 2.17 / 2.38 / 2.51 mV, map on F.Cu; PgDn shows B.Cu.
2. Set U4 Min V to 3.3 → amber out-of-date bar; Run → FAIL.
3. Delete a GND via in the 3V3 pour, Run: answer No → Summary warns "Zones not refilled";
   answer Yes → no warning, Ctrl+Z undoes the refill.
4. Close the pane → the map leaves the canvas.
5. Mesh 0.05, Run, Cancel → stops within a second.

## Feature 7: Any-angle routing
Open `qa/data/pcbnew/any_angle/hug_obstacles.kicad_pcb`.
1. Hover TP1, X, then Ctrl+Shift+Alt+W → status bar "Any angle / Walk around".
2. Move to TP2: the track arcs over P1 at clearance; '/' takes it under P1.
3. Right-click ▸ Track Corner Mode: only Any Angle checked. Click TP2 → segment–arc–segment.
4. Ctrl+/ → "45-degree". In Shove mode (Ctrl+<) the route stays 45°.

## Feature 8a: Grid Angle panel
Open `qa/data/pcbnew/any_angle/hug_obstacles.kicad_pcb`.
1. View ▸ Panels ▸ Grid Angle → the pane docks under Properties; only "Board axes" ▶; the
   Origin column is not cut off.
2. Close and reopen the board with entries saved: the grid angle and origin are what the
   file says, not an entry's (nothing applied on load).
3. Select a footprint, Align to Footprint, Save Current → a row "N°" with that origin, ▶.
   Double-click → rename "Left arm".
4. Type 21 + Enter → Now 21°, ▶ gone; click Left arm → its angle is back, ▶ on it.
5. Type 45 + Enter, Save Current → a "45°" row. Click Left arm, 45°, Left arm, 45°, then
   Ctrl+Z once → the origin goes back to where it was before step 3's Align and the Now line
   follows: switching angles around one origin left no undo steps.
6. Click 45° (origin and angle back), Delete → the row goes, the grid stays where it is.
7. Ctrl+U (switch units) → the origin column and Now line change units.
8. Save, reopen: the entries are there; a board never given an entry saves no
   `presets` key.
9. Reset Angle → 0°, origin unchanged.
10. Drag the pane taller, hide it (View ▸ Panels ▸ Grid Angle), quit. Start and quit without
    showing it. Start, show it → it has the height you gave it.

## Feature 8b: Track Widths panel
Open `qa/data/pcbnew/track_widths/track_widths.kicad_pcb` (pads left to right: SIG, PWR,
USB_D+, USB_D-, RF, NOOPT; a rule area covers the board).
1. View ▸ Panels ▸ Track Widths → the pane docks under Properties / Grid Angle with
   "Highlight a net to see its track widths."
2. Hover the PWR pad, press ` → Net: PWR, Net class: Power, From: netclass 'Power'; 0.5000 on
   F.Cu, In1.Cu, In2.Cu, B.Cu; ▶ on F.Cu; "Widths in mm". Not 0.09 (the rule-area rule).
3. Highlight RF → outer layers 0.2000 (1: netclass 'Default'), inner 0.1500 / min 0.1000
   (2: rule 'inner_rf').
4. PgDn / PgUp → ▶ moves to B.Cu / F.Cu. Ctrl+U → values in mils (0.2 mm = 7.87).
5. Escape (clears the highlight) → the hint. Click the RF pad (choose the pad if asked) →
   the RF table from the selection; Escape → the hint.
6. Route (X) from the USB_D+ pad → USB_D+, 0.1800, From: netclass 'USB' (diff pair). PgDn
   mid-route → ▶ on B.Cu. Esc Esc → the hint.
7. File ▸ Board Setup ▸ Net Classes: Power track width 0.6 mm, OK → PWR reads 0.6000 when
   highlighted (and at once if it already was).
8. Board Setup ▸ Custom Rules: break the syntax, OK → no crash; the panel shows the net class
   values. Fix it again.
9. File ▸ Revert (and File ▸ Open of another board) with a net shown → no crash; highlight a
   net → the panel follows the reloaded board.
9a. Inspect ▸ Design Rules Checker ▸ Run DRC with a net shown → the values stay (not "—").
9b. Search pane (Ctrl+G) ▸ Nets, click RF → the panel shows RF. Appearance ▸ Nets, right-click
    the USB net class ▸ Highlight Nets → Nets: USB_D+, USB_D- (one table, 0.1800).
10. Close the pane with its ✕, highlight PWR, reopen it → PWR is shown. Quit and start →
    the pane is back with the height you gave it.
11. Route on a big board with the pane open → no noticeable slowdown.

## Feature 8c: Adjust Shape
Any scratch board with a copper zone and a graphic polygon. No hotkey by default; one can be
set in Preferences ▸ Hotkeys ("Adjust Shape").
1. Select the zone, right-click ▸ Shape Modification ▸ Adjust Shape. Click the edge, click out
   a path outside the zone, move back to the edge → the whole new outline is previewed; click →
   the zone has the bump and is selected. Ctrl+Z once undoes it. Net and layers are unchanged.
2. The same with a path inside the zone → a notch.
3. Start on one side and finish on the next one, around the corner.
4. The same on a rule area and on a graphic polygon.
5. Zone with a cutout: start on the cutout's edge → the cutout grows. A notch that crosses the
   cutout → "The path crosses another edge of this shape."
6. Zone made from a rounded outline (arcs) → the corners the path doesn't touch stay round.
7. A path that crosses itself → "The new outline would cross itself."; Backspace removes points,
   the message goes, and the path can be finished.
8. Hold Shift and click close to the edge → a point is placed there, the path isn't finished.
9. Esc once drops the path, twice leaves the tool; the item is selected again.
10. Start the tool, press Ctrl+Z before the first click → the last change is undone, no crash.
11. Locked zone → the usual locked-item message.
12. Grid Angle 30° → the path follows the rotated grid.
13. Footprint editor: works on a graphic polygon.
14. Save and reopen → the shape is unchanged.
