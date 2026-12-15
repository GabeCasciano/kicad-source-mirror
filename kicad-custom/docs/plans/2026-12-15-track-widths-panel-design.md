# Track Widths panel — design

Date: 2026-12-15
Status: approved 2026-12-15 (Gabriel: "when the design is ready, go ahead and put it together, install it on this machine and push it to github")

## Intent

While routing, it is hard to know the recommended track width for the net
being routed. KiCad already works this out: the design rules (net class
track width, net class diff-pair width, custom rules with layer
conditions, and v10 tuning profiles) give every net a min / recommended
("opt") / max width per copper layer. Today, though, it only surfaces in
two awkward places:

- After selecting a finished track, the bottom status bar shows
  "Width Constraints: min …; opt …; max … (from …)" for that one track
  on its one layer (`PCB_TRACK::GetMsgPanelInfo`).
- While routing, the status bar shows the width actually being drawn and
  where it came from (`ROUTER_TOOL::UpdateMessagePanel`). When the width
  dropdown is set to a fixed width, that is "user choice" and the
  recommended width is not shown at all.

The user wants to highlight a net and immediately see its recommended
track width on every layer.

## Goals

- A dockable **Track Widths** panel in the PCB editor.
- It follows the **highlighted net**, whatever highlighted it: the
  Highlight Net tool, the router (clicking to start a track or a drag), the
  Net Inspector, the Appearance panel's net list, or cross-probing from the
  schematic.
- It shows one row per copper layer: **Recommended**, **Min**, **Max**, and
  the **rule it came from**.
- The row for the active layer is marked, and the mark follows layer
  changes, including layer switches mid-route.

## Non-goals

- Clearance, diff-pair gap, via diameter/drill. Width only (the user's
  call: DRC already handles clearance well enough).
- Editing widths from the panel; it is read-only.
- Footprint editor support.
- Rules that only apply inside a rule area (for example neck-downs under a
  BGA). The panel shows the net's widths away from any rule area.
- Any change to what width the router chooses.
- A toolbar button. The panel is toggled from the View menu, like the Net
  Inspector.
- Following the net under the cursor while the router is idle (hover).
  The router does not highlight on hover (`TOOL_BASE::highlightNets` is
  only called when a route or drag starts and when it ends), and the user
  asked for "click a net, when it highlights". Hover would need a new
  signal from the router's mouse-move hot path, so it is left out.

## Anti-goals (failure even if it "works")

- Making routing feel slower. Selection events and layer changes arrive
  often, so the panel's update path must do almost nothing when the nets
  it shows have not changed (a layer change only moves the marker).
- Showing a number that disagrees with what DRC would apply to a plain
  track of that net on that layer, outside any rule area.
- Changing any existing highlight, selection or routing behaviour.

## What the panel shows

```
Net: /USB_D+            Net class: USB
  Layer     Recommended   Min    Max    From
▶ F.Cu      0.30 mm       0.20   —      netclass 'USB' (diff pair)
  In1.Cu    0.18 mm       0.15   —      rule 'inner_50ohm'
  In2.Cu    0.18 mm       0.15   —      rule 'inner_50ohm'
  B.Cu      0.30 mm       0.20   —      netclass 'USB' (diff pair)
```

- **Rows**: every enabled copper layer, in stackup order (F.Cu, inner
  layers, B.Cu), labelled with the board's layer names (user names if
  set).
- **Recommended**: the constraint's opt value; "—" if the rule sets no
  opt (for example, only the board minimum applies).
- **Min / Max**: the constraint's min / max; "—" when unset.
- **From**: the constraint's name, exactly as KiCad reports it elsewhere
  ("netclass 'USB'", "rule 'inner_50ohm'", "tuning profile 'DDR'",
  "board minimum track width" and so on).
- **Units**: the user's current display units, and the panel reformats
  when units change.
- **Active layer**: marked (▶ and/or bold). There is no mark when the
  active layer is not copper.
- **Header**: net name(s) and net class.

### Which net(s)

1. If nets are highlighted on screen (the view's render-settings
   highlight is on and has net codes), show those.
2. Otherwise, if every selected item that carries a net (track, arc, via,
   pad, zone) carries the same net, show that net.
3. Otherwise, show a hint: "Highlight a net to see its track widths."

### Several nets

- If all of them produce identical rows (same values and same "From"
  for every layer), show one table with all the net names in the header.
  The common case is a diff pair while routing.
