# Track Widths panel Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A dockable PCB-editor panel that shows, for the highlighted net(s), the
recommended / min / max track width and its rule on every copper layer, with the
active layer marked.

**Architecture:** A pure computation (`ComputeNetTrackWidths`: one
`DRC_ENGINE::EvalRules( TRACK_WIDTH_CONSTRAINT … )` per copper layer on a temporary
track) and a pure panel model (which nets to show, grouping, capping, formatting)
are unit-tested. A thin `wxPanel` renders the model as HTML. The frame owns the pane,
which is wired like the Grid Angle panel (1beed591e6). Explicit one-line hooks tell
it when the highlight, selection, active layer, units or rules change.

**Tech Stack:** C++17, wxWidgets (`HTML_WINDOW`), KiCad DRC engine, Boost.Test (qa_pcbnew).

**Spec:** `kicad-custom/docs/plans/2026-12-15-track-widths-panel-design.md`

## Global Constraints

- Branch `feature/track-widths-panel` from `custom/10.0`, in the worktree
  `~/Documents/Project/KiCAD-Mods/worktrees/track-widths`. Build with
  `kicad-custom/scripts/build.sh --target <t>` (no install from a feature branch).
- Never touch `~/opt/kicad-rotgrid`. Install only from the `custom/10.0` checkout
  (`worktrees/custom`).
- Mark every fork-specific line or block in KiCad sources with a
  `// kicad-custom Track Widths panel` comment. CMake list entries carry
  `# kicad-custom Track Widths panel`.
- Read-only feature. No file-format change, nothing written to `.kicad_pcb` or
  `.kicad_pro`; the only new settings are the pane's visibility and height in
  pcbnew's settings JSON.
- Width only: no clearance, gap or via values.
- Panel strings, verbatim:
  - caption "Track Widths"
  - column headers "Layer", "Recommended", "Min", "Max", "From"
  - header labels "Net:" / "Nets:" and "Net class:"
  - hint "Highlight a net to see its track widths."
  - "Design rules unavailable."
  - "…and %d more nets"
  - missing value "—" (U+2014)
- At most 8 nets (`TRACK_WIDTHS_MAX_NETS = 8`).
- The temporary track carries `ROUTER_TRANSIENT` and sits outside
  `BOARD::ComputeBoundingBox( false )`, so area rules never match and no
  area cache is read or written.

## Review Focus

1. **Board swap.** Opening another board, or File ▸ Revert, must move the panel's
   `BOARD_LISTENER` to the new board. A listener left on a deleted board crashes
   on the next highlight. Owned by Task 4: `OnBoardChanged` removes the listener
   from the old board first. Checked in the manual recipe.
2. **Highlight of net 0 or of a net that disappeared** (net deleted, then undo).
   The panel shows the hint, not a row of zeros. Owned by Task 2: test
   `NetZeroAndMissingNetsIgnored`.
3. **Rule file with a syntax error.** `InitEngine` throws in
   `CommonSettingsChanged` and the engine keeps no custom rules. The panel then
   shows the net class values; it must not crash. Owned by Task 1: test
   `NoDrcEngineGivesNothing` covers the null engine, and the error path is a
   manual-recipe step.
4. **Hidden panel.** No rule evaluations may run while the pane is hidden. Showing
   it recomputes. Owned by Task 3: `Recompute` returns early when
   `!IsShownOnScreen()` and sets `m_stale`. Checked by a breakpoint-free
   manual step: the hidden pane shows current data when reopened.
5. **Footprint editor.** The router and `PCB_CONTROL` also run there. The new
   frame hook is a no-op virtual on `PCB_BASE_FRAME`, so the footprint editor is
   untouched. Owned by Task 4: no `dynamic_cast` to `PCB_EDIT_FRAME` in router code.

---

### Task 1: Per-layer width computation and test board

**Files:**
- Create: `pcbnew/track_widths/net_track_widths.h`, `pcbnew/track_widths/net_track_widths.cpp`
- Modify: `pcbnew/CMakeLists.txt` (next to `grid_angle/grid_angle_panel_model.cpp`)
- Create: `qa/data/pcbnew/track_widths/track_widths.kicad_pcb`, `.kicad_pro`, `.kicad_dru`
- Create: `qa/tests/pcbnew/track_widths/test_net_track_widths.cpp`
- Modify: `qa/tests/pcbnew/CMakeLists.txt` (next to `grid_angle/test_grid_angle_panel_model.cpp`)

