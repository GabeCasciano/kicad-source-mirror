# Grid Angle Panel Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A docked Grid Angle panel in the PCB Editor, under Properties, with saved entries
(name, angle, grid origin) applied in one click, an angle field, Align to footprint, Save
current, Delete and Reset angle.

**Architecture:** The entries live in the project file next to the rotated grid's angle
(kicommon: a struct, JSON helpers, a param). A UI-free model in pcbnew owns the list logic
(built-in Board axes row, save, rename, delete, match) and is unit tested. `PCB_CONTROL` gets
one public entry point that sets angle and origin together; every path that changes the
angle or origin calls a new frame hook, which the panel uses to stay in step.

**Tech Stack:** C++17, wxWidgets 3.2 (wxListCtrl), KiCad JSON_SETTINGS params, Boost.Test.

**Spec:** `kicad-custom/docs/plans/2026-12-10-grid-angle-panel-design.md`

## Global Constraints

- Checkout `~/Documents/Project/KiCAD-Mods/worktrees/grid-angle`, branch
  `feature/grid-angle-panel`. Never install, never touch `custom/10.0`. Push after each task.
- Build through the shared wrapper, from the checkout root:
  `../nice-build.sh kicad-custom/scripts/build.sh --target <target>` (first run configures
  `build/`; the ccache is shared, it is still long). Run tests with
  `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/<common|pcbnew>/qa_<common|pcbnew> -t '<suites>'`.
- A project with no saved entry must be written exactly as today: no `rotated_grid.presets`
  key. Once the key exists it is written as a whole (a deleted entry is gone from the file).
- JSON: `"rotated_grid": { "presets": [ { "name": "Left arm", "angle_deg": 21.0,
  "origin_mm": [102.5, 48.0] } ] }`. Angles normalised to (−180°, 180°]; origins in mm in the
  file, board IU (nm) in memory.
- Angle text accepted as the existing Grid Angle dialog accepts it: `°` removed, trimmed, C or
  locale number, finite, |x| ≤ 3600.
