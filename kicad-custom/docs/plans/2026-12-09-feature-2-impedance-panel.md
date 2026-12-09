# Feature 2 (phases 2–4): Impedance Panel Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Turn phase 1's headless calculator into Altium-style impedance profiles: a board adapter (API for features 3 and 5), automatic recompute of widths/gaps from the stackup with warnings and fabrication allowances, a dockable **Impedance** panel with a selection tolerance bar, and a live impedance meter while routing.

**Architecture:**
- Profiles stay KiCad 10 `TUNING_PROFILE`s (so DRC and the router keep using them unchanged); kicad-custom's extra data lives in `.kicad_pro` → `kicad_custom_impedance`.
- Everything that decides something is a non-wx class in `pcbnew/impedance/` with qa_pcbnew tests: the adapter `BOARD_IMPEDANCE`, the recompute, the meter maths, the result cache, the selection grouping, the panel model, the routing meter.
- The wx panel, the frame hooks and the router hook are thin and checked under Xvfb.
- Field solves (20–370 ms each) run on KiCad's thread pool: in parallel and blocking only at board load / Board Setup OK; async with a cache everywhere interactive.

**Tech Stack:** C++20, KiCad 10.0.8 pcbnew (BOARD_STACKUP, TUNING_PROFILES, DRC_ENGINE, TOOL framework, wxAUI, GAL), nlohmann::json, `thread_pool` (`GetKiCadThreadPool()`), Boost.Test (`qa_common`, `qa_pcbnew`).

**Spec:** `kicad-custom/docs/plans/2026-12-09-impedance-panel-design.md` (approved by Gabriel 2026-12-09, including the 2-D field solver and per-board fabrication allowances with JLCPCB defaults). Phase 1 API: `common/transline_calculations/stackup_impedance.h`, `cross_section_solver.h`. Consumers: feature 3 plan Task 7, feature 5 plan Tasks 8, 10 and 16.

## Decisions the design left open

Each is "my call", with the reason.