**Interfaces:**
- Produces:
  ```cpp
  struct NET_LAYER_WIDTH
  {
      PCB_LAYER_ID   m_Layer;
      MINOPTMAX<int> m_Value;
      wxString       m_Source;   // DRC_CONSTRAINT::GetName()
      bool operator==( const NET_LAYER_WIDTH& aOther ) const;  // layer, HasX/X of min/opt/max, source
  };

  /// One entry per enabled copper layer, in stackup order (GetEnabledLayers().CuStack()).
  /// Empty if aBoard is null, has no DRC engine, aNetCode <= 0 or the net is not on the board.
  std::vector<NET_LAYER_WIDTH> ComputeNetTrackWidths( const BOARD* aBoard, int aNetCode );
  ```

- [ ] **Step 1: Make the test board.** Copy `qa/data/pcbnew/issue23339_zone_layer_rules.*`
  (4 copper layers, outline 90,85–130,115) to `qa/data/pcbnew/track_widths/track_widths.*`
  and edit:
  - nets 1 `SIG`, 2 `PWR`, 3 `USB_D+`, 4 `USB_D-`, 5 `RF`, 6 `NOOPT`, each on one
    THT pad (`*.Cu`) in its own footprint, inside the outline;
  - replace the two copper zones with one rule area named `NECK_AREA` on `*.Cu`
    (keepout all "allowed"), polygon 80,75–140,125;
  - `.kicad_pro` `net_settings`: Default track 0.2 / diff-pair width 0.2;
    `Power` track 0.5; `USB` track 0.3 / diff-pair width 0.18;
    assignments `PWR`→Power, `USB_D+`/`USB_D-`→USB;
    `board.design_settings.rules.min_track_width` 0.
  - `.kicad_dru`:
    ```
    (version 1)
    (rule "inner_rf" (layer inner) (condition "A.NetName == 'RF'")
      (constraint track_width (min 0.1mm) (opt 0.15mm)))
    (rule "noopt" (condition "A.NetName == 'NOOPT'")
      (constraint track_width (min 0.25mm)))
    (rule "neck" (condition "A.insideArea('NECK_AREA')")
      (constraint track_width (min 0.08mm) (opt 0.09mm)))
    ```
  Check it loads with
  `kicad-cli pcb drc qa/data/pcbnew/track_widths/track_widths.kicad_pcb -o /tmp/…/drc.rpt`.
  Expected: it exits 0, with no parse error.

- [ ] **Step 2: Write the failing tests** (suite `TrackWidths`; fixture with
  `SETTINGS_MANAGER m_settingsManager; std::unique_ptr<BOARD> m_board;`, loaded with
  `KI_TEST::LoadBoard( m_settingsManager, "track_widths/track_widths", m_board )`;
  a helper `widths( "NAME" )` calls `ComputeNetTrackWidths( m_board.get(),
  m_board->FindNet( "NAME" )->GetNetCode() )`):
  - `NetClassWidthOnEveryLayer`: `PWR` → 4 rows, layers `F_Cu, In1_Cu, In2_Cu, B_Cu`
    in that order; every row `HasOpt()` and `Opt() == mmToIU( 0.5 )`; source contains `"Power"`.
  - `DiffPairNetGetsDiffPairWidth`: `USB_D+` → `F_Cu` row `Opt() == mmToIU( 0.18 )`,
    source contains `"diff pair"`.
  - `LayerRuleOnInnerLayersOnly`: `RF` → `F_Cu` and `B_Cu` `Opt() == mmToIU( 0.2 )`;
    `In1_Cu` and `In2_Cu` `Opt() == mmToIU( 0.15 )`, `Min() == mmToIU( 0.1 )`, source contains `"inner_rf"`.
  - `RuleWithoutOptHasNoOpt`: `NOOPT` → every row `!HasOpt()`, `HasMin()`, `Min() == mmToIU( 0.25 )`.
  - `RuleAreaRulesDoNotApply`: `SIG` → every row `Opt() == mmToIU( 0.2 )` (not 0.09).
  - `UnknownNetGivesNothing`: net codes `0`, `-1` and `9999` → empty.
  - `NoDrcEngineGivesNothing`: a default-constructed `BOARD` with no engine → empty for net 1.
  - `RepeatableAndDoesNotTouchBoard`: two calls on `RF` give equal vectors, and
    `m_board->Tracks().size()` is unchanged.