- Built-in first row "Board axes": 0°, origin (0, 0); never saved, renamed or deleted.
- Edits to the entry list mark the board modified with `GetScreen()->SetContentModified()` +
  `UpdateTitle()`, not `OnModify()` (as the PDN panel's setup edits do).
- Panel: name `GridAngle`, caption "Grid Angle", docked `Left().Layer( 5 ).Position( 1 )`
  (under Properties), hidden by default; settings `aui.show_grid_angle_panel` (false) and
  `aui.grid_angle_panel_height` (-1).
- Every fork change carries a `kicad-custom` comment, as elsewhere in the fork.
- Commit messages start `grid-angle: ` and end with the two attribution lines:
  `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>` and
  `Claude-Session: https://claude.ai/code/session_01TnYqLX8y27asuhsSk8scYi`.

## Review Focus

1. **Undo/redo of an origin change, switching boards, or changing units**: the Now line and
   the ▶ marker follow at once. Pinned by Task 3's hook call sites and Task 4's manual
   recipe steps 6–8.
2. **Opening the panel or loading a board never applies an entry** (refilling the list must
   not fire the "clicked" handler). Pinned by Task 4's `m_syncing` guard and recipe step 2.
3. **Deleting the marked or selected entry**: the list updates, the grid does not move, no
   stale row index is used. Pinned by `DeleteKeepsOtherRowsAndShiftsMatch` (Task 2) and
   recipe step 5.
4. **Renaming to blank or whitespace** keeps the old name. Pinned by
   `RenameRejectsBuiltInAndBlank` (Task 2).
5. **A hand-edited file with junk entries** (wrong types, missing origin, huge angle) loads
   the good entries and skips the rest. Pinned by `GridAnglePresetsMalformedEntrySkipped`
   (Task 1).

---

### Task 1: Entries in the project file

**Files:**
- Create: `include/project/grid_angle_presets.h`, `common/project/grid_angle_presets.cpp`
- Modify: `include/project/project_file.h` (member next to `m_GridRotationDeg`, ~line 265),
  `common/project/project_file.cpp` (param class next to `PARAM_GRID_ROTATION`, ~line 50;
  register after it, ~line 321), `common/CMakeLists.txt` (add the .cpp beside
  `project/pdn_settings.cpp`)
- Test: create `qa/tests/common/test_grid_angle_presets.cpp` (add to
  `qa/tests/common/CMakeLists.txt`); extend `qa/tests/common/test_project_file.cpp`

**Interfaces:**
- Produces (all `KICOMMON_API`, header `project/grid_angle_presets.h`):
  - `struct GRID_ANGLE_PRESET { wxString m_Name; double m_AngleDeg = 0.0; VECTOR2I m_Origin; };`
  - `double NormalizeGridAngleDeg( double aDeg );` — (−180, 180], via `EDA_ANGLE::Normalize180()`
  - `wxString FormatGridAngle( double aDeg );` — normalised, `%g` + `°`
  - `std::optional<double> ParseGridAngle( const wxString& aText );`
  - `nlohmann::json GridAnglePresetsToJson( const std::vector<GRID_ANGLE_PRESET>& aPresets );`
  - `std::vector<GRID_ANGLE_PRESET> GridAnglePresetsFromJson( const nlohmann::json& aJson );`
  - `PROJECT_FILE::m_GridAnglePresets` (`std::vector<GRID_ANGLE_PRESET>`)

- [ ] **Step 1: Write the failing helper tests** (suite `GridAnglePresets`, new file)

```cpp
BOOST_AUTO_TEST_CASE( NormaliseAndFormat )
{
    BOOST_CHECK_CLOSE( NormalizeGridAngleDeg( 200.0 ), -160.0, 1e-9 );
    BOOST_CHECK_CLOSE( NormalizeGridAngleDeg( -180.0 ), 180.0, 1e-9 );
    BOOST_CHECK_CLOSE( NormalizeGridAngleDeg( 381.0 ), 21.0, 1e-9 );
    BOOST_CHECK_EQUAL( FormatGridAngle( 21.0 ), wxString::FromUTF8( "21°" ) );
    BOOST_CHECK_EQUAL( FormatGridAngle( -21.5 ), wxString::FromUTF8( "-21.5°" ) );
    BOOST_CHECK_EQUAL( FormatGridAngle( 339.0 ), wxString::FromUTF8( "-21°" ) );
}

BOOST_AUTO_TEST_CASE( ParseAcceptsWhatTheDialogAccepts )
{
    BOOST_CHECK_CLOSE( *ParseGridAngle( wxS( "21" ) ), 21.0, 1e-9 );
    BOOST_CHECK_CLOSE( *ParseGridAngle( wxString::FromUTF8( " -21° " ) ), -21.0, 1e-9 );
    BOOST_CHECK_CLOSE( *ParseGridAngle( wxS( "21.5" ) ), 21.5, 1e-9 );
    BOOST_CHECK( !ParseGridAngle( wxS( "abc" ) ) );
    BOOST_CHECK( !ParseGridAngle( wxS( "" ) ) );
    BOOST_CHECK( !ParseGridAngle( wxS( "inf" ) ) );
    BOOST_CHECK( !ParseGridAngle( wxS( "nan" ) ) );
    BOOST_CHECK( !ParseGridAngle( wxS( "4000" ) ) );
}

BOOST_AUTO_TEST_CASE( JsonRoundTripInMm )
{
    std::vector<GRID_ANGLE_PRESET> in = {
        { wxS( "Left arm" ), 21.0, VECTOR2I( pcbIUScale.mmToIU( 102.5 ), pcbIUScale.mmToIU( 48.0 ) ) } };
    nlohmann::json j = GridAnglePresetsToJson( in );
    BOOST_CHECK_EQUAL( j[0]["name"].get<std::string>(), "Left arm" );
    BOOST_CHECK_CLOSE( j[0]["origin_mm"][0].get<double>(), 102.5, 1e-9 );
    std::vector<GRID_ANGLE_PRESET> out = GridAnglePresetsFromJson( j );
    BOOST_REQUIRE_EQUAL( out.size(), 1 );
    BOOST_CHECK_EQUAL( out[0].m_Origin, in[0].m_Origin );
    BOOST_CHECK_EQUAL( GridAnglePresetsToJson( {} ), nlohmann::json::array() );
}
```

- [ ] **Step 2: Write the failing project-file tests** (suite `ProjectFile`, after
  `RotatedGridAngleZeroAddsNoKey`, same temp-dir style)

  - `GridAnglePresetsRoundTrip`: file with `"rotated_grid": { "angle_deg": 21.0, "presets":
    [ {"name":"Left arm","angle_deg":21.0,"origin_mm":[102.5,48.0]},
    {"name":"Wrap","angle_deg":200.0,"origin_mm":[0,0]} ] }` → loads 2 entries, entry 0 origin
    `(mmToIU(102.5), mmToIU(48.0))`, entry 1 angle −160; push a third entry, `SaveProject()`;
    the JSON has 3 presets and still `angle_deg` 21; a reload has 3.
  - `GridAnglePresetsAbsentAddsNoKey`: plain `{ "meta": … }` project, `SaveProject()` → no
    `rotated_grid` key.
  - `GridAnglePresetsDeletedStayDeleted`: 2 entries, erase entry 0, save, reload → 1 entry
    named as the old entry 1; erase it too, save → `rotated_grid.presets` is `[]`.
  - `GridAnglePresetsMalformedEntrySkipped`: presets
    `[ 5, {"name":"ok","angle_deg":21,"origin_mm":[1,2]}, {"angle_deg":"x","origin_mm":[1,2]},
    {"angle_deg":21,"origin_mm":[1]}, {"angle_deg":1e9,"origin_mm":[1,2]},
    {"angle_deg":-21,"origin_mm":[3,4]} ]` → 2 entries: "ok" and one named `-21°` (missing
    name → `FormatGridAngle`).

- [ ] **Step 3: Run them to verify they fail**

Run: `../nice-build.sh kicad-custom/scripts/build.sh --target qa_common`
Expected: compile errors (`grid_angle_presets.h` not found).

- [ ] **Step 4: Implement the header, helpers and `PARAM_GRID_ANGLE_PRESETS`**

  - `ParseGridAngle`: exactly the parsing now inside `PCB_CONTROL::GridSetAngle`
    (`pcbnew/tools/pcb_control.cpp:844-870`) moved here.
  - `GridAnglePresetsFromJson`: a non-array is `{}`; an entry is kept only if it is an object,
    `angle_deg` is a finite number with |x| ≤ 3600, and `origin_mm` is an array of 2 numbers;
    origin via `KiROUND( pcbIUScale.mmToIU( v ) )`; angle normalised; a non-string or blank name
    becomes `FormatGridAngle( angle )`.
  - `PARAM_GRID_ANGLE_PRESETS : PARAM_LAMBDA<nlohmann::json>` at `"rotated_grid.presets"`,
    default `nlohmann::json::array()`; `Store()` returns early when the vector is empty and
    `!aSettings->Contains( GetJsonPath() )` (as `PARAM_GRID_ROTATION::Store`).

- [ ] **Step 5: Run the tests to verify they pass**

Run: `../nice-build.sh kicad-custom/scripts/build.sh --target qa_common && KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/common/qa_common -t 'GridAnglePresets:ProjectFile'`
Expected: `*** No errors detected`.

- [ ] **Step 6: Commit and push**

```bash
git add include/project/grid_angle_presets.h common/project/grid_angle_presets.cpp \
        include/project/project_file.h common/project/project_file.cpp common/CMakeLists.txt \
        qa/tests/common/test_grid_angle_presets.cpp qa/tests/common/CMakeLists.txt \
        qa/tests/common/test_project_file.cpp
git commit -m "grid-angle: saved grid angles in the project file"   # + attribution lines
git push
```

---

### Task 2: Entry-list model

**Files:**
- Create: `pcbnew/grid_angle/grid_angle_panel_model.h`, `pcbnew/grid_angle/grid_angle_panel_model.cpp`
- Modify: `pcbnew/CMakeLists.txt` (beside `pdn/pdn_panel_model.cpp`)
- Test: create `qa/tests/pcbnew/grid_angle/test_grid_angle_panel_model.cpp` (add to
  `qa/tests/pcbnew/CMakeLists.txt` beside the `pdn/` tests)

**Interfaces:**
- Consumes: `GRID_ANGLE_PRESET`, `NormalizeGridAngleDeg`, `FormatGridAngle` (Task 1).
- Produces:

```cpp
class GRID_ANGLE_PANEL_MODEL
{
public:
    explicit GRID_ANGLE_PANEL_MODEL( std::function<std::vector<GRID_ANGLE_PRESET>&()> aPresets );

    int               RowCount() const;                 // 1 (Board axes) + entries
    GRID_ANGLE_PRESET Row( int aRow ) const;            // row 0 = { _( "Board axes" ), 0.0, {0,0} }
    static bool       IsBuiltIn( int aRow ) { return aRow == 0; }

    int  SaveCurrent( double aAngleDeg, const VECTOR2I& aOrigin ); // row of the match, or of the new entry
    bool Rename( int aRow, const wxString& aName );                // trimmed; false: row 0, bad row, blank
    bool Delete( int aRow );                                       // false: row 0, bad row
    int  MatchRow( double aAngleDeg, const VECTOR2I& aOrigin ) const; // first match, -1 if none
};
```

  Match = normalised angles within 1e-6° and equal origins. Row *n* ≥ 1 is entry *n − 1*.

- [ ] **Step 1: Write the failing tests** (suite `GridAnglePanelModel`; a local
  `std::vector<GRID_ANGLE_PRESET> presets` and `GRID_ANGLE_PANEL_MODEL model( [&]() -> auto& { return presets; } )`;
  `A = VECTOR2I( 102500000, 48000000 )`, `B = VECTOR2I( 157500000, 48000000 )`)

  - `BuiltInRowIsBoardAxes`: `RowCount() == 1`; `Row(0)` is "Board axes", 0°, (0,0);
    `IsBuiltIn(0)`, `!IsBuiltIn(1)`.
  - `SaveCurrentNamesByAngle`: `SaveCurrent( 21.0, A ) == 1`; `presets.size() == 1`;
    `Row(1).m_Name == "21°"`; `SaveCurrent( 200.0, B ) == 2` and `Row(2).m_AngleDeg == -160`.
  - `SaveDuplicateReturnsExistingRow`: `SaveCurrent( 21.0, A )` twice → both 1, size 1;
    `SaveCurrent( 0.0, {0,0} ) == 0`, size unchanged; `SaveCurrent( 381.0, A ) == 1`.
  - `RenameRejectsBuiltInAndBlank`: after one save, `Rename( 1, "  Left arm " )` → true and
    name "Left arm"; `Rename( 1, "   " )` → false, name still "Left arm"; `Rename( 0, "x" )`,
    `Rename( 5, "x" )` → false.
  - `DeleteKeepsOtherRowsAndShiftsMatch`: save 21@A, −21@B; `Delete( 0 )`, `Delete( 3 )` →
    false; `Delete( 1 )` → true, `RowCount() == 2`, `MatchRow( -21.0, B ) == 1`,
    `MatchRow( 21.0, A ) == -1`.
  - `MatchRowNormalises`: save 21@A, −21@B; `MatchRow( 21.0, A ) == 1`; `MatchRow( 339.0, B ) == 2`;
    `MatchRow( 21.0, B ) == -1`; `MatchRow( 0.0, {0,0} ) == 0`; `MatchRow( 21.0000001, A ) == 1`.

- [ ] **Step 2: Run to verify they fail**

Run: `../nice-build.sh kicad-custom/scripts/build.sh --target qa_pcbnew`
Expected: compile error (`grid_angle_panel_model.h` not found).

- [ ] **Step 3: Implement `GRID_ANGLE_PANEL_MODEL`** in the two new files.

- [ ] **Step 4: Run to verify they pass**

Run: `../nice-build.sh kicad-custom/scripts/build.sh --target qa_pcbnew && KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t GridAnglePanelModel`
Expected: `*** No errors detected`.

- [ ] **Step 5: Commit and push** — `grid-angle: entry-list model`

---

### Task 3: One call for angle + origin, and a change hook

**Files:**
- Modify: `pcbnew/tools/pcb_control.h` (~line 100), `pcbnew/tools/pcb_control.cpp`
  (`DoSetGridOrigin` ~762, `DoSetGridRotation`, `GridSetAngle` ~844,
  `GridAlignToFootprint` ~874), `include/pcb_base_frame.h`,
  `pcbnew/pcb_base_edit_frame.cpp` (`SetBoard` ~223, `unitsChangeRefresh` ~246),
  `pcbnew/pcbnew_config.cpp` (`LoadProjectSettings`, after the `SetGridRotation` at ~112)

**Interfaces:**
- Consumes: `ParseGridAngle` (Task 1).
- Produces:
  - `void PCB_CONTROL::ApplyGridFrame( const EDA_ANGLE& aAngle, const VECTOR2I& aOrigin );`
    (public) — `SaveCopyInUndoList( m_gridOrigin.get(), UNDO_REDO::GRIDORIGIN )`, then
    `DoSetGridOrigin`, then `DoSetGridRotation`: the body `GridAlignToFootprint` has today,
    which now calls it.
  - `virtual void PCB_BASE_FRAME::OnGridFrameChanged() {}` — called at the end of
    `DoSetGridOrigin` and `DoSetGridRotation` (so the menu, align, undo/redo of the origin and
    the panel all reach it), at the end of `PCB_BASE_EDIT_FRAME::SetBoard`'s origin setup, in
    `PCB_BASE_EDIT_FRAME::unitsChangeRefresh`, and in `LoadProjectSettings` after the angle
    is applied.

- [ ] **Step 1: Make `GridSetAngle` use `ParseGridAngle`** (same error message on `nullopt`)
  and `GridAlignToFootprint` use `ApplyGridFrame`; add the hook and its call sites.

- [ ] **Step 2: Build and run the existing rotated-grid and router suites** — nothing in
  them may change (this task adds no behaviour without a panel listening).

Run: `../nice-build.sh kicad-custom/scripts/build.sh --target pcbnew_kiface && ../nice-build.sh kicad-custom/scripts/build.sh --target qa_pcbnew && KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t 'PNS*:Pns*:GridAnglePanelModel'`
Expected: `*** No errors detected`.

- [ ] **Step 3: Commit and push** — `grid-angle: ApplyGridFrame and OnGridFrameChanged`

---

### Task 4: The panel, its pane, action, setting and docs

**Files:**
- Create: `pcbnew/widgets/grid_angle_panel.h`, `pcbnew/widgets/grid_angle_panel.cpp`,
  `pcbnew/pcb_edit_frame_grid_angle.cpp` (toggle / shown / hook override, like
  `pcb_edit_frame_pdn.cpp`)
- Modify: `pcbnew/CMakeLists.txt`; `pcbnew/pcb_edit_frame.h` (forward decl, pane name,
  toggle/shown/getter, member, `OnGridFrameChanged()` override);
  `pcbnew/pcb_edit_frame.cpp` (create beside `m_pdnPanel` ~311, `AddPane` after the IR Drop
  pane ~433, show after `RestoreAuiLayout` ~450, height restore ~486, condition ~1247, save
  state ~1842, caption ~2131); `pcbnew/pcbnew_settings.{h,cpp}` (two settings beside
  `pdn_panel_*`); `pcbnew/tools/pcb_actions.{h,cpp}` (beside `showPdnPanel`);
  `pcbnew/tools/board_editor_control.{h,cpp}` (beside `TogglePdnPanel`, and its `Go()`);
  `pcbnew/menubar_pcb_editor.cpp` (View ▸ Panels, after `showPdnPanel`, ~224);
  `kicad-custom/docs/manual-test.md`, `kicad-custom/AGENTS.md`, `kicad-custom/docs/roadmap.md`
- Test: `qa/tests/pcbnew/grid_angle/test_grid_angle_panel_model.cpp` (settings case)

**Interfaces:**
- Consumes: `GRID_ANGLE_PANEL_MODEL` (Task 2), `PCB_CONTROL::ApplyGridFrame`,
  `PCB_CONTROL::DoSetGridRotation`, `OnGridFrameChanged` (Task 3),
  `PCB_ACTIONS::gridAlignToFootprint`, `PCB_ACTIONS::gridResetAngle`.
- Produces:
  - `class GRID_ANGLE_PANEL : public wxPanel` — `GRID_ANGLE_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame );`
    `void SyncFromFrame();`
  - `PCB_EDIT_FRAME`: `static const wxString GridAnglePanelName() { return wxT( "GridAngle" ); }`,
    `void ToggleGridAnglePanel();`, `bool GridAnglePanelShown();`,
    `GRID_ANGLE_PANEL* GetGridAnglePanel() const;`
  - `PCB_ACTIONS::showGridAnglePanel` — name `pcbnew.Control.showGridAnglePanel`,
    `.FriendlyName( _( "Grid Angle" ) )`, `.Tooltip( _( "Show or hide the grid angle panel" ) )`,
    `TOOLBAR_STATE::TOGGLE`, `BITMAPS::grid`
  - `PCBNEW_SETTINGS::m_AuiPanels.show_grid_angle_panel` / `grid_angle_panel_height`

- [ ] **Step 1: Write the failing settings test** (suite `GridAnglePanelModel`)

```cpp
BOOST_AUTO_TEST_CASE( PanelHiddenByDefault )
{
    PCBNEW_SETTINGS settings;
    BOOST_CHECK( !settings.m_AuiPanels.show_grid_angle_panel );
    BOOST_CHECK_EQUAL( settings.m_AuiPanels.grid_angle_panel_height, -1 );
    settings.m_AuiPanels.show_grid_angle_panel = true;
    settings.Store();
    BOOST_CHECK( settings.Get<bool>( "aui.show_grid_angle_panel" ).value_or( false ) );
}
```

- [ ] **Step 2: Run to verify it fails** — `--target qa_pcbnew`: no member
  `show_grid_angle_panel`.

- [ ] **Step 3: Add the settings, action, toggle, pane and menu entry**, following the IR
  Drop panel's code at each site listed above; the pane saves its height (not width) on hide
  and in `SaveSettings`, and restores it with `SetAuiPaneSize( …, -1, height )`.

- [ ] **Step 4: Build `GRID_ANGLE_PANEL`** — layout as the design's sketch:
  - Now line: `FormatGridAngle( gal->GetGridRotation().AsDegrees() )` and the origin as
    `MessageTextFromValue( GetOriginTransforms().ToDisplayAbsX/Y( … ) )`.
  - Angle `wxTextCtrl` with `wxTE_PROCESS_ENTER`: Enter → `ParseGridAngle`; on `nullopt`
    the dialog's error message; else `PCB_CONTROL::DoSetGridRotation( view, frame, angle )`.
  - Buttons: Align to footprint → `RunAction( PCB_ACTIONS::gridAlignToFootprint )`;
    Save current / Delete → model, then `SetContentModified()` + `UpdateTitle()` +
    `SyncFromFrame()`, and after Save current the returned row is selected (under
    `m_syncing`); Reset angle → `RunAction( PCB_ACTIONS::gridResetAngle )`.
  - `wxListCtrl`, report view, single selection, four columns: marker (▶, ~20 px), Name,
    Angle (`FormatGridAngle`), Origin (as the Now line). Rename: double-click
    (`EVT_LIST_ITEM_ACTIVATED`) opens a `wxTextEntryDialog` with the name, then
    `model.Rename()` (row 0: nothing). Click (`EVT_LIST_ITEM_SELECTED`) →
    `ApplyGridFrame( EDA_ANGLE( row.m_AngleDeg, DEGREES_T ), row.m_Origin )`, ignored while
    `m_syncing`. Delete is disabled for row 0 or no selection.
  - `SyncFromFrame()`: sets `m_syncing`, rebuilds the model's rows from
    `Prj().GetProjectFile().m_GridAnglePresets`, writes ▶ in the marker column of
    `MatchRow( current angle, current origin )`, keeps the selection on the same row index if
    it still exists, clears `m_syncing`.
  - `PCB_EDIT_FRAME::OnGridFrameChanged()` → `if( m_gridAnglePanel ) m_gridAnglePanel->SyncFromFrame();`

- [ ] **Step 5: Run the tests** — settings case and the model suite pass:

Run: `../nice-build.sh kicad-custom/scripts/build.sh --target qa_pcbnew && KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t GridAnglePanelModel`
Expected: `*** No errors detected`.

- [ ] **Step 6: Full build and the fork's test set**

Run: `../nice-build.sh kicad-custom/scripts/build.sh --no-install --tests`
Expected: build succeeds; router/DRC/rotated-grid/identity/ProjectFile suites pass.

- [ ] **Step 7: Manual check** (`kicad-custom/scripts/kicad-custom --build-tree pcbnew
  qa/data/pcbnew/any_angle/hug_obstacles.kicad_pcb`), and add it to `manual-test.md` as
  "Grid Angle panel":
  1. View ▸ Panels ▸ Grid Angle → the pane docks under Properties; only "Board axes" ▶.
  2. Close and reopen the board with entries saved: the grid angle and origin are what the
     file says, not an entry's (nothing applied on load).
  3. Select a footprint, Align to footprint, Save current → a row "N°" with that origin, ▶.
     Double-click → rename "Left arm".
  4. Type 21 + Enter → Now 21°, ▶ gone; click Left arm → angle and origin back, ▶ on it.
  5. Delete Left arm → the row goes, the grid stays where it is.
  6. Ctrl+Z after step 4's click → the origin goes back and the Now line follows.
  7. Preferences ▸ units to inches → the origin column and Now line change units.
  8. Save, reopen: the entries are there; a board never given an entry saves no
     `presets` key.
  9. Reset angle → 0°, origin unchanged.

- [ ] **Step 8: Docs** — `AGENTS.md`: a "Grid Angle panel" status line (branch, plan, code
  paths, tests); `roadmap.md`: a row "8a Grid Angle panel | `feature/grid-angle-panel` |
  built, awaiting review".

- [ ] **Step 9: Commit and push** — `grid-angle: the Grid Angle panel`