- Otherwise, stack one table per net.
- Show at most 8 nets. When there are more (for example, selecting a
  whole net class in the Net Inspector), end with "…and N more nets".
  (My call. 8 keeps the panel readable.)

### Error states

- No board, or no DRC engine: "Design rules unavailable."
- Net code 0 (unconnected) or a net that no longer exists: treat it as
  not highlighted.

## How the widths are computed

A free function, kept separate from the panel so it can be unit tested:

```cpp
struct NET_LAYER_WIDTH
{
    PCB_LAYER_ID   layer;
    MINOPTMAX<int> value;
    wxString       source;   // constraint name
};

std::vector<NET_LAYER_WIDTH> ComputeNetTrackWidths( BOARD* aBoard, int aNetCode );
```

- For each enabled copper layer: build a temporary `PCB_TRACK` parented
  to the board, with the net and layer set, and call
  `bds.m_DRCEngine->EvalRules( TRACK_WIDTH_CONSTRAINT, &track, nullptr, layer )`.
  This is the same call `PCB_TRACK::GetWidthConstraint` makes for a real
  track, so the panel matches DRC and the existing status-bar text.
- **Diff pairs need no special case.** The net class diff-pair width is
  a `TRACK_WIDTH_CONSTRAINT` with an `A.inDiffPair('*')` condition
  (`drc_engine.cpp`), and tuning-profile diff-pair widths work the same
  way.
- **Rule areas.** Place the temporary track outside the board's bounding
  box, so `insideArea()` / `intersectsArea()` conditions never match. The
  router's own dummy track sits at the start anchor, but the panel has no
  position to use.
- **Cost.** At most 32 layers × 8 nets = 256 rule evaluations per full
  recompute, and only when the nets or the rules change.

## How the panel stays up to date (approach A: explicit hooks)

The panel reads the current state (highlighted net codes from the view's
render settings, the selection, the active layer) whenever it is told
something may have changed. It recomputes the table only when the set of
nets, or the rules, actually changed. A layer change only moves the
marker.

| Change | Where the notification comes from |
|---|---|
| Highlight via the Highlight Net tool, cross-probing, Appearance panel | Existing `BOARD_LISTENER::OnBoardHighlightNetChanged`; the panel registers as a board listener, as `PCB_NET_INSPECTOR_PANEL` does |
| Router highlight (start of a route or drag, and the restore when it ends) | New one-line notify in `PNS::TOOL_BASE::highlightNets` (`pcbnew/router/pns_tool_base.cpp`), which only sets render settings today |
| Net Inspector highlight | New notify next to its `renderSettings->SetHighlight` calls (`pcb_net_inspector_panel.cpp`) |
| Active layer | `PCB_EDIT_FRAME::SetActiveLayer`, next to `m_appearancePanel->OnLayerChanged()`. The router switches layers through this too |
| Selection (fallback only) | The selection events `PROPERTIES_TOOL` already listens to (`SelectedEvent`, `UnselectedEvent`, `ClearedEvent`, `SelectedItemsModified`) |
| Net class / rules / stackup edits in Board Setup | The frame's setup-changed path, next to `m_netInspectorPanel->OnParentSetupChanged()`, plus `OnBoardNetSettingsChanged` for net class assignment changes |
| Board load / units change | `PCB_EDIT_FRAME::OnBoardLoaded` and the units-change refresh |

The frame gets one entry point (for example
`PCB_EDIT_FRAME::OnNetHighlightChanged()`) that the router and the Net
Inspector call. Code outside the frame does not need to know the panel
exists.

While the panel is hidden, notifications are ignored; it recomputes when
it is shown.

The known gap with this approach is that a highlight source that touches
only render settings and is not listed above would leave the panel stale
until the next notification. The table above lists every
`SetHighlight` caller in pcbnew found during design.

## Wiring the panel into the frame

The panel follows the Net Inspector's pattern:

- `PCB_EDIT_FRAME` owns it and adds it to `m_auimgr` as an `EDA_PANE`
  with caption "Track Widths". Default: docked in the left column with
  Properties and the Grid Angle panel, hidden. Wiring follows the Grid
  Angle panel (commit 1beed591e6): `pcb_edit_frame_track_widths.cpp`,
  `PCB_ACTIONS::showTrackWidthsPanel`, toggle in `BOARD_EDITOR_CONTROL`.