- [ ] **Step 3: Run them and watch them fail.**
  Run: `kicad-custom/scripts/build.sh --target qa_pcbnew`.
  Expected: compile error, because `net_track_widths.h` does not exist yet.

- [ ] **Step 4: Implement `ComputeNetTrackWidths` in `pcbnew/track_widths/net_track_widths.cpp`.**
  - Use a stack `PCB_TRACK` parented to `const_cast<BOARD*>( aBoard )`, with
    `SetNetCode`, `SetFlags( ROUTER_TRANSIENT )`, and start = end =
    `ComputeBoundingBox( false ).GetOrigin() - VECTOR2I( mmToIU( 10 ), mmToIU( 10 ) )`.
  - For each layer: `SetLayer( layer )`, then
    `m_DRCEngine->EvalRules( TRACK_WIDTH_CONSTRAINT, &track, nullptr, layer )`.

- [ ] **Step 5: Run the tests and watch them pass.**
  Run: `build/qa/tests/pcbnew/qa_pcbnew -t 'TrackWidths/*'`.
  Expected: `*** No errors detected`.
  If `DiffPairNetGetsDiffPairWidth` fails, the spec's claim about diff pairs is wrong:
  stop and report rather than special-casing.

- [ ] **Step 6: Commit** `track-widths 1/4: per-layer width computation and test board`.

### Task 2: Panel model

**Files:**
- Create: `pcbnew/track_widths/track_widths_panel_model.h`, `.cpp`
- Modify: `pcbnew/CMakeLists.txt`, `qa/tests/pcbnew/CMakeLists.txt`
- Create: `qa/tests/pcbnew/track_widths/test_track_widths_panel_model.cpp`

**Interfaces:**
- Consumes: `NET_LAYER_WIDTH`, `ComputeNetTrackWidths` (Task 1).
- Produces:
  ```cpp
  static constexpr size_t TRACK_WIDTHS_MAX_NETS = 8;

  /// Highlighted nets (> 0, ascending) when aHighlightOn and any exist; else the single
  /// net (> 0) of the selection if there is exactly one; else none.
  std::vector<int> TrackWidthsPanelNets( bool aHighlightOn, const std::set<int>& aHighlighted,
                                         const std::set<int>& aSelectionNets );

  struct TRACK_WIDTHS_NET
  {
      wxString                     m_NetName;    // UnescapeString( GetNetname() )
      wxString                     m_NetClass;   // GetNetClass()->GetHumanReadableName()
      std::vector<NET_LAYER_WIDTH> m_Rows;
  };

  /// The first TRACK_WIDTHS_MAX_NETS of aNetCodes that exist on the board and have rows.
  std::vector<TRACK_WIDTHS_NET> CollectTrackWidthsNets( const BOARD* aBoard,
                                                        const std::vector<int>& aNetCodes );

  struct TRACK_WIDTHS_ROW
  {
      wxString m_Layer, m_Recommended, m_Min, m_Max, m_Source;
      bool     m_Active = false;
  };

  struct TRACK_WIDTHS_SECTION
  {
      wxString                      m_Nets;      // names joined with ", "
      wxString                      m_NetClass;  // distinct classes joined with ", "
      std::vector<TRACK_WIDTHS_ROW> m_Rows;
  };

  struct TRACK_WIDTHS_VIEW
  {
      std::vector<TRACK_WIDTHS_SECTION> m_Sections;
      int                               m_MoreNets = 0;  // aTotalNets - aNets.size(), >= 0
  };

  /// Nets with identical m_Rows share one section (first-appearance order). "—" for
  /// a missing min/opt/max. A row is active when its layer is aActiveLayer.
  TRACK_WIDTHS_VIEW BuildTrackWidthsView( const std::vector<TRACK_WIDTHS_NET>& aNets,
                                          size_t aTotalNets, PCB_LAYER_ID aActiveLayer,
                                          const std::function<wxString( PCB_LAYER_ID )>& aLayerName,
                                          const std::function<wxString( int )>& aFormat );
  ```