1. **Adapter class `BOARD_IMPEDANCE`** in `pcbnew/impedance/board_impedance.h`. The name `STACKUP_IMPEDANCE`, which feature 5 assumed, is already the core's namespace. Feature 5 calls `BOARD_IMPEDANCE( board ).GetReferenceLayers(…)`.
2. **Result fields use the snake_case names the consumers planned against** (`z0`, `zdiff`, `eps_eff`, `delay_ps_per_mm`, `z0_even`, …). Renaming would break two plans for style alone.
3. **Even-mode εeff/delay and a `SolveGap` are added to the core** (Task 1). Analyse already solves the even mode and throws away its εeff; "width locked → solve the gap" needs a gap solver.
4. **Extra data is stored as arrays.** `JSON_SETTINGS::formatFileContents` merges saved objects into the file's original object, so a deleted object key would come back on the next load. Arrays are replaced whole.
5. **The section is written only when it is non-empty or the file already had it.** The empty case is no profiles and the fab allowances at their JLCPCB defaults. This is the anti-goal "no file changes" (feature 5 reuses `PARAM_JSON_SECTION` for `kicad_custom_si`).
6. **A profile is "managed" when it has an entry in the extra data**: it was created in the panel, or edited there. Recompute and the routing meter touch only managed profiles, so stock-made profiles stay exactly as KiCad 10 left them.
7. **Rows are keyed by canonical layer name** (`"In2.Cu"`). Layer IDs were renumbered in v9; names are stable.
8. **The fingerprint** is FNV-1a 64 over the *mapped* `IMPEDANCE_STACKUP` (thickness in nm, εr to 4 decimals, core flag), the fab allowances and a model version `"v1-mesh8"`, stored as `"fnv1a64:%016llx"`. Colour, material name and loss tangent can't trigger a recompute, because the static solve doesn't read them.
9. **Dielectric sublayers go to the solver as separate slabs, with no averaging.** The field solver handles layered dielectrics exactly; the core test file records what JLCPCB itself merged.
10. **Unlocked differential gap** = max(netclass diff-pair gap, board min clearance) on every recompute, using the alphabetically first linked netclass that has one. Without a netclass gap it is the board min clearance. This gives no hysteresis: the result depends only on the inputs.
11. **Minimum width** = max(board min track width, the winning custom rule's `track_width` min for a net of a linked netclass on that layer). Rules whose source is `DRC_IMPLICIT_SOURCE::TUNING_PROFILE` are ignored, because the profile's own implicit rule matches the same item and would make the lookup circular.
12. **Clamped rows** (width at the minimum): `AT_MINIMUM` (⚠) when the achieved Z is within tolerance (diff rows re-solve the gap to get there), `CANT_MEET` (✗) otherwise. The sketch's "⚠ min" is the first.
13. **Severity order** for the profile header, lowest first: OK < EDITED_OUTSIDE < AT_MINIMUM < STALE < OUT_OF_TOLERANCE < CANT_MEET < INVALID.
14. **Edited outside the panel**: the value is > 0 and differs from `last_computed`, or the row has no `last_computed` at all. The row is then treated as locked. **Turning Auto on adopts the current values as `last_computed`, unlocked**, so the next recompute replaces them.
15. **Recompute at load / Board Setup OK is blocking but parallel** (one pool task per row, busy cursor, about 0.4 s for 18 rows on 32 cores). Recompute is not interactive, and it needs the DRC engine for minima. Panel edits run async. kicad-cli never recomputes: it uses the saved values and writes nothing.
16. **Pending change list** ("F.Cu 0.130 → 0.124 mm") is kept in memory only, plus an info-bar notice at recompute time. Persisting it would be a file change for no benefit.
17. **Renames**: Board Setup's page accumulates every rename it hands out. Orphan entries (profile deleted or renamed by stock KiCad) are pruned at recompute, and the renamed profile is then unmanaged and untouched (safe default).
18. **Delete** in the panel is disabled while a netclass links the profile. The panel never edits netclasses.
19. **Lock UI**: two check columns "W lock" / "G lock" instead of a 🔒 glyph, because lock glyphs don't render in every wx font.
20. **No new icon**: the action reuses `BITMAPS::ps_tune_length`. A new SVG means regenerating the bitmap archive.
21. **The routing meter** is a new `IMPEDANCE_STATUS_VIEW_ITEM` copying `TUNING_STATUS_VIEW_ITEM`'s box, fonts and red/green derivation, plus amber and a drawn bar. `TUNING_STATUS_VIEW_ITEM` itself draws no bar (see Review Focus). It sits below-right of the cursor and lives in the view, not in the preview group, so it never fights the drag status item.
22. **Bar geometry**: the bar spans target ± 3 × tolerance. Green ≤ tol, amber ≤ 2 × tol, red beyond, compared with 1e-9 relative slack; the marker is clamped at the ends. Tolerance is clamped to [0.1, 50] %.
23. **Coupled gap of a track**: partner-net (`DRC_ENGINE::MatchDpSuffix`) segments on the same layer, parallel within 1°, overlapping in projection, with an edge gap ≤ max(4 × width, 0.5 mm). The smallest gap wins, rounded to 1 µm for stable cache keys. Arcs couple only with concentric partner arcs (centres within 1 µm). With no partner the track is analysed as a single trace ("uncoupled").

## Adapter API (features 3 and 5 build against exactly this)

```cpp
// pcbnew/impedance/board_impedance.h
enum class IMPEDANCE_MODEL { NONE, MICROSTRIP, COATED_MICROSTRIP, EMBEDDED_MICROSTRIP, STRIPLINE, OFFSET_STRIPLINE };
using REFERENCE_LAYERS = std::pair<PCB_LAYER_ID, PCB_LAYER_ID>;   ///< (top, bottom); UNDEFINED_LAYER = none

struct LINE_IMPEDANCE
{
    bool     valid = false;
    wxString error;                         ///< when !valid; names the layer and the width ("… 0.2 mm track on F.Cu: no reference layer")
    double   z0 = 0.0;                      ///< single: Z0; pair: odd-mode Z of one trace (== z0_odd)
    std::optional<double> zdiff;            ///< pair only (2 z0_odd)
    double   eps_eff = 0.0;                 ///< single, or the pair's odd mode
    double   delay_ps_per_mm = 0.0;         ///< single, or the pair's odd mode
    double   z0_even = 0.0, z0_odd = 0.0;   ///< pair; single: both = z0
    double   delay_even_ps_per_mm = 0.0, delay_odd_ps_per_mm = 0.0;   ///< pair; single: both = delay_ps_per_mm
    std::optional<int> gap;                 ///< nm, the gap analysed (pair only)
    REFERENCE_LAYERS refs{ UNDEFINED_LAYER, UNDEFINED_LAYER };
    IMPEDANCE_MODEL  model = IMPEDANCE_MODEL::NONE;
};

struct IMPEDANCE_KEY                         ///< everything Analyse needs; cache key
{
    PCB_LAYER_ID Layer = UNDEFINED_LAYER;
    int          Width = 0;                 ///< nm
    int          Gap = 0;                   ///< nm; 0 = single trace
    PCB_LAYER_ID TopRef = UNDEFINED_LAYER, BottomRef = UNDEFINED_LAYER;
    auto operator<=>( const IMPEDANCE_KEY& ) const = default;
};

class BOARD_IMPEDANCE
{
public:
    explicit BOARD_IMPEDANCE( const BOARD& aBoard );     ///< GetStackupOrDefault() + project fab allowances (JLCPCB if no project)
    BOARD_IMPEDANCE( const BOARD& aBoard, const BOARD_STACKUP& aStackup, const IMPEDANCE_FAB_ALLOWANCES& aFab );

    static STACKUP_IMPEDANCE::IMPEDANCE_STACKUP MapStackup( const BOARD_STACKUP& aStackup, const IMPEDANCE_FAB_ALLOWANCES& aFab );
    static int      DielectricHeight( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aSignal, PCB_LAYER_ID aReference ); ///< nm, everything strictly between the two copper layers (feature 3's h)
    static wxString Fingerprint( const BOARD_STACKUP& aStackup, const IMPEDANCE_FAB_ALLOWANCES& aFab );

    const STACKUP_IMPEDANCE::IMPEDANCE_STACKUP& GetStackup() const;
    const wxString& GetFingerprint() const;
    int  CopperIndex( PCB_LAYER_ID aLayer ) const;          ///< 0 = top; -1 when the board has no such layer
    int  GetDielectricHeight( PCB_LAYER_ID aSignal, PCB_LAYER_ID aReference ) const;   ///< nm

    REFERENCE_LAYERS GetReferenceLayers( PCB_LAYER_ID aLayer, const NETCLASS* aNetclass = nullptr, bool* aFromProfile = nullptr ) const;
    REFERENCE_LAYERS GetReferenceLayers( const BOARD_CONNECTED_ITEM& aItem, PCB_LAYER_ID aLayer = UNDEFINED_LAYER, bool* aFromProfile = nullptr ) const;
    IMPEDANCE_MODEL  GetModel( PCB_LAYER_ID aLayer, const REFERENCE_LAYERS& aRefs ) const;

    // Thread-safe (read only the snapshot taken at construction):
    LINE_IMPEDANCE     Analyse( PCB_LAYER_ID aLayer, int aWidth, std::optional<int> aGap, const REFERENCE_LAYERS& aRefs ) const;
    LINE_IMPEDANCE     Analyse( const IMPEDANCE_KEY& aKey ) const;
    std::optional<int> SolveWidth( PCB_LAYER_ID aLayer, std::optional<int> aGap, const REFERENCE_LAYERS& aRefs, double aTarget ) const;
    std::optional<int> SolveGap( PCB_LAYER_ID aLayer, int aWidth, const REFERENCE_LAYERS& aRefs, double aTargetZdiff ) const;

    // Caller's thread (read the board and project):
    std::optional<int> FindCoupledGap( const PCB_TRACK& aTrack ) const;
    IMPEDANCE_KEY      TrackKey( const PCB_TRACK& aTrack ) const;     ///< layer, width, coupled gap, refs from the track's netclass profile
    LINE_IMPEDANCE     AnalyseTrack( const PCB_TRACK& aTrack ) const; ///< Analyse( TrackKey( aTrack ) )
    const TUNING_PROFILE*         FindProfile( const NETCLASS* aNetclass ) const;   ///< nullptr: none / not found
    const IMPEDANCE_PROFILE_DATA* FindProfileData( const wxString& aProfile ) const; ///< nullptr: unmanaged
};
```
`GetReferenceLayers` takes the refs from the netclass's profile row for that layer when the row exists and names at least one reference (`*aFromProfile = true`). Otherwise it returns the adjacent copper layers: F.Cu → (UNDEFINED, In1.Cu), In2.Cu → (In1.Cu, In3.Cu), B.Cu → (In(n-2).Cu, UNDEFINED).

## Global Constraints

- **Where:** branch `feature/impedance-profiles`, worktree `~/Documents/Project/KiCAD-Mods/worktrees/impedance`, build dir `build/`. All commands run from the worktree root.
- **Build only** with `B=/home/gabe/Documents/Project/KiCAD-Mods/worktrees/nice-build.sh` and `$B kicad-custom/scripts/build.sh --no-install --target <t>`. Never install. Never touch `~/opt/kicad-rotgrid` or `~/opt/kicad-custom`. Never merge.
- **Tests** run headless: set `SCR=$(mktemp -d)` and `T="env -u WAYLAND_DISPLAY HOME=$SCR KICAD_RUN_FROM_BUILD_DIR=1 xvfb-run -a"`, then run `$T build/qa/tests/<suite>/qa_<suite> -t <Suite>`. Pass = `*** No errors detected`. GUI checks only under `xvfb-run` with a scratch HOME, as screenshots (`import -window root`), never on the real display.
- **Default behaviour identical to KiCad 10** (spec anti-goals): with no `kicad_custom_impedance` section, or no managed auto profile, there is no recompute, no file change and nothing new drawn or reported. Unmanaged profiles are never written. Board Setup's Tuning Profiles maths is untouched.
- **Files:** `.kicad_pro` gains only the top-level `kicad_custom_impedance` key (schema `"version": 1`). `tuning_profiles` is written by the stock serializer, so `git diff 10.0.8 -- common/project/tuning_profiles.cpp include/project/tuning_profiles.h` must stay empty. Nothing new in `.kicad_pcb`.
- **Units:** lengths in memory are IU (nm). Row JSON stores nm ints (as `tuning_profiles` does); the fab allowances are mm doubles. `SetDelay` takes as/mm (`pcbIUScale.IU_PER_PS_PER_MM` = 1e6), so delay = KiROUND( delay_ps_per_mm × 1e6 ). Differential delay is the odd mode, as in Board Setup.
- **Spec values:** tolerance default 10 %. `auto` defaults to true for profiles made in the panel, false otherwise. JLCPCB fab defaults: etch 0.5 mil = 12700 nm, mask over trace 0.6 mil = 15240 nm, mask between traces 1.0 mil = 25400 nm. Mask over bare laminate = the stackup's mask item.
- **Every edit of `m_TrackPropagationEntries`** also updates `m_TrackPropagationEntriesMap` (helper `SetProfileRow`). After any profile change, the frame calls `GetBoard()->SynchronizeTuningProfileProperties()`, re-inits the DRC engine and posts `TA_MODEL_CHANGE` so the router reloads.
- **Threads:** no `Analyse`/`Solve*` on the UI thread except the blocking parallel recompute in decision 15. Never wait on pool tasks from inside a pool task. Destructors of objects that own work in flight call `WaitIdle()`.
- **Code:** edits to upstream files are additive hunks. New files carry KiCad's GPL header. User strings use `_()`. New sources go in `PCBNEW_IMPEDANCE_SRCS` (appended to `PCBNEW_SRCS`); tests go in `QA_PCBNEW_SRCS` / the qa_common list.
- **Commits:** `Impedance N/14: <what>`, one per task.

## Review Focus

- **Layer count reduced in Board Setup** (6 → 4) while a profile still has In3/In4 rows: those rows are INVALID ("layer not on this board"), left untouched, and nothing crashes. Test `RowOnRemovedLayerIsInvalid`, Task 6.
- **A diff-pair track with no parallel partner** (fan-out, 45° stub): it is analysed as a single trace (no `zdiff`, no `gap`), and the selection says "uncoupled". Test `UncoupledDiffTrack`, Task 4 (and `GroupsPairAndSingles`, Task 9).
- **Stock KiCad renamed or deleted a managed profile** (so no rename hook ran): the orphan entry is pruned, and the renamed profile is unmanaged and not modified. Test `OrphanEntryPruned`, Task 6.
- **A profile with target 0 Ω** (Board Setup's default for a new profile) turned to auto: the rows are INVALID ("no target impedance") and widths are untouched. Test `ZeroTargetIsInvalid`, Task 5.
- **An outer layer with no solder mask item** (mask disabled in the stackup): bare microstrip, the mask allowances are ignored, and the model shows "µstrip". Test `BareOuterLayerWithoutMask`, Task 3.

Found but outside these tests, for the reviewer: `TUNING_STATUS_VIEW_ITEM` (the "length-tuning meter" the design points at) draws three colour-coded numbers, not a bar. The bar is new drawing in that item's style (decision 21).

---

## Phase 2 — adapter, recompute, extra data, warnings (headless)

### Task 0: Plan in the branch, baseline

**Files:** Create `kicad-custom/docs/plans/2026-12-09-feature-2-impedance-panel.md` (copy of this file). Modify `kicad-custom/docs/plans/2026-12-09-impedance-panel-design.md`, line 3: "Status: approved by Gabriel 2026-12-09 (incl. field solver and fab allowances)".

- [ ] **Step 1:** `cp ../kicad-custom/kicad-custom/docs/plans/2026-12-09-feature-2-impedance-panel.md kicad-custom/docs/plans/` and edit the design status line.
- [ ] **Step 2: Build.** `$B qa_pcbnew` then `$B qa_common`. Expected: exit 0.
- [ ] **Step 3: Baseline.** Run `$T build/qa/tests/pcbnew/qa_pcbnew > build/baseline-qa_pcbnew.log 2>&1; $T build/qa/tests/common/qa_common > build/baseline-qa_common.log 2>&1`. Then `grep -ho 'error: in "[^"]*"' build/baseline-*.log | sort -u > build/baseline-failures.txt`. Expected: the files exist (`build/` is untracked); note the failure count in the commit message.
- [ ] **Step 4: Commit.** `git add kicad-custom/docs/plans && git commit -m "Impedance 0/14: implementation plan for phases 2-4 (baseline: N failing)"`

### Task 1: Core — even-mode delay and gap solver

**Files:**
- Modify: `common/transline_calculations/stackup_impedance.{h,cpp}`
- Test: `qa/tests/common/transline_calculations/test_stackup_impedance.cpp` (suite `StackupImpedance`)

**Interfaces:**
- Produces:
  - `IMPEDANCE_RESULT::EpsilonEffEven` (double) and `PropagationDelayEven` (double, s/m). For a pair these are the even mode's; for a single trace they equal `EpsilonEff` / `PropagationDelay`.
  - `std::optional<double> STACKUP_IMPEDANCE::SolveGap( const IMPEDANCE_STACKUP&, const IMPEDANCE_LINE& aLine /* Width used, Gap ignored */, double aTargetZdiff )`.

- [ ] **Step 1: Write the failing tests** (reuse the file's `jlc06161h3313()`, `line()`, `MIL`):
  - `EvenModeOfPair`: `r = Analyse( s, line( 0, -1, 1, 5.34*MIL, 6.0*MIL ) )`. Expect `r.EpsilonEffEven > r.EpsilonEff`, and `BOOST_CHECK_CLOSE( r.PropagationDelayEven, std::sqrt( r.EpsilonEffEven ) / TC::C0, 1e-9 )`.
  - `EvenModeOfSingle`: single line → `EpsilonEffEven == EpsilonEff`, `PropagationDelayEven == PropagationDelay`.
  - `HomogeneousStriplineModesAgree`: a copy of `jlc06161h3313()` with every dielectric εr = 4.0; pair on L3 (refs 1, 3), 5.03 mil / 6 mil. Expect `BOOST_CHECK_CLOSE( r.EpsilonEff, 4.0, 1.0 )` and `BOOST_CHECK_CLOSE( r.EpsilonEffEven, 4.0, 1.0 )`.
  - `SolveGapRoundTrip`: `g = SolveGap( s, line( 0, -1, 1, 5.34*MIL ), 90.0 )` → `BOOST_REQUIRE( g )`, `BOOST_CHECK_CLOSE( *g, 6.0*MIL, 10.0 )`, and Zdiff of `Analyse` at `*g` = 90 ± 0.1 %. Same on L3 at 5.03 mil.
  - `SolveGapUnreachable`: `SolveGap( s, line( 0, -1, 1, 5.34*MIL ), 200.0 )` → nullopt (above 2 × Z0 single). Bad target (0, NaN) → nullopt.
- [ ] **Step 2:** `$B qa_common`. Expected: compile error, `EpsilonEffEven` is not a member.
- [ ] **Step 3: Implement.**
  - In `Analyse`, store `even.EpsilonEff`; `PropagationDelayEven = sqrt( EpsilonEffEven ) / C0`.
  - `SolveGap` mirrors `SolveWidth`: Zdiff rises monotonically with the gap. Bracket u = ln(gap) in [ln 0.02 h, ln 20 h] (h = height to the nearest plane, as in `SolveWidth`); nullopt if the target lies outside [Zdiff(lo), Zdiff(hi)]. Then Illinois false position on ln Zdiff to |ln(Z/target)| < 1e-5.
- [ ] **Step 4:** `$T build/qa/tests/common/qa_common -t StackupImpedance` and `-t TranslineFieldSolver`. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit** `Impedance 1/14: even-mode delay and a gap solver in the stackup calculator`

### Task 2: Extra project data `kicad_custom_impedance`

**Files:**
- Create: `include/settings/param_json_section.h`, `include/project/impedance_settings.h`, `common/project/impedance_settings.cpp` (add to the kicommon sources next to `tuning_profiles.cpp`)
- Modify: `include/project/project_file.h`, `common/project/project_file.cpp`
- Test: `qa/tests/common/test_project_file.cpp` (suite `ProjectFile`)

**Interfaces:**
- Produces:
```cpp
class PARAM_JSON_SECTION : public PARAM_BASE          // top-level keys only (wxASSERT no '.')
{ public: PARAM_JSON_SECTION( const std::string& aKey, std::function<nlohmann::json()> aGetter,
                              std::function<void( const nlohmann::json& )> aSetter ); };
// Load: setter( file value, or null if absent). Store: null → Internals()->erase( key ), else Set.
// MatchesFile: file has key ? value == getter() : getter().is_null().

struct IMPEDANCE_FAB_ALLOWANCES { int EtchReduction = 12700; int MaskOverTrace = 15240; int MaskBetweenTraces = 25400;  // nm, JLCPCB
                                  bool operator==( const IMPEDANCE_FAB_ALLOWANCES& ) const = default; };
struct IMPEDANCE_ROW_DATA     { wxString Layer; bool WidthLocked = false; bool GapLocked = false;
                                std::optional<int> LastWidth, LastGap; bool operator==( const IMPEDANCE_ROW_DATA& ) const = default; };
struct IMPEDANCE_PROFILE_DATA { wxString Name; bool Auto = true; double TolerancePct = 10.0; wxString StackupFingerprint;
                                std::vector<IMPEDANCE_ROW_DATA> Rows;
                                IMPEDANCE_ROW_DATA* FindRow( const wxString& aLayer ); IMPEDANCE_ROW_DATA& EnsureRow( const wxString& aLayer ); };
class KICOMMON_API IMPEDANCE_PROJECT_DATA
{
public:
    IMPEDANCE_FAB_ALLOWANCES            Fab;
    std::vector<IMPEDANCE_PROFILE_DATA> Profiles;
    bool IsEmpty() const;                                          // no profiles && Fab == defaults
    IMPEDANCE_PROFILE_DATA* Find( const wxString& aName );  const IMPEDANCE_PROFILE_DATA* Find( const wxString& aName ) const;
    IMPEDANCE_PROFILE_DATA& Ensure( const wxString& aName, bool aAuto );
    void RenameProfiles( const std::map<wxString, wxString>& aOldToNew );
    void PruneProfiles( const std::set<wxString>& aExisting );
    nlohmann::json ToJson() const;                                 // null iff IsEmpty() && !m_presentInFile
    static IMPEDANCE_PROJECT_DATA FromJson( const nlohmann::json& aJson );   // tolerant; sets m_presentInFile when aJson is an object
private: bool m_presentInFile = false;
};
void MergeProfileRenames( std::map<wxString, wxString>& aAll, const std::map<wxString, wxString>& aNew );   // collapses a→b, b→c into a→c
// PROJECT_FILE:  IMPEDANCE_PROJECT_DATA m_ImpedanceData;   (registered as PARAM_JSON_SECTION "kicad_custom_impedance")
```
JSON written by `ToJson()`, keys in this order:
```json
{ "version": 1,
  "fabrication": { "etch_mm": 0.0127, "mask_over_trace_mm": 0.01524, "mask_between_traces_mm": 0.0254 },
  "profiles": [ { "name": "SE50", "auto": true, "tolerance_pct": 10.0, "stackup_fingerprint": "fnv1a64:…",
                  "rows": [ { "layer": "F.Cu", "width_locked": false, "gap_locked": false,
                              "last_computed": { "width": 150876, "gap": 0 } } ] } ] }
```
`last_computed` is omitted when there is no LastWidth. `FromJson` on bad input: wrong types or missing keys → defaults; tolerance clamped to [0.1, 50]; negative allowances → 0; rows whose layer isn't a canonical copper name are dropped; for duplicate profile names the first wins.

- [ ] **Step 1: Write the failing tests** (fixture pattern of `RotatedGridAngleRoundTrip`):
  - `ImpedanceDataRoundTrip`: a file with the JSON above (one profile, one row) → `m_ImpedanceData.Profiles[0].Rows[0].LastWidth == 150876`, `Fab.EtchReduction == 12700`. Set tolerance 5 and save; the JSON has `tolerance_pct == 5.0`; a reload gives 5.0.
  - `ImpedanceDataAbsentWhenUnused`: a plain project, load + `SaveProject()` → the file has no `kicad_custom_impedance`. Also `NoRewriteWhenUnchanged` still passes.
  - `ImpedanceDataDeletedProfileStaysDeleted`: a file with profiles A and B; erase B and save; reload → exactly `{A}`.
  - `ImpedanceDataEmptiedKeepsSection`: a file with one profile; erase it and set the Fab defaults; save → the key is present with `"profiles": []`; reload → empty.
  - `ImpedanceDataClampsGarbage`: `tolerance_pct: -3`, `etch_mm: "x"`, row layer `"Foo"` → tolerance 0.1, etch 12700, no rows.
  - `MergeProfileRenamesCollapsesChains`: `{a→b}` then `{b→c}` → `{a→c}`; `{x→y}` then `{y→x}` → `{}`.
- [ ] **Step 2:** `$B qa_common` → compile error (`m_ImpedanceData`).
- [ ] **Step 3: Implement** as above. Register in `PROJECT_FILE`'s constructor after `rotated_grid`; getter `m_ImpedanceData.ToJson()`, setter `m_ImpedanceData = FromJson( j )`.
- [ ] **Step 4:** `$T build/qa/tests/common/qa_common -t ProjectFile`. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit** `Impedance 2/14: kicad_custom_impedance project data (absent when unused)`

### Task 3: Fixtures and the adapter's stackup side

**Files:**
- Create the fixtures `qa/data/pcbnew/impedance/jlc06161h_3313.{kicad_pcb,kicad_pro}` and `jlc04161h_7628.{kicad_pcb,kicad_pro}`.
  - Boards: hand-written in the `20240225` format, from the header/`(layers)` of `qa/data/pcbnew/issue18142.kicad_pcb`. 60 × 40 mm Edge.Cuts rectangle.
  - Stackups exactly as `jlc06161h3313()` / `jlc04161h7628()` in the core test, in mm: mask 0.0254 εr 3.8; outer Cu 0.04064, inner Cu 0.01524. 6-layer dielectrics: prepreg 0.0994 / 4.3, core 0.55 / 4.3, prepreg 0.1088 / 4.2, core 0.55 / 4.3, prepreg 0.0994 / 4.3. 4-layer dielectrics: prepreg 0.2104 / 4.4, core 1.065 / 4.6, prepreg 0.2104 / 4.4.
  - Tracks (6-layer):
    - `SIG50`: F.Cu (20,20)→(40,20), w 0.150876; In2.Cu (10,30)→(30,30), w 0.141986.
    - `USB_D+`: F.Cu (10,10)→(30,10), w 0.135636, plus an uncoupled stub (30,10)→(35,15). `USB_D-`: F.Cu (10,10.288036)→(30,10.288036), w 0.135636.
    - `N1`: B.Cu (10,35)→(30,35), w 0.2.
  - `.kicad_pro` (start from `qa/data/pcbnew/drc_missing_tuning_profile.kicad_pro`):
    - Netclass `SE50` (pattern `SIG50`, tuning_profile `SE50`); netclass `USB` (pattern `USB_D*`, diff_pair_gap 0.1524, tuning_profile `USB90`).
    - Profiles `SE50` (single, 50) and `USB90` (diff, 90), each with rows F.Cu (—, In1.Cu) and In2.Cu (In1.Cu, In3.Cu); width/gap/delay 0. **No** `kicad_custom_impedance` key.
  - The 4-layer board has the same nets on F.Cu only, and F.Cu rows only.
- Create: `pcbnew/impedance/board_impedance.{h,cpp}` (stackup half of the API); add `PCBNEW_IMPEDANCE_SRCS` to `pcbnew/CMakeLists.txt`.
- Test: `qa/tests/pcbnew/impedance/test_board_impedance.cpp` (suite `BoardImpedance`), registered in `qa/tests/pcbnew/CMakeLists.txt`.

**Interfaces:**
- Consumes: `IMPEDANCE_FAB_ALLOWANCES`, `PROJECT_FILE::m_ImpedanceData` (Task 2).
- Produces: `MapStackup`, `DielectricHeight`, `Fingerprint`, `GetStackup`, `GetFingerprint`, `CopperIndex`, `GetDielectricHeight`, `GetReferenceLayers`, `GetModel`, `FindProfile`, `FindProfileData` (API block).

- [ ] **Step 1: Write the failing tests** (load with `KI_TEST::LoadBoard( mgr, "impedance/jlc06161h_3313", board )`):
  - `MapsJlc6LayerStackup`: `MapStackup( board->GetStackupOrDefault(), {} ).Items` equals the core test's `jlc06161h3313()` item by item: type, thickness to 1e-12 m, εr exact, IsCore. Also `EtchReduction == 0.5 mil`, `SolderMaskOverTrace == 0.6 mil`, `SolderMaskBetweenTraces == 1.0 mil`. (Copy the 20-line expected stackup into the test.) Same check for the 4-layer board.
  - `DielectricHeights`: (F, In1) = 99400; (In2, In1) = 550000; (F, In2) = 99400 + 15240 + 550000; (In1, F) = (F, In1); (F, F) = 0. The static and member forms agree.
  - `DefaultReferences`: F.Cu → (UNDEFINED, In1); In2 → (In1, In3); B.Cu → (In4, UNDEFINED); `*aFromProfile == false`.
  - `ProfileReferences`: set SE50's In2 row refs to (In1, In4) in memory → `GetReferenceLayers( In2_Cu, netclass SE50, &from )` = (In1, In4) and `from`. A row with both refs UNDEFINED → adjacent copper.
  - `Models`: F.Cu → COATED_MICROSTRIP; In2 (In1, In3) → OFFSET_STRIPLINE; In2 (In1 only) → EMBEDDED_MICROSTRIP; symmetric case (a stackup copy with equal dielectrics around In2) → STRIPLINE.
  - `BareOuterLayerWithoutMask` (Review Focus): disable F.Mask in a stackup copy → mapped items start with copper; `GetModel( F_Cu, … ) == MICROSTRIP`.
  - `FingerprintIgnoresIrrelevantEdits`: unchanged after changing a dielectric's colour, material name or loss tangent, or the F.SilkS colour. Changed after εr 4.3 → 4.31, prepreg thickness +1 µm, F.Mask thickness, or `Fab.EtchReduction`. The format matches `^fnv1a64:[0-9a-f]{16}$`.
  - `DefaultStackupAnalyses`: a new `BOARD` with 2 copper layers and no stackup → `CopperIndex( B_Cu ) == 1`, and the mapping has 2 copper items.
- [ ] **Step 2:** `$B qa_pcbnew` → compile error (`board_impedance.h` missing).
- [ ] **Step 3: Implement.**
  - Walk `GetStackupOrDefault().GetList()` top to bottom, enabled items only, nm × 1e-9 → m. Mask → SOLDERMASK; copper → COPPER, recording `PCB_LAYER_ID` → index (only layers in `GetEnabledLayers()`); dielectric → one DIELECTRIC per sublayer, with `IsCore = GetTypeName() == KEY_CORE`; silk and paste skipped.
  - Fab allowances map to `EtchReduction`, `SolderMaskOverTrace` and `SolderMaskBetweenTraces`. `GetModel` compares the dielectric heights and εr on either side (equal within 1 µm and 1e-6 → STRIPLINE).
- [ ] **Step 4:** `$T build/qa/tests/pcbnew/qa_pcbnew -t BoardImpedance`. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit** `Impedance 3/14: board adapter: stackup mapping, references, model, fingerprint; JLC fixtures`

### Task 4: The adapter's analysis side

**Files:** Modify `pcbnew/impedance/board_impedance.{h,cpp}`. Test `test_board_impedance.cpp`.

**Interfaces:** Produces `Analyse` (both forms), `SolveWidth`, `SolveGap`, `FindCoupledGap`, `TrackKey`, `AnalyseTrack` (API block). Consumes Task 1's core.

- [ ] **Step 1: Write the failing tests:**
  - `AnalyseMatchesCore`: `Analyse( F_Cu, 150876, {}, (UNDEF, In1) ).z0` equals the core `Analyse( jlc06161h3313(), line( 0, -1, 1, 5.94*MIL ) ).Z0` to 1e-9 %, and is 50 ± 2 %. `model == COATED_MICROSTRIP`.
  - `DelayConsistent`: `delay_ps_per_mm == sqrt( eps_eff ) / 299792458 × 1e9` to 1e-9 %; for a single trace `z0_even == z0_odd == z0`.
  - `PairFields`: F.Cu at 135636 / gap 152400 → `*zdiff` = 90 ± 2 %; `zdiff == 2 × z0_odd`; `z0_even > z0_odd`; `delay_even_ps_per_mm > delay_odd_ps_per_mm`; `gap == 152400`.
  - `InvalidNamesLayerAndWidth`: on a 1-layer board, `Analyse( F_Cu, 200000, {}, GetReferenceLayers( F_Cu ) )` → `!valid`, and `error` contains `"F.Cu"` and `"0.2"` (feature 5's `ReportsUnanalysableLayer`). Width 0 → `!valid`.
  - `SolveWidthJlc`: `SolveWidth( F_Cu, {}, (UNDEF, In1), 50 )` within 4 % of 150876; In2 (In1, In3) within 4 % of 141986. Diff F.Cu at gap 152400, 90 Ω → within 4 % of 135636.
  - `AnalyseTrackCoupledPair`: the fixture's USB_D+ F.Cu (10,10)→(30,10) track → `FindCoupledGap == 152400` (± 1000), and `AnalyseTrack(...).zdiff` = 90 ± 2 %.
  - `UncoupledDiffTrack` (Review Focus): the D+ stub → `FindCoupledGap` nullopt, `zdiff` empty, `valid`.
  - `AnalyseTrackSingle`: the SIG50 F.Cu track → z0 = 50 ± 2 %, and `refs` come from SE50's F.Cu row.
  - `ArcAnalysedAsSingle`: add a `PCB_ARC` of SIG50 on F.Cu, w 150876, in memory → z0 equals the straight track's within 1e-9 %.
  - `AnalyseIsThreadSafe`: 64 `std::async` calls of `Analyse( key )` on one `BOARD_IMPEDANCE` → all equal.
- [ ] **Step 2:** build → compile errors for the new members.
- [ ] **Step 3: Implement.**
  - Convert nm → m and wrap the core; `zdiff` is set only when the gap > 0.
  - Error text: `_( "Can't analyse a %g mm track on %s: %s" )` (width in mm with `%g`, so 0.2 mm prints "0.2"; the board's layer name). Reasons: "no reference layer", "layer not on this board", "references on the wrong side", "width too small for the etch allowance".
  - `FindCoupledGap` per decision 23. Look up partner tracks with `aBoard.GetConnectivity()->GetNetItems( partnerNet, { PCB_TRACE_T, PCB_ARC_T } )`.
- [ ] **Step 4:** `$T … qa_pcbnew -t BoardImpedance` → `*** No errors detected`.
- [ ] **Step 5: Commit** `Impedance 4/14: board adapter: Analyse, solvers, AnalyseTrack with coupled gap`

### Task 5: Row solver — statuses, clamping, warnings

**Files:** Create `pcbnew/impedance/impedance_recompute.{h,cpp}` (row types + solver). Test `qa/tests/pcbnew/impedance/test_impedance_recompute.cpp` (suite `ImpedanceRecompute`).

**Interfaces:**
- Produces:
```cpp
enum class IMPEDANCE_JOB_MODE { EVALUATE, SOLVE };
enum class IMPEDANCE_ROW_STATUS { OK, EDITED_OUTSIDE, AT_MINIMUM, STALE, OUT_OF_TOLERANCE, CANT_MEET, INVALID };  // ascending severity
struct IMPEDANCE_ROW_JOB {
    wxString Profile; PCB_LAYER_ID Layer = UNDEFINED_LAYER; REFERENCE_LAYERS Refs{ UNDEFINED_LAYER, UNDEFINED_LAYER };
    bool Differential = false; double Target = 0.0; double TolerancePct = 10.0;
    IMPEDANCE_JOB_MODE Mode = IMPEDANCE_JOB_MODE::EVALUATE; bool AutoOff = false;
    int Width = 0, Gap = 0; bool WidthLocked = false, GapLocked = false, EditedOutside = false;
    int MinWidth = 0; wxString MinWidthSource; int MinGap = 0; int DefaultGap = 0; };
struct IMPEDANCE_ROW_SOLUTION {
    wxString Profile; PCB_LAYER_ID Layer = UNDEFINED_LAYER; IMPEDANCE_JOB_MODE Mode = IMPEDANCE_JOB_MODE::EVALUATE;
    int Width = 0, Gap = 0, Delay = 0;                 // nm, nm, as/mm
    std::optional<double> Impedance;                  // achieved Z0 (single) or Zdiff (pair)
    IMPEDANCE_ROW_STATUS Status = IMPEDANCE_ROW_STATUS::INVALID;
    std::optional<int> NeededWidth; wxString Message; };
IMPEDANCE_ROW_SOLUTION SolveImpedanceRow( const BOARD_IMPEDANCE& aImpedance, const IMPEDANCE_ROW_JOB& aJob );   // thread-safe
```
- Rules. Z means Z0 for single, Zdiff for pair. "Within" means |Z − T| / T ≤ tol, with 1e-9 slack.
  - Target ≤ 0, or refs unusable → INVALID; geometry kept.
  - EVALUATE, or both values locked → geometry kept. Out of tolerance → STALE when `AutoOff`, else OUT_OF_TOLERANCE; otherwise OK.
  - Single, SOLVE:
    - w = SolveWidth. If w ≥ MinWidth → OK at w.
    - Else (w < min, or no w and Z(min) < T) → width = MinWidth, `NeededWidth = w`, status AT_MINIMUM if Z(min) is within tolerance, else CANT_MEET.
    - No w and Z(min) > T (a wider trace than the solver's bracket would be needed) → CANT_MEET, width kept.
  - Diff, width unlocked:
    - g0 = GapLocked ? Gap : max( DefaultGap, MinGap ); solve the width at g0, as for single.
    - If the width clamps and the gap is unlocked → g = SolveGap( MinWidth ). If g ≥ MinGap → AT_MINIMUM at g. If g < MinGap → gap = MinGap, status by tolerance. If no g → gap g0, CANT_MEET.
  - Diff, width locked, gap unlocked → g = SolveGap( Width ). g ≥ MinGap → OK; otherwise gap = MinGap, status by tolerance.
  - `EditedOutside` turns a would-be OK into EDITED_OUTSIDE.
  - Delay = odd-mode / single delay at the final geometry.
  - `Message`, e.g. `"Needs 0.081 mm; minimum 0.090 mm (board minimum) gives 47.6 Ω"`. Formats: `%.3f mm`, `%.1f Ω`.

- [ ] **Step 1: Write the failing tests** (jobs built by hand on the 6-layer fixture's `BOARD_IMPEDANCE`; SE50 F.Cu refs (UNDEF, In1), In2 refs (In1, In3)):
  - `SolvesSingle`: F.Cu, 50 Ω, MinWidth 100000 → OK, width within 4 % of 150876, `*Impedance` = 50 ± 0.1 %, Delay = KiROUND( analysed delay × 1e6 ).
  - `ClampsToMinimum`: MinWidth 200000 → width 200000, CANT_MEET (Z(0.2 mm) < 45), `NeededWidth` within 4 % of 150876, Message contains "0.200 mm".
  - `AtMinimumWithinTolerance`: MinWidth 160000 → width 160000, AT_MINIMUM, Z within 10 % of 50.
  - `DiffGapHeldWidthSolved`: diff 90, DefaultGap 152400, MinGap 100000 → gap 152400, width within 4 % of 135636, OK.
  - `DiffGapClampedToMinClearance`: DefaultGap 152400, MinGap 200000 → gap 200000, width re-solved, Zdiff 90 ± 0.1 %, OK.
  - `DiffWidthClampResolvesGap`: MinWidth 150000 → width 150000, gap > 152400, Zdiff 90 ± 0.1 %, AT_MINIMUM.
  - `DiffWidthLockedGapSolved`: Width 135636 locked → gap within 10 % of 152400, Zdiff 90 ± 0.1 %.
  - `BothLockedOnlyEvaluates`: width 200000 / gap 152400 locked → geometry unchanged, OUT_OF_TOLERANCE (Zdiff < 81).
  - `AutoOffIsStale`: EVALUATE + AutoOff, width 200000 → STALE; width 150876 → OK.
  - `EditedOutsideFlag`: SOLVE with WidthLocked + EditedOutside, width 150876 → EDITED_OUTSIDE.
  - `ZeroTargetIsInvalid` (Review Focus): Target 0 → INVALID, width kept, Message contains "target".
- [ ] **Step 2:** build → compile error.
- [ ] **Step 3: Implement** `SolveImpedanceRow` per the rules.
- [ ] **Step 4:** `$T … qa_pcbnew -t ImpedanceRecompute` → `*** No errors detected`.
- [ ] **Step 5: Commit** `Impedance 5/14: row solver: statuses, minimum-width clamp, gap re-solve`

### Task 6: Planner, limits, applier, headless recompute

**Files:** Modify `pcbnew/impedance/impedance_recompute.{h,cpp}`. Create `qa/data/pcbnew/impedance/min_width_rule.kicad_dru`:
```
(version 1)
(rule hs_min (condition "A.NetClass == 'SE50' && A.Layer == 'F.Cu'") (constraint track_width (min 0.18mm)))
```
Test: `test_impedance_recompute.cpp`.

**Interfaces:**
- Consumes: Tasks 2–5.
- Produces:
```cpp
struct IMPEDANCE_ROW_LIMITS { int MinWidth = 0; wxString MinWidthSource; int MinGap = 0; int DefaultGap = 0; };
IMPEDANCE_ROW_LIMITS GetImpedanceRowLimits( const BOARD& aBoard, const wxString& aProfile, PCB_LAYER_ID aLayer );
struct IMPEDANCE_CHANGE { wxString Profile; PCB_LAYER_ID Layer = UNDEFINED_LAYER; int OldWidth = 0, NewWidth = 0, OldGap = 0, NewGap = 0; };
void SetProfileRow( TUNING_PROFILE& aProfile, const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& aEntry );   // vector + map
class IMPEDANCE_RECOMPUTE
{
public:
    explicit IMPEDANCE_RECOMPUTE( const BOARD& aBoard );            // snapshot: BOARD_IMPEDANCE, profiles, data, limits
    std::vector<IMPEDANCE_ROW_JOB> PlanJobs( bool aForce, const wxString& aProfile = wxEmptyString ) const;  // managed only
    std::vector<IMPEDANCE_ROW_JOB> PlanEvaluation( const wxString& aProfile ) const;                       // any profile, EVALUATE
    std::vector<IMPEDANCE_ROW_SOLUTION> SolveAll( const std::vector<IMPEDANCE_ROW_JOB>& aJobs ) const;      // blocking; not from a pool thread
    void SolveAllAsync( std::vector<IMPEDANCE_ROW_JOB> aJobs,
                        std::function<void( std::vector<IMPEDANCE_ROW_SOLUTION> )> aDone ) const;          // aDone on a worker thread
    static std::vector<IMPEDANCE_CHANGE> Apply( const std::vector<IMPEDANCE_ROW_SOLUTION>& aSolutions, const wxString& aFingerprint,
                                                TUNING_PROFILES& aProfiles, IMPEDANCE_PROJECT_DATA& aData );
    std::shared_ptr<const BOARD_IMPEDANCE> Impedance() const;
};
std::vector<IMPEDANCE_CHANGE> RecomputeImpedanceProfiles( BOARD& aBoard, bool aForce = false );
```
- **Limits:** MinWidth = `bds.m_TrackMinWidth`, raised by `bds.m_DRCEngine->EvalRules( TRACK_WIDTH_CONSTRAINT, &dummy, nullptr, layer )`. `dummy` is a `PCB_TRACK` on the layer, on the first board net whose effective netclass links the profile. The rule counts only when its parent rule's implicit source ≠ TUNING_PROFILE and it has a min; then MinWidthSource is the rule name, else `_( "board minimum" )`. MinGap = `bds.m_MinClearance`; DefaultGap per decision 10.
- **PlanJobs:** managed profiles with `Auto` only.
  - When `!aForce`, a profile is planned only if its fingerprint differs or an unlocked row lacks LastWidth (diff: or LastGap).
  - Locks and EditedOutside per decision 14; Mode per the Task 5 rules. Refs from the row; both UNDEFINED → adjacent copper. Rows on layers the board lacks → EVALUATE (→ INVALID).
  - `PlanEvaluation` sets `AutoOff = !managed || !Auto`.
- **Apply:** writes only SOLVE solutions that aren't INVALID: width, gap and delay through `SetProfileRow`, plus LastWidth/LastGap. Sets `StackupFingerprint` for every profile that had a job. Reports a change when |Δwidth| or |Δgap| ≥ 1 nm.
- **RecomputeImpedanceProfiles:** returns `{}` and touches nothing when no managed auto profile exists. Otherwise: prune orphans, `PlanJobs( aForce )`, `SolveAll`, `Apply`, and on any change `aBoard.SynchronizeTuningProfileProperties()`.

- [ ] **Step 1: Write the failing tests** (managed data set in memory with `Ensure( "SE50", true )` / `Ensure( "USB90", true )`):
  - `RecomputeSolvesUnlockedRows`: SE50 F.Cu within 4 % of 150876, In2 within 4 % of 141986; delays > 0; `LastWidth` == the new widths; fingerprint == `Impedance()->GetFingerprint()`; the changes include SE50 F.Cu and In2 (0 → w). USB90 F.Cu gap 152400 (netclass gap), width within 4 % of 135636.
  - `SecondRunIsNoOp`: after a recompute, `PlanJobs( false )` is empty and `RecomputeImpedanceProfiles` returns `{}`.
  - `StackupChangeTriggersRecompute`: prepreg under F.Cu 0.0994 → 0.12 mm in `bds.GetStackupDescriptor()` → exactly one SE50 change, on F.Cu, with NewWidth > OldWidth (In2's solve reproduces its width; no change reported).
  - `IrrelevantEditNoRecompute`: dielectric colour change → `PlanJobs( false )` empty.
  - `CustomRuleMinimum`: `bds.m_DRCEngine->InitEngine( wxFileName( <data>/impedance/min_width_rule.kicad_dru ) )` → F.Cu limits MinWidth 180000 with source "hs_min" (In2: board minimum). After a recompute: F.Cu width 180000, status CANT_MEET or AT_MINIMUM.
  - `OwnImplicitRuleNotCircular`: after the recompute writes W, `InitEngine( wxFileName() )`; `GetImpedanceRowLimits` still gives MinWidth = `bds.m_TrackMinWidth`.
  - `EditedOutsideKeptAsLocked`: LastWidth 150000, entry width 160000 → after a force recompute the width is still 160000, and the solution status is EDITED_OUTSIDE (or worse).
  - `UnmanagedProfilesUntouched`: no data → `RecomputeImpedanceProfiles( *board, true )` is `{}`, and `TuningProfileParameters()->GetTuningProfiles()` (a `std::vector<TUNING_PROFILE>` copy, compared with `==`) is equal before and after.
  - `AutoOffNeverChanged`: SE50 managed with `Auto = false`, width 200000 → unchanged; `PlanEvaluation` yields STALE.
  - `OrphanEntryPruned` (Review Focus): a data entry "Gone" with no profile → removed. Rename SE50 → SE51 in `TUNING_PROFILES` only → the "SE50" entry is pruned, and SE51 is unmanaged and unchanged.
  - `RowOnRemovedLayerIsInvalid` (Review Focus): an SE50 row on In4.Cu, then `board->SetCopperLayerCount( 4 )` and `bds.GetStackupDescriptor().BuildDefaultStackupList( &bds, 4 )` → its solution is INVALID, the entry is unchanged, no throw.
  - `ComputedProfileDrivesImplicitRules`: after a recompute and `InitEngine( wxFileName() )`, `EvalRules( TRACK_WIDTH_CONSTRAINT, SIG50 F.Cu track, nullptr, F_Cu )` has Min == Opt == Max == the SE50 F.Cu width. The same holds for a copy with the width typed into the profile by hand (same numbers → same rule).
- [ ] **Step 2:** build → compile errors.
- [ ] **Step 3: Implement.** `SolveAllAsync`: one `submit_task` per job; a shared counter; the last task calls `aDone`. `SolveAll`: `SolveAllAsync` plus a `std::promise` wait.
- [ ] **Step 4:** `$T … qa_pcbnew -t ImpedanceRecompute` and `-t BoardImpedance` → `*** No errors detected`.
- [ ] **Step 5: Commit** `Impedance 6/14: recompute planner and applier (fingerprint-gated, custom-rule minimum)`

### Task 7: Recompute hooks — board load, Board Setup OK, renames

**Files:**
- Create: `pcbnew/pcb_edit_frame_impedance.cpp`.
- Modify:
  - `pcbnew/pcb_edit_frame.h`: declarations; members `std::shared_ptr<const BOARD_IMPEDANCE> m_boardImpedance`, `std::vector<IMPEDANCE_CHANGE> m_impedanceChanges`.
  - `pcbnew/pcb_edit_frame.cpp`: in `OnBoardLoaded`, after the `InitEngine` try-block, call `UpdateImpedanceProfiles( false )`. In `ShowBoardSetupDialog`, on OK and before `SynchronizeTuningProfileProperties()`, call `UpdateImpedanceProfiles( true )`.
  - `pcbnew/dialogs/panel_setup_tuning_profiles.{h,cpp}`: `TakeProfileRenames` also runs `MergeProfileRenames( m_allRenames, renames )`; add `const std::map<wxString, wxString>& GetAllProfileRenames() const`.
  - `pcbnew/dialogs/dialog_board_setup.cpp`: in `TransferDataFromWindow`, after the netclass remap, call `m_frame->Prj().GetProjectFile().m_ImpedanceData.RenameProfiles( tuningProfiles->GetAllProfileRenames() )`.

**Interfaces:**
- Produces:
  - `void PCB_EDIT_FRAME::UpdateImpedanceProfiles( bool aReinitRulesFirst )`:
    1. Optionally `InitEngine` (catch `PARSE_ERROR`), then refresh `m_boardImpedance`.
    2. If any managed auto profile exists: `wxBusyCursor`, then `RecomputeImpedanceProfiles`.
    3. On changes: `InitEngine` again, `OnModify()`, append to `m_impedanceChanges`, and show the info bar `_( "Impedance profiles were recomputed for the changed stackup (%d values). See the Impedance panel." )`.
  - `void PCB_EDIT_FRAME::ApplyImpedanceProfileEdits()`: sync tuning properties, `InitEngine`, `OnModify()`, post `TA_MODEL_CHANGE`.
  - `std::shared_ptr<const BOARD_IMPEDANCE> PCB_EDIT_FRAME::GetBoardImpedance() const`.

- [ ] **Step 1:** `$B pcbnew_kiface` and `$B pcbnew`. Expected: exit 0.
- [ ] **Step 2: GUI check.**
  - Copy the 6-layer fixture to `$SCR/p/`. With `python3 -I`, add `kicad_custom_impedance` (SE50 and USB90 managed, auto, fingerprint `"fnv1a64:0000000000000000"`).
  - Run `env -u WAYLAND_DISPLAY HOME=$SCR xvfb-run -a -s "-screen 0 1600x1000x24" bash -c 'kicad-custom/scripts/kicad-custom --build-tree pcbnew $SCR/p/jlc06161h_3313.kicad_pcb & sleep 30; import -window root $SCR/t7.png; xdotool key ctrl+s; sleep 5; kill %1'`.
  - Expected: `t7.png` shows the recompute info bar. If the save landed, the saved `.kicad_pro` SE50 F.Cu width is within 4 % of 150876. If it didn't (focus under Xvfb), record that in the report; `ImpedanceRecompute` covers the logic.
- [ ] **Step 3:** `$T … qa_pcbnew -t 'BoardImpedance:ImpedanceRecompute'` and `-t 'DRC*'` → `*** No errors detected`.
- [ ] **Step 4: Commit** `Impedance 7/14: recompute on board load and after Board Setup; renames follow`

## Phase 3 — the panel and the selection bar

### Task 8: Meter maths

**Files:** Create `pcbnew/impedance/impedance_meter.{h,cpp}`. Test `qa/tests/pcbnew/impedance/test_impedance_meter.cpp` (suite `ImpedanceMeter`).

**Interfaces:**
- Produces:
```cpp
enum class IMPEDANCE_ZONE { GREEN, AMBER, RED };
struct IMPEDANCE_METER_STATE { double Position = 0.5; bool Clamped = false; IMPEDANCE_ZONE Zone = IMPEDANCE_ZONE::GREEN;
                               double PercentOff = 0.0; double TolLow = 0.0, TolHigh = 0.0; };   // positions 0..1
IMPEDANCE_METER_STATE ComputeImpedanceMeter( double aValue, double aTarget, double aTolerancePct );
KIGFX::COLOR4D ImpedanceZoneColour( IMPEDANCE_ZONE aZone, const KIGFX::COLOR4D& aBackground );
wxString FormatOhms( double aOhms );              // "90.1 Ω"
wxString FormatPercentOff( double aPercent );     // "+0.1%", "−6.4%" (U+2212)
```
- [ ] **Step 1: Write the failing tests** (target 90, tol 10):
  - `Zones`: 90 → Position 0.5, GREEN, off 0. 90.1 → Position 0.5 + 0.1111/60 (to 1e-9), GREEN, `FormatPercentOff` "+0.1%". 99 → GREEN (boundary); 99.1 → AMBER; 108 → AMBER; 108.1 → RED.
  - `Clamping`: 120 → Position 1.0, Clamped, RED. 72 → Position 0.5 − 20/60, AMBER. TolLow/TolHigh = 1/3 and 2/3. Tol 0 → treated as 0.1.
  - `Colours`: `ImpedanceZoneColour( GREEN, white )` has HSL lightness 0.2 and hue 120; on black, 0.8. RED hue 0; AMBER hue 40.
- [ ] **Steps 2–4:** fail → implement → `$T … -t ImpedanceMeter` passes.
- [ ] **Step 5: Commit** `Impedance 8/14: tolerance meter maths and colours`

### Task 9: Async cache and selection grouping

**Files:** Create `pcbnew/impedance/impedance_cache.{h,cpp}`, `pcbnew/impedance/impedance_selection.{h,cpp}`. Tests `test_impedance_cache.cpp` (suite `ImpedanceCache`), `test_impedance_selection.cpp` (suite `ImpedanceSelection`).

**Interfaces:**
- Produces:
```cpp
class IMPEDANCE_CACHE
{
public:
    using COMPUTE = std::function<LINE_IMPEDANCE( const IMPEDANCE_KEY& )>;
    ~IMPEDANCE_CACHE();                                                // WaitIdle()
    void Reset( COMPUTE aCompute, const wxString& aFingerprint );      // new generation; old in-flight results dropped
    const wxString& GetFingerprint() const;
    std::optional<LINE_IMPEDANCE> Get( const IMPEDANCE_KEY& aKey );    // non-blocking; schedules on GetKiCadThreadPool()
    LINE_IMPEDANCE GetBlocking( const IMPEDANCE_KEY& aKey );
    void SetReadyCallback( std::function<void()> aCallback );          // called on a worker thread after each stored result
    void WaitIdle();
};
struct IMPEDANCE_SELECTION_GROUP {
    wxString Nets;                      // "SIG50", or "USB_D+ / USB_D-" (P first)
    PCB_LAYER_ID Layer = UNDEFINED_LAYER; int Width = 0; std::optional<int> Gap; int TrackCount = 0;
    wxString Profile;                   // empty: no profile
    bool Differential = false; bool Uncoupled = false; double Target = 0.0; double TolerancePct = 10.0;
    IMPEDANCE_KEY Key; };
std::vector<IMPEDANCE_SELECTION_GROUP> GroupSelectedTracks( const BOARD_IMPEDANCE& aImpedance,
                                                            const std::vector<const PCB_TRACK*>& aTracks );
```
- Grouping key: (P/N base net pair or net, layer, width, gap). The order is by Nets, then by copper index, then by width. Vias and other items are ignored by the caller. Tolerance comes from `FindProfileData`, default 10.

- [ ] **Step 1: Write the failing tests:**
  - `CachesByKey`: a compute fn that counts calls → `Get(k)` is nullopt; `WaitIdle()`; `Get(k)` has a value; count 1; `Get(k)` again → count 1.
  - `DistinctKeys`: two keys → count 2.
  - `ResetDropsStale`: the compute blocks on a `std::promise`; `Get(k)`; `Reset( other, "f2" )`; release; `WaitIdle()` → `Get(k)` is nullopt, and the old value was never stored (the next value comes from `other`).
  - `ReadyCallbackFires`: callback count ≥ 1 after `WaitIdle()`.
  - `GroupsPairAndSingles`: SIG50 F.Cu + D+ + D− + the D+ stub → 3 groups: SIG50 (SE50, 50, single, width 150876); "USB_D+ / USB_D-" (TrackCount 2, gap 152400 ± 1000, USB90, 90, differential); the "USB_D+" stub (Differential, Uncoupled, no Gap).
  - `NoProfileListed`: N1 → `Profile` empty.
  - `ToleranceFromData`: data SE50 tolerance 5 → group tolerance 5; unmanaged → 10.
- [ ] **Steps 2–4:** fail → implement → `$T … -t 'ImpedanceCache:ImpedanceSelection'` passes.
- [ ] **Step 5: Commit** `Impedance 9/14: async impedance cache and selection grouping`

### Task 10: Panel model

**Files:** Create `pcbnew/impedance/impedance_panel_model.{h,cpp}`. Test `test_impedance_panel_model.cpp` (suite `ImpedancePanelModel`).

**Interfaces:**
- Consumes: Tasks 2, 3, 6.
- Produces:
```cpp
struct IMPEDANCE_ROW_VIEW { PCB_LAYER_ID Layer; wxString LayerName, TopRef, BottomRef, Model; int Width = 0, Gap = 0;
                            bool WidthLocked = false, GapLocked = false; std::optional<double> Impedance, DelayPsPerMm;
                            IMPEDANCE_ROW_STATUS Status = IMPEDANCE_ROW_STATUS::OK; wxString StatusText, Tooltip; };
struct IMPEDANCE_PROFILE_VIEW { wxString Name; bool Differential = false; double Target = 0.0, TolerancePct = 10.0;
                                bool Auto = false, Managed = false, CanDelete = false; std::vector<wxString> Netclasses;
                                IMPEDANCE_ROW_STATUS Worst = IMPEDANCE_ROW_STATUS::OK; std::vector<IMPEDANCE_ROW_VIEW> Rows; };
class IMPEDANCE_PANEL_MODEL
{
public:
    explicit IMPEDANCE_PANEL_MODEL( BOARD& aBoard );
    std::vector<wxString> ProfileNames() const;
    IMPEDANCE_PROFILE_VIEW View( const wxString& aProfile, const std::vector<IMPEDANCE_ROW_SOLUTION>& aLatest ) const;
    // Edits write TUNING_PROFILES + m_ImpedanceData and return true if aProfile now needs a solve
    bool AddProfile( const wxString& aName, TUNING_PROFILE::PROFILE_TYPE aType, double aTarget );   // false: empty/duplicate name
    bool DuplicateProfile( const wxString& aFrom, const wxString& aName );
    bool DeleteProfile( const wxString& aName );                       // false while a netclass links it
    bool SetType( const wxString& aProfile, TUNING_PROFILE::PROFILE_TYPE aType );
    bool SetTarget( const wxString& aProfile, double aOhms );
    bool SetTolerance( const wxString& aProfile, double aPct );        // no solve needed → false
    bool SetAuto( const wxString& aProfile, bool aAuto );
    bool SetWidth( const wxString& aProfile, PCB_LAYER_ID aLayer, int aWidth );   // locks
    bool SetGap( const wxString& aProfile, PCB_LAYER_ID aLayer, int aGap );       // locks
    bool Unlock( const wxString& aProfile, PCB_LAYER_ID aLayer, bool aWidth );
    bool SetReferences( const wxString& aProfile, PCB_LAYER_ID aLayer, REFERENCE_LAYERS aRefs );
    bool AddRow( const wxString& aProfile, PCB_LAYER_ID aLayer );       // default refs
    bool RemoveRow( const wxString& aProfile, PCB_LAYER_ID aLayer );
    std::vector<wxString> SetFabAllowances( const IMPEDANCE_FAB_ALLOWANCES& aFab );   // returns managed auto profiles to solve
    void SetPendingChanges( std::vector<IMPEDANCE_CHANGE> aChanges );
    void AcknowledgeChanges();
    wxString BannerText() const;                                        // empty when none
};
```
- **Status texts** (cell / tooltip prefix; the tooltip then adds the solution's `Message`): OK "✓" / "Within tolerance"; EDITED_OUTSIDE "⚠ edited" / "Edited outside the panel"; AT_MINIMUM "⚠ min" / "At minimum width"; STALE "⚠ stale" / "Stale"; OUT_OF_TOLERANCE "✗ tol" / "Out of tolerance"; CANT_MEET "✗ min" / "Can't meet target"; INVALID "✗" / "Can't analyse".
- **Model texts:** "µstrip", "coated µs", "embedded µs", "stripline", "offset stripline".
- `AddProfile` adds a row for every copper layer with default refs and widths 0; the profile is managed, Auto = true, tolerance 10. `SetAuto( true )` adopts the current widths/gaps as `LastWidth`/`LastGap`, unlocked.

- [ ] **Step 1: Write the failing tests** (6-layer fixture):
  - `AddProfileCreatesManagedAutoProfile`: "HS50", single, 50 → 6 rows; F.Cu refs (UNDEF, In1), B.Cu refs (In4, UNDEF); data Auto, tolerance 10; returns true. `AddProfile( "HS50", … )` again → false.
  - `TypingWidthLocks`: `SetWidth( "SE50", F_Cu, 200000 )` → entry 200000 (vector and map), data WidthLocked. `Unlock(…, true)` → unlocked, returns true.
  - `DuplicateCopiesRows`: "SE50 copy" has equal rows and copied locks; fingerprint and LastWidth are cleared.
  - `DeleteRefusedWhileLinked`: "SE50" → false; a fresh "Tmp" → true, and the profile and data entry are gone.
  - `SetAutoAdoptsCurrentValues`: SE50 width 160000 (unmanaged) → `SetAuto( true )` → data LastWidth 160000, unlocked; `IMPEDANCE_RECOMPUTE::PlanJobs( false, "SE50" )` has SOLVE jobs.
  - `WorstStatus`: solutions {OK, AT_MINIMUM, OUT_OF_TOLERANCE} → Worst OUT_OF_TOLERANCE, row StatusText "✗ tol".
  - `BannerFormatsChanges`: changes {F.Cu 130000→124000, B.Cu 130000→124000} → `"Stackup changed: F.Cu 0.130 → 0.124 mm, B.Cu 0.130 → 0.124 mm"`; a gap change appends `" (gap 0.127 → 0.140 mm)"`; `AcknowledgeChanges()` → "".
  - `FabChangeSolvesAutoProfiles`: SE50 and USB90 managed (USB90 Auto off) → `SetFabAllowances( etch 0 )` returns {"SE50"}; a reset to defaults leaves the data `IsEmpty()` once there are no profiles.
  - `ViewListsNetclasses`: View("USB90").Netclasses == {"USB"}, `CanDelete` false.
- [ ] **Steps 2–4:** fail → implement → `$T … -t ImpedancePanelModel` passes.
- [ ] **Step 5: Commit** `Impedance 10/14: impedance panel model (profiles, locks, banner)`

### Task 11: The dockable panel

**Files:**
- Create: `pcbnew/widgets/pcb_impedance_panel.{h,cpp}` (`PCB_IMPEDANCE_PANEL : public wxPanel`), `pcbnew/widgets/impedance_bar_ctrl.{h,cpp}` (paints `IMPEDANCE_METER_STATE` with `ImpedanceZoneColour`), `pcbnew/tools/impedance_tool.{h,cpp}`.
- Modify:
  - `pcbnew/pcb_edit_frame.{h,cpp}`: create the pane, `.Right().Caption( _( "Impedance" ) )`, hidden by default; name `ImpedancePanelName()` = `"Impedance"`; restore/save shown state and width; forward `OnBoardChanged`; `RegisterTool( new IMPEDANCE_TOOL )`; condition for the action.
  - `pcbnew/pcb_edit_frame_impedance.cpp`: `ToggleImpedancePanel()`; the cache `IMPEDANCE_CACHE m_impedanceCache`, reset in `UpdateImpedanceProfiles` when the fingerprint changes; the ready callback → `CallAfter` refresh of the panel; the info bar gets a "Show" link.
  - `pcbnew/tools/pcb_actions.{h,cpp}`: `PCB_ACTIONS::showImpedancePanel` ("pcbnew.Control.showImpedancePanel", "Impedance", "Show/hide the impedance panel", TOGGLE, `BITMAPS::ps_tune_length`).
  - `pcbnew/menubar_pcb_editor.cpp` (View ▸ Panels, after Net Inspector); `pcbnew/toolbars_pcb_editor.cpp` (after `ACTIONS::showProperties` in the left default toolbar); `pcbnew/CMakeLists.txt`.
  - `pcbnew/pcbnew_settings.{h,cpp}`: `aui.show_impedance_panel` (false), `aui.impedance_panel_width` (-1), `impedance.show_routing_meter` (true).

**Interfaces:**
- Consumes: `IMPEDANCE_PANEL_MODEL`, `IMPEDANCE_RECOMPUTE::SolveAllAsync`, `GroupSelectedTracks`, `IMPEDANCE_CACHE`, `ComputeImpedanceMeter`, `PCB_EDIT_FRAME::ApplyImpedanceProfileEdits`.
- Produces:
  - `PCB_IMPEDANCE_PANEL::OnBoardChanged()`, `OnSelectionChanged( const std::vector<const PCB_TRACK*>& )`, `OnImpedanceResults()`, `SetPendingChanges( std::vector<IMPEDANCE_CHANGE> )`.
  - `IMPEDANCE_TOOL` routes `EVENTS::SelectedEvent`, `UnselectedEvent`, `ClearedEvent` and `SelectedItemsModified` to `OnSelectionChanged`, and the action to `ToggleImpedancePanel`.

Layout, top to bottom, with the sketch's content:
1. Profile choice with + New (a `wxTextEntryDialog` for the name), Duplicate, Delete. Type radios, Target and Tol ± fields, the netclasses label "(edit in Board Setup)", the Auto-update check box. The banner with an OK button (hidden when `BannerText()` is empty).
2. A `WX_GRID` with columns Layer | Ref ↑ | Ref ↓ | Model | Width | W lock | Gap | G lock | Z | Delay | Status, with "+" / "–" row buttons. Width and Gap use `SetAutoEvalColUnits` as Board Setup does; refs use a choice editor ("—" plus copper names); lock columns use a bool editor; Status carries the tooltip.
3. A collapsible "Fabrication" pane with three `UNIT_BINDER`s and a "JLCPCB" reset. Its tooltip: `_( "Use the dielectric constants of JLCPCB's impedance calculator in the stackup (e.g. 3313 prepreg 4.3), not its published table (4.1)." )`. Below it, the "Show impedance while routing" check box.
4. The selection list, one line per group: nets, layer, `%.3f mm`, `FormatOhms`, an `IMPEDANCE_BAR_CTRL`, `FormatPercentOff` and "target 90 ±9". It shows "…" while computing; "no profile" and "uncoupled" groups have no bar.

Every edit calls the model, then `ApplyImpedanceProfileEdits()`. If it returned true, it also calls `SolveAllAsync( PlanJobs( true, profile ) )`, tagged with a generation counter; results from older generations are dropped. Back on the UI thread, results go through `Apply` → `ApplyImpedanceProfileEdits()` → refresh. Showing a managed auto profile also runs the forced solve async; an unmanaged one runs `PlanEvaluation` async.

- [ ] **Step 1:** `$B pcbnew_kiface` and `$B pcbnew` → exit 0.
- [ ] **Step 2: GUI check** (scratch copy as in Task 7, with the managed section and a matching fingerprint). Write `$SCR/.config/kicad-custom/10.0/pcbnew.json` = `{"aui":{"show_impedance_panel":true}}`. Launch under `xvfb-run -a -s "-screen 0 1600x1000x24"`, then `sleep 30; xdotool key ctrl+a; sleep 5; import -window root $SCR/t11.png`. If a first-run dialog covers the window, `xdotool key Return` and retake.
  - Expected (read the PNG): the Impedance pane is docked on the right; the SE50 rows show widths ≈ 0.151 / 0.142 mm with "✓"; the selection list shows SIG50 F.Cu ≈ 50 Ω with a green bar, "USB_D+ / USB_D-" ≈ 90 Ω, the stub "uncoupled", and N1 "no profile".
- [ ] **Step 3:** `$T … qa_pcbnew -t 'Impedance*:BoardImpedance'` → `*** No errors detected`.
- [ ] **Step 4: Commit** `Impedance 11/14: dockable Impedance panel with selection tolerance bars` (add the screenshot path to the commit body, not the PNG).

## Phase 4 — live meter while routing

### Task 12: Routing meter logic

**Files:** Create `pcbnew/impedance/impedance_routing_meter.{h,cpp}`. Test `test_impedance_routing_meter.cpp` (suite `ImpedanceRoutingMeter`).

**Interfaces:**
- Consumes: `BOARD_IMPEDANCE`, `IMPEDANCE_CACHE`, `ComputeImpedanceMeter`, `FormatOhms`.
- Produces:
```cpp
struct IMPEDANCE_ROUTING_STATE { std::vector<const NETINFO_ITEM*> Nets; PCB_LAYER_ID Layer = UNDEFINED_LAYER;
                                 int Width = 0; int Gap = 0; bool DiffPair = false; };
struct IMPEDANCE_ROUTING_DISPLAY { bool Visible = false; wxString Title;      // "SE50 · F.Cu"
                                   wxString ValueText;                         // "50.1 Ω" or "…"
                                   wxString TargetText;                        // "50 Ω ± 10%"
                                   std::optional<IMPEDANCE_METER_STATE> Meter; };
class IMPEDANCE_ROUTING_METER
{
public:
    explicit IMPEDANCE_ROUTING_METER( IMPEDANCE_CACHE& aCache );
    IMPEDANCE_ROUTING_DISPLAY Update( const BOARD_IMPEDANCE& aImpedance, const IMPEDANCE_ROUTING_STATE& aState, bool aEnabled );
    void Prewarm( const BOARD_IMPEDANCE& aImpedance, const IMPEDANCE_ROUTING_STATE& aState );   // queue every row (layer, width, gap) of the net's profile
};
```
- Visible only when all of these hold: `aEnabled`; the first net's effective netclass links a profile with target > 0; that profile is managed (decision 6); and in DiffPair mode the profile is differential (outside DiffPair mode, only a single-ended profile shows, with Z0).

- [ ] **Step 1: Write the failing tests** (6-layer fixture with SE50 and USB90 managed; the cache reset with `imp->Analyse`):
  - `HiddenWhenDisabled`; `HiddenWithoutProfile` (net N1); `HiddenForUnmanagedProfile` (SE50 with no data entry).
  - `ComputingThenValue`: SIG50, F.Cu, 150876 → first `Update` is Visible with "…" and no Meter; after `WaitIdle()` the value is within 2 % of 50, Zone GREEN, Title "SE50 · F.Cu", TargetText "50 Ω ± 10%".
  - `DiffPairUsesGap`: USB_D+ / USB_D−, F.Cu, 135636, gap 152400, DiffPair → within 2 % of 90.
  - `LayerSwitchChangesValue`: same width on In2.Cu → the value differs from the F.Cu one by > 1 %.
  - `PrewarmFillsCache`: after the recompute (rows non-zero), `Prewarm` + `WaitIdle()` → `cache.Get( key for the SE50 F.Cu row )` has a value without scheduling.
- [ ] **Steps 2–4:** fail → implement → `$T … -t ImpedanceRoutingMeter` passes.
- [ ] **Step 5: Commit** `Impedance 12/14: routing impedance meter logic (cached, managed profiles only)`

### Task 13: Meter drawing and the router hook

**Files:**
- Create: `pcbnew/impedance/impedance_status_view_item.{h,cpp}` (`IMPEDANCE_STATUS_VIEW_ITEM : public EDA_ITEM`, `SetDisplay( const IMPEDANCE_ROUTING_DISPLAY& )`). Layers as `TUNING_STATUS_VIEW_ITEM`: `LAYER_UI_START` for the drop shadow, `+1` for the content. Content: line 1 Title; line 2 ValueText in the zone colour plus TargetText; line 3 a bar `glyphWidth × 25` wide with the tolerance band and the marker. Drawn below-right of the cursor.
- Modify `pcbnew/router/router_tool.{h,cpp}`:
  - Members `std::unique_ptr<IMPEDANCE_STATUS_VIEW_ITEM> m_impedanceItem` and `std::unique_ptr<IMPEDANCE_ROUTING_METER> m_impedanceMeter`; methods `void updateImpedanceMeter()`, `void hideImpedanceMeter()`, and public `void RefreshImpedanceMeter()` (a no-op unless routing).
  - Calls: at the end of a successful `prepareInteractive` (Prewarm + show); in `performRouting` after every `m_router->Move(…)`, layer switch and size change; in `finishInteractive` (hide: `view()->Remove`).
  - Only when `dynamic_cast<PCB_EDIT_FRAME*>( frame() )`, so the footprint editor is unaffected.
  - State: nets from `m_router->GetCurrentNets()` (`NET_HANDLE` = `NETINFO_ITEM*`); layer from `m_iface->GetBoardLayerFromPNSLayer( m_router->GetCurrentLayer() )`; DiffPair = `Mode() == PNS::PNS_MODE_ROUTE_DIFF_PAIR`; width = `Sizes().DiffPairWidth()` or `TrackWidth()`; gap = `Sizes().DiffPairGap()`.
- Modify: `pcbnew/pcb_edit_frame_impedance.cpp` (the ready callback also calls `ROUTER_TOOL::RefreshImpedanceMeter` via `CallAfter`), `pcbnew/widgets/pcb_impedance_panel.cpp` (the routing-meter check box writes `impedance.show_routing_meter`).

- [ ] **Step 1:** `$B pcbnew_kiface`, `$B pcbnew`, `$B qa_pcbnew` → exit 0. If the link fails because `pnsrouter` can't see the view item, move it to `pcbnew/router/` and `PCBNEW_PNS_SRCS`.
- [ ] **Step 2: Router suites.** `$T … qa_pcbnew -t 'PNS*:PnsWalkaroundArcs:PnsRotatedFrame:PnsRotatedRouting'` → `*** No errors detected`.
- [ ] **Step 3: GUI check** (best effort; the Task 11 scratch setup). `xdotool key Home` (zoom to fit), then move the mouse to the canvas centre (`xdotool search --name "PCB Editor" getwindowgeometry`); the SIG50 F.Cu track crosses the board centre. Then `xdotool key x; xdotool mousemove_relative 150 40; sleep 3; import -window root $SCR/t13.png`.
  - Expected: a box near the cursor reading "SE50 · F.Cu", ≈ "50.x Ω", "50 Ω ± 10%", with a green bar. If routing didn't start under Xvfb, say so in the report; the manual recipe covers it.
- [ ] **Step 4: Commit** `Impedance 13/14: live impedance meter next to the cursor while routing`

## Finish

### Task 14: Suites, notes, push

**Files:**
- `kicad-custom/scripts/build.sh`: in the `--tests` filters, qa_pcbnew gains `:BoardImpedance:Impedance*`, and qa_common gains `:StackupImpedance:TranslineFieldSolver`.
- `kicad-custom/AGENTS.md`: Current status bullet for feature 2 (branch, phases 1–4 built, awaiting review, the adapter API for features 3/5).
- `kicad-custom/docs/roadmap.md`: row 2 → "phases 1–4 built <date of the run>, awaiting Gabriel's review".

- [ ] **Step 1: Full suites.** Rebuild `qa_pcbnew` and `qa_common`, then run both whole into `build/final-*.log`. `grep -ho 'error: in "[^"]*"' build/final-*.log | sort -u | diff build/baseline-failures.txt -`. Expected: no new names, and every `StackupImpedance`, `ProjectFile`, `BoardImpedance` and `Impedance*` test passing.
- [ ] **Step 2: PNS and DRC.** `-t 'PNS*:PnsWalkaroundArcs:PnsRotatedFrame:PnsRotatedRouting'` and `-t 'DRC*'` → `*** No errors detected`.
- [ ] **Step 3: Format check.** `git diff 10.0.8 -- common/project/tuning_profiles.cpp include/project/tuning_profiles.h` → empty. `git diff custom/10.0 --stat -- '*.kicad_pcb'` lists only `qa/data/pcbnew/impedance/`.
- [ ] **Step 4: Notes and commit.** Update the three files; commit `Impedance 14/14: test filters, notes`.
- [ ] **Step 5: Push.** `git push origin feature/impedance-profiles`. Expected: the remote updates. Do not merge or install.
- [ ] **Step 6: Report to Gabriel:** the changes, the limitations, and this manual recipe.

  Limitations: kicad-cli doesn't recompute; arcs couple only when concentric; JLC04161H-7628 has no recorded calculator runs yet; the meter icon is borrowed.

  Recipe:
  1. Run `kicad-custom --build-tree pcbnew` and open a 6-layer board. In Board Setup ▸ Physical Stackup, enter JLC06161H-3313 with the calculator's εr (3313 = 4.3).
  2. View ▸ Panels ▸ Impedance; + New "SE50", Single, 50 Ω. Expected: F.Cu ≈ 0.151 mm, inner stripline ≈ 0.142 mm, "✓".
  3. In Board Setup ▸ Net Classes, give a netclass the SE50 profile. Route one of its nets. Expected: the cursor meter is green at ≈ 50 Ω, and its track width is the profile's.
  4. Change the L1–L2 prepreg to 0.12 mm, then OK. Expected: an info bar and a panel banner "Stackup changed: F.Cu 0.151 → 0.17x mm".
  5. Set the minimum track width to 0.2 mm. Expected: the F.Cu row shows "✗ min", and its tooltip gives the needed width and ≈ 43 Ω at 0.2 mm.
  6. Type 0.2 mm into an In2 width. Expected: locked, "✗ tol"; untick W lock → it returns to ≈ 0.142 mm.
  7. Select a few tracks. Expected: bars per net/layer/width; a USB pair shows Zdiff.
  8. Save, then open the `.kicad_pro`: the `tuning_profiles` hold the widths, and `kicad_custom_impedance` holds the extras. A project that never used the panel has no such key.