- Visibility is saved in `PCBNEW_SETTINGS::m_AuiPanels` (new
  `show_track_widths`, JSON key `aui.show_track_widths`, default
  `false`) and restored on start.
- A new `PCB_ACTIONS::showTrackWidthsPanel` check action, with a toggle
  handler in `BOARD_EDITOR_CONTROL`, a check condition in the frame's
  condition setup, and an entry in View → Panels next to Net Inspector.
- The caption is translatable and refreshed in `ShowChangedLanguage`.

## Testing

- **Unit tests** (`qa/tests/pcbnew/`) for `ComputeNetTrackWidths` on a
  small test board in `qa/data/pcbnew/`, loaded with
  `KI_TEST::LoadBoard` as `test_zone_filler.cpp`'s
  `ZoneLayerSpecificRules` does:
  - net class track width → that opt on every layer, from "netclass …"
  - diff-pair net → the diff-pair width, not the plain track width
  - custom rule with a layer condition → different opt on inner vs outer
  - a net with no opt → no opt (the panel shows "—")
  - an `insideArea` rule → not applied
  - tuning profile per-layer width, if a test board for it is practical
- **Manual check in the app**:
  - highlight a net with the tool, then use the router (click a pad to
    start, switch layers with a via, finish)
  - select a track with no highlight
  - edit a net class width in Board Setup and confirm the table updates
  - switch units
  - confirm routing on a large board does not feel slower with the panel
    open

## Approaches considered

- **A. Explicit hooks (chosen by the user).** The panel listens to the
  existing highlight signal, and small notifications are added where
  nothing is sent today (router, Net Inspector, layer, selection, setup).
  This is the pattern the Net Inspector and Appearance panel use. It
  updates instantly, costs nothing when idle, and is upstream-friendly.
  Cost: about five files touched, and a missed highlight source leaves the
  panel stale.
- **B. Polling.** While shown, the panel checks the highlighted nets and
  the active layer a few times a second. It catches every highlight source
  without touching tools, but adds up to about 0.2 s of lag, a constant
  small cost, and upstream tends to reject it.
- **Ruled out:**
  - Net Inspector columns: rows are nets, so a per-layer table doesn't
    fit, and it doesn't follow the router.
  - Bottom status bar: it can't hold a table.
  - Python/IPC plugin: plugins can't evaluate DRC rules or dock a panel.
- **Earlier choice: full table vs active layer only.** The user chose the
  full per-layer table over a one-line, active-layer-only value.

## Left to the builder

- Widget choice for the table (`WX_GRID`, `wxDataViewListCtrl`, or a
  `wxGrid`), and exactly how the active row is marked.
- Class, file and method names (suggested:
  `pcbnew/widgets/pcb_track_widths_panel.{h,cpp}`,
  `pcbnew/net_track_widths.{h,cpp}`).
- How the frame learns about selection events (a handler in an existing
  PCB tool, or making the frame's properties refresh call through to the
  panel).
- How "rules changed" is detected cheaply (for example, refresh on every
  setup-changed/board-loaded notification; no rule hashing needed).
- Default pane size.

## Calls made during design (not asked of the user)

- Recommended = the width rule's opt value; min/max shown alongside.
- Several nets: one table if identical, else stacked, at most 8 nets.
- Nothing highlighted: fall back to the selection's single net.
- The temporary track sits outside the board, so rule-area rules never
  apply.
- No hover tracking (see Non-goals).
- Panel docked in the left column with Properties and Grid Angle, hidden
  by default, View ▸ Panels ▸ Track Widths.
- Branch `feature/track-widths-panel` from `custom/10.0`, worktree
  `worktrees/track-widths`, per `kicad-custom/AGENTS.md`.

## Notes from implementation (2026-12-15)

- `EvalRules` layers every matching rule, each overriding only the values it sets, so a custom
  rule with just a min keeps the net class's recommended value (and "From" names the custom
  rule). The panel shows that merged result — it is what DRC and the router use. The
  Default net class always has a track width, so "—" under Recommended is rare; "—" under Max
  is common.
- The narrow pane forced two layout changes: values without unit labels plus one "Widths in
  <units>" line, and "From" shown once under the net class when every layer shares the rule,
  otherwise numbered in the table and named under it.
- More highlight paths needed a notification than the table above lists:
  `BOARD_INSPECTION_TOOL`'s net-code, toggle, net-chain and clear paths (clear signals the
  board before it clears the view) and cross-probing.