- [ ] **Step 1: Write the failing tests** (suite `TrackWidthsPanelModel`; the view tests
  build `TRACK_WIDTHS_NET`s by hand, with layer name = `LSET::Name( layer )` and
  format = `wxString::Format( "%d", v )`):
  - `HighlightWins`: `( true, {3, 4}, {7} )` → `{3, 4}`.
  - `HighlightOffFallsBackToSelection`: `( false, {3}, {7} )` → `{7}`.
  - `SelectionWithTwoNetsShowsNothing`: `( false, {}, {7, 8} )` → `{}`.
  - `NetZeroAndMissingNetsIgnored`: `( true, {0}, {} )` → `{}`; `( true, {0}, {5} )` → `{5}`;
    and `CollectTrackWidthsNets( board, { 9999 } )` is empty (board from Task 1).
  - `CollectNamesAndClasses`: on the Task 1 board, `{ PWR, 9999, USB_D+ }` → 2 entries
    `"PWR"`/`"Power"` and `"USB_D+"`/`"USB"`, each with 4 rows.
  - `CollectCapsAtEight`: 10 valid net codes (repeat the board's 6) → `size() == 8`.
  - `IdenticalNetsMerge`: two nets with equal rows → 1 section, `m_Nets == "USB_D+, USB_D-"`,
    `m_NetClass == "USB"`.
  - `DifferentNetsStack`: different rows → 2 sections in input order.
  - `MoreNetsCount`: 8 nets with `aTotalNets = 11` → `m_MoreNets == 3`.
  - `MissingValuesShowDash`: a row with only min 250 → `m_Recommended == "—"`,
    `m_Max == "—"`, `m_Min == "250"`.
  - `ActiveLayerMarked`: active `In1_Cu` → exactly one active row, layer `"In1.Cu"`;
    active `F_SilkS` → none.

- [ ] **Step 2: Run them and watch them fail.**
  Run: `kicad-custom/scripts/build.sh --target qa_pcbnew`.
  Expected: compile error, because the header does not exist yet.

- [ ] **Step 3: Implement the three functions** in
  `pcbnew/track_widths/track_widths_panel_model.cpp`.

- [ ] **Step 4: Run the tests and watch them pass.**
  Run: `build/qa/tests/pcbnew/qa_pcbnew -t 'TrackWidthsPanelModel/*' -t 'TrackWidths/*'`.
  Expected: no errors.

- [ ] **Step 5: Commit** `track-widths 2/4: panel model`.

### Task 3: The panel and its pane

**Files:**
- Create: `pcbnew/widgets/track_widths_panel.h`, `.cpp`
- Create: `pcbnew/pcb_edit_frame_track_widths.cpp`
- Modify:
  - `pcbnew/pcb_edit_frame.h`, `pcbnew/pcb_edit_frame.cpp`
  - `pcbnew/pcbnew_settings.h`, `pcbnew/pcbnew_settings.cpp`
  - `pcbnew/tools/pcb_actions.h`, `pcbnew/tools/pcb_actions.cpp`
  - `pcbnew/tools/board_editor_control.h`, `pcbnew/tools/board_editor_control.cpp`
  - `pcbnew/menubar_pcb_editor.cpp`
  - `pcbnew/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 2's functions and types.
- Produces:
  ```cpp
  class TRACK_WIDTHS_PANEL : public wxPanel, public BOARD_LISTENER
  {
  public:
      TRACK_WIDTHS_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame );
      ~TRACK_WIDTHS_PANEL() override;         // removes itself from m_board's listeners

      void OnBoardChanged();       // Task 4: move the listener to GetBoard(), then Recompute()
      void Recompute();            // re-resolve nets and re-evaluate rules, then Redisplay()
      void OnNetsMayHaveChanged(); // re-resolve nets; Recompute() only if they differ from m_netCodes
      void Redisplay();            // rebuild the view from m_nets (active layer, units); no rule evaluation
  };
  // PCB_EDIT_FRAME
  static const wxString TrackWidthsPanelName() { return wxT( "TrackWidths" ); }
  void ToggleTrackWidthsPanel();
  bool TrackWidthsPanelShown();
  // PCB_ACTIONS
  static TOOL_ACTION showTrackWidthsPanel;   // "pcbnew.Control.showTrackWidthsPanel"
  ```

- [ ] **Step 1: Write `TRACK_WIDTHS_PANEL`.**
  - It holds one `HTML_WINDOW` filling the panel.
  - `Recompute` and `OnNetsMayHaveChanged` return early when `!IsShownOnScreen()`
    and set `m_stale = true`.
  - Nets come from
    `m_frame->GetCanvas()->GetView()->GetPainter()->GetSettings()`
    (`IsHighlightEnabled()`, `GetHighlightNetCodes()`) and the net codes of the
    selection's `BOARD_CONNECTED_ITEM`s (`m_frame->GetCurrentSelection()`), passed
    through `TrackWidthsPanelNets`.
  - Formatting: layer names via `GetBoard()->GetLayerName`, values via
    `m_frame->MessageTextFromValue( v )`.
  - HTML:
    - a header line ("Net:"/"Nets:" plus the names, then "Net class:" plus the
      class) per section, followed by a `<table>` with the five columns;
    - the active row gets "▶ " before the layer name and is `<b>`;
    - after the last section, "…and %d more nets" when `m_MoreNets > 0`;
    - the hint, or "Design rules unavailable." when the board has no DRC engine.
  - `BOARD_LISTENER` overrides:
    - `OnBoardHighlightNetChanged` calls `OnNetsMayHaveChanged()`;
    - `OnBoardNetSettingsChanged` calls `Recompute()`.

- [ ] **Step 2: Wire the pane** exactly as the Grid Angle panel does (see the
  1beed591e6 diff):
  - construct `m_trackWidthsPanel` after `m_gridAnglePanel`;
  - `AddPane` with `.Left().Layer( 5 ).Position( 2 )`, caption "Track Widths",
    `MinSize( 240, 120 )`, `BestSize( 300, 220 )`, hidden;
  - restore `show_track_widths_panel` and `track_widths_panel_height` (new
    `PARAM`s `aui.show_track_widths_panel` = false, `aui.track_widths_panel_height` = -1);
  - save both in `SaveSettings`;
  - caption in `ShowChangedLanguage`;
  - CHECK condition in `setupUIConditions`;
  - the action (FriendlyName "Track Widths", Tooltip "Show or hide the track widths
    panel", `TOOLBAR_STATE::TOGGLE`, icon `BITMAPS::width_track`);
  - `BOARD_EDITOR_CONTROL::ToggleTrackWidthsPanel` and its `Go`;
  - View ▸ Panels entry after `showGridAnglePanel`.
  - `ToggleTrackWidthsPanel` mirrors `ToggleGridAnglePanel` and calls `Recompute()`
    after showing.

- [ ] **Step 3: Build.**
  Run: `kicad-custom/scripts/build.sh --target pcbnew_kiface`.
  Expected: it builds.

- [ ] **Step 4: Smoke test.**
  Run `kicad-custom/scripts/kicad-custom --build-tree pcbnew qa/data/pcbnew/track_widths/track_widths.kicad_pcb`
  (with `KICAD_CONFIG_HOME` set to a scratch folder) and check:
  - View ▸ Panels ▸ Track Widths shows the pane with the hint;
  - highlighting `PWR` with the ` key shows 4 rows at 0.5 mm, from netclass 'Power';
  - the pane stays open after a restart.

- [ ] **Step 5: Commit** `track-widths 3/4: Track Widths panel`.

### Task 4: Keep it up to date

**Files:**
- Modify: `include/pcb_base_frame.h` (next to `OnGridFrameChanged`)
- Modify: `pcbnew/pcb_edit_frame.h`, `pcbnew/pcb_edit_frame.cpp`, `pcbnew/pcb_edit_frame_track_widths.cpp`
- Modify: `pcbnew/router/pns_tool_base.cpp` (end of `TOOL_BASE::highlightNets`)
- Modify: `pcbnew/widgets/pcb_net_inspector_panel.cpp` (after the `SetHighlight` calls at about lines 1340 and 1742–1761)
- Modify: `pcbnew/tools/pcb_control.cpp` (`PCB_CONTROL::UpdateMessagePanel`)

**Interfaces:**
- Consumes: `TRACK_WIDTHS_PANEL::{OnBoardChanged, Recompute, OnNetsMayHaveChanged, Redisplay}` (Task 3).
- Produces: `virtual void PCB_BASE_FRAME::OnHighlightOrSelectionChanged() {}`.
  `PCB_EDIT_FRAME` overrides it to call `m_trackWidthsPanel->OnNetsMayHaveChanged()`.

- [ ] **Step 1: Add the hooks.**

  | Where | Call |
  |---|---|
  | `TOOL_BASE::highlightNets`, last line | `frame()->OnHighlightOrSelectionChanged();` |
  | net inspector, after each highlight change | `m_frame->OnHighlightOrSelectionChanged();` |
  | `PCB_CONTROL::UpdateMessagePanel`, at the top | `m_frame->OnHighlightOrSelectionChanged();` |
  | `PCB_EDIT_FRAME::SetActiveLayer`, next to `m_appearancePanel->OnLayerChanged()` | `m_trackWidthsPanel->Redisplay()` |
  | new `PCB_EDIT_FRAME::unitsChangeRefresh()` override: base, then | `Redisplay()` |
  | `PCB_EDIT_FRAME::CommonSettingsChanged`, after the `InitEngine` try/catch | `Recompute()` |
  | `PCB_EDIT_FRAME::OnBoardLoaded`, next to `m_netInspectorPanel->OnBoardChanged()` | `OnBoardChanged()` |

  Every frame-side call is guarded with `if( m_trackWidthsPanel )`.

- [ ] **Step 2: Build and run the tests.**
  Run: `kicad-custom/scripts/build.sh --target pcbnew_kiface && kicad-custom/scripts/build.sh --target qa_pcbnew && build/qa/tests/pcbnew/qa_pcbnew -t 'TrackWidths*'`.
  Expected: it builds and the tests pass.

- [ ] **Step 3: Manual recipe on the test board** (written into
  `kicad-custom/docs/manual-test.md` in Task 5):
  - router: click the `USB_D+` pad → the table shows 0.18 mm; switch to In1.Cu with V → the ▶ moves; Esc → the hint;
  - select the `RF` pad with nothing highlighted → inner rows read 0.15 mm;
  - Board Setup: change Power to 0.6 mm and press OK → the table updates;
  - switch units with Ctrl+U → the values reformat;
  - open another board → no crash, and the panel follows it;
  - close the pane, highlight `PWR`, reopen → `PWR` is shown.

- [ ] **Step 4: Commit** `track-widths 4/4: keep the panel up to date`.

### Task 5: Verify, document, install, push

- [ ] **Step 1: Run the suites.**
  Run `kicad-custom/scripts/build.sh --no-install --tests`, which runs the router,
  DRC, rotated-grid and identity tests, then
  `build/qa/tests/pcbnew/qa_pcbnew -t 'TrackWidths*:GridAnglePanelModel'`.
  Expected: all pass, with the same failures (if any) as the baseline at `custom/10.0`.
- [ ] **Step 2: Fresh-eyes review.** Review the whole branch diff
  (`custom/10.0..feature/track-widths-panel`), then apply the fixes in a commit.
- [ ] **Step 3: Docs.**
  - `kicad-custom/AGENTS.md`: a "Feature 8b, Track Widths panel" status entry
    (code, tests, limits: no hover, no rule areas);
  - `kicad-custom/docs/manual-test.md`: the Task 4 recipe;
  - `kicad-custom/docs/roadmap.md`: one line.

  Commit.
- [ ] **Step 4: Install.**
  - Fast-forward `custom/10.0` (`git -C worktrees/custom merge --ff-only feature/track-widths-panel`).
  - Run `worktrees/custom/kicad-custom/scripts/build.sh --check-only`. If
    kicad-custom is running, stop and ask.
  - Run `worktrees/custom/kicad-custom/scripts/build.sh`.
  - Check that `~/opt/kicad-custom/bin/kicad-cli version` prints the new sha with `-custom`.
- [ ] **Step 5: Push.** Push `feature/track-widths-panel` and `custom/10.0` to `origin`.
