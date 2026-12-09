# Feature 3: Return-path (reference-plane) DRC — design summary, questions, plan

Status: **approved with all defaults** (Gabriel, 2026-12-09). Branch `feature/return-path-drc` from `custom/10.0`.
Inputs: roadmap item 3, `kicad-custom/AGENTS.md` working rules, the upstream research
(`scratchpad/research/feature-3-return-path-drc.md`), feature 2's design (`scratchpad/2026-12-09-impedance-panel-design.md`).
Upstream: `return_path` exists only on master (v11), only for net-chain members, against one named layer, with zero
margin, inside the matched-length provider. It can't be cherry-picked (it needs the net-chain model).

## 1. Design summary

**What Gabriel gets**
- A custom-rule constraint `return_path`, for any net or netclass:
  `(rule "HS return path" (condition "A.NetClass == 'HS'") (constraint return_path (net "GND") (stitch_distance 1mm)))`.
  Every option is optional: `(layer "In1.Cu")` (repeatable; names the planes instead of finding them), `(net "GND*")`
  (which plane nets count; default any), `(margin 0.3mm)` or `(margin_factor 2)` (default 3 × h), `(stitch_distance
  1mm)` (turns on the layer-change check). The rule-level `(layer ...)` and `(severity ...)` work as for any rule.
- **Gap check.** For each matched track or arc, on each of its reference planes, the copper plus a margin on each side
  (default 3 × h, where h = the stackup thickness between the track's layer and that plane) must lie over the plane's
  fill. Flagged: gaps under the copper, and plane edges or splits inside the margin. Not flagged: holes only in the
  margin band, such as another net's antipad (Q5), and the net's own via antipads (the stitching check covers those).
- **Stitching check** (with `stitch_distance`). It runs at each via or TH pad where the net changes layer and its
  nearest plane changes. If both planes are on the same net, a via or TH pad of that net joining both planes must be
  within the distance (centre to centre). If they are on different nets (GND→PWR), a 2-pad part joining the two nets
  must be within the distance (Q3).
- **Two DRC items** with their own severities in Board Setup → Violation Severity → Signal Integrity: **Return path
  gap** (`return_path_gap`) and **Missing return-path stitching** (`return_path_stitching`), default warning (Q4).
- **Markers.** One per contiguous gap, at its centre on the track's layer, with the gap's outline drawn and text naming
  the plane layer, net, margin and h. One per unstitched via. The Custom Rules page gets a help row, an example and
  autocomplete. `kicad-cli pcb drc` reports the same.
- **Which planes count.** Per track and layer, the first that applies: the rule's `(layer)`s; else the top and bottom
  references in the track's netclass tuning-profile row (feature 2's panel fills these; in stock 10 it's Board Setup →
  Tuning Profiles); else the nearest copper layer above and below that has a zone under the track. A stripline is
  checked against both planes (Q2).

**Approach.** The research's recommendation, changed in four places.
- Kept: one standalone provider for all nets. It ports upstream's coverage logic (a fill union per layer and net,
  subtract, union-find grouping; 9204d21cac, 8d906eda21, 9ce11e3ba0) and adds the margin, own-via exemption, automatic
  references and stitching. Bad layer names and unknown sub-options are parse errors (upstream #25845: silent).
- Change 1: stitching is a `return_path` sub-option, not a separate `return_via` constraint. v11 skips unknown
  `return_path` sub-options but rejects unknown constraint types, and the spec asks for one constraint. The two DRC
  items still give separate severities.
- Change 2: the fallback reference is the nearest layer with a zone under the track, not "adjacent copper". On 6 layers
  the adjacent layer is often a signal layer, which would flag every stripline.
- Change 3: each track is compared only with the plane near it (outlines clipped to its box, minus nearby holes), not a
  whole-layer boolean per track, on the DRC thread pool. Change 4: the Q5 rule for voids in the margin band.

**Feature 2.** Not needed to start or ship. h comes from the board stackup (`BOARD::GetStackupOrDefault()`), the input
feature 2's calculator uses, and the references come from the tuning-profile rows feature 2 writes. Its board-facing
adapter (phase 2) isn't written yet: `worktrees/impedance` has only the core `stackup_impedance.h` (16304d9b02,
`STACKUP_IMPEDANCE::Analyse`/`SolveWidth` over a plain `IMPEDANCE_STACKUP`), so `GetReferenceLayers( PCB_LAYER_ID ) →
(top, bottom)` is taken from the design doc; Task 7 shares h once the adapter lands. Request to feature 2:
`GetReferenceLayers` should take the netclass or item (references are stored per profile).

**Compatibility**
- `.kicad_pcb`: no change. Without a `return_path` rule nothing new runs, so DRC is identical to upstream.
- `.kicad_pro`: `rule_severities` gains the two item keys; stock 10 ignores them (and resets them if it saves).
- `.kicad_dru` using `return_path`: stock 10 reports a rules syntax error and won't run DRC until the rule is commented
  out. Stock v11 loads it: `(layer)` and `(net)` mean the same, our other options are skipped, and v11 checks only
  net-chain members, with zero margin.
- Item keys differ from v11's `net_chain_return_path`. If feature 4 backports upstream's net-chain DRC, drop its
  `checkReturnPath` so `return_path` has one owner.

**Risks.** False markers: BGA via fields under a track are real perforations and are flagged; a stray pour between
track and plane becomes the reference (fix: name the layer or set the profile row). Speed on large boards (measured in
Task 8, target under 5 s added). Stock 10 can't run DRC with these rules (see Compatibility).

**Size.** ≈850 product lines (provider ≈400, helpers ≈250, plumbing/help/UI ≈200) + ≈750 test lines; 9 tasks, 5 phases.

## 2. Questions for Gabriel

"Defaults are fine" approves all five.

1. **Token.** Reuse upstream v11's `return_path` name, with our syntax as a superset?
   - **Proposed default: yes.** One name, and v11 can still load the rule file (there it only checks net chains, with no
     margin).
   - Alternative: a fork-only name, which v11 would reject.
2. **Stripline.** When a track has a plane above and below, must both be intact?
   - **Proposed default: both.** A gap in either plane shifts Z0 and splits the return current. Naming one `(layer)`
     checks only that one.
3. **GND→PWR at a layer change.** When the two planes are different nets, what counts as stitching?
   - **Proposed default: a 2-pad part (a stitching or decoupling cap) with one pad on each net, within
     `stitch_distance`; anything else is flagged.** It's the usual fix. "Always flag" would leave every F→B hop on a
     GND/PWR 4-layer board marked for good.
4. **Defaults.**
   - **Proposed default: warning for both items, and the check runs only where a custom rule asks for it.** Netclasses
     with an impedance profile get no automatic check, so existing boards gain no markers.
5. **Voids beside a track.** A hole in the plane inside the 3 × h band but not under the copper (typically another
   net's via antipad):
   - **Proposed default: not flagged.** Plane edges and splits inside the band are flagged, and anything under the
     copper always is. Otherwise every track that passes a via field gets markers.

---

# 3. Return-Path DRC Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A `return_path` custom-rule constraint and a DRC provider that flags tracks not over their reference plane
(gap plus 3 × h margin) and layer changes with no stitching via or cap nearby.

**Architecture:**
- Pure helpers in `pcbnew/drc/drc_return_path.{h,cpp}`: dielectric gap, plane near a box, uncovered region, grouping,
  reference resolution. They are unit-tested on their own.
- One provider, `pcbnew/drc/drc_test_provider_return_path.cpp`, evaluates rules per track, builds the reference planes
  once, runs the coverage per track on the thread pool, groups and reports, then checks stitching at vias and TH pads.
- Rule plumbing (constraint type, parser branch, keywords) and two DRC items, both additive.

**Tech Stack:** C++20 KiCad 10.0.8 pcbnew DRC engine, `SHAPE_POLY_SET` (Clipper2), `thread_pool`, Boost.Test
(`qa_pcbnew`).

**Spec:** roadmap item 3 (`kicad-custom/docs/roadmap.md`), sections 1–2 of this document with Gabriel's answers, and
the research `scratchpad/research/feature-3-return-path-drc.md`. If an answer differs from a default, change the tests
named in that question's task (Q1 Task 1, Q2/Q5 Task 5, Q3 Task 6, Q4 Task 2) before coding.

## Global Constraints

- Base `custom/10.0` (d30d5b7255); branch `feature/return-path-drc`; worktree `~/Documents/Project/KiCAD-Mods/worktrees/return-path`, build dir `build/`.
- Build only through `../nice-build.sh kicad-custom/scripts/build.sh --no-install --target <t>`. Never install anywhere (the install to `~/opt/kicad-custom` comes after Gabriel's review). Never touch `~/opt/kicad-rotgrid`.
- Default behaviour identical to upstream: with no `return_path` rule the provider returns before doing any work and no markers appear (spec: "default behaviour must not change for existing designs").
- Default margin = 3 × h, h = everything in the stackup between the track's copper layer and the reference copper layer (spec: "default 3× dielectric height").
- The stitching distance is set by the rule (spec: "within a set distance"). There is no built-in default distance.
- File formats: no `.kicad_pcb` change. The `.kicad_dru` syntax is a superset of upstream v11's `(constraint return_path (layer …) (net …))`.
- New enum values go at the end of `DRC_CONSTRAINT_T` and `PCB_DRC_CODE`. Edits to upstream files are additive hunks only.
- Shared caches (planes, exempt discs) are built before the parallel loop and read-only inside it. Per-item work runs on `GetKiCadThreadPool()`.
- User-visible strings use `_()`. New files carry KiCad's standard GPL header.
- Test runs: `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t <Suite>`. Pass means "*** No errors detected".

## Review Focus

- **A track ending on its own via.** The antipad under the track end must give no marker (upstream false-flags it).
  Test `OwnViaAntipadExempt`, Task 5.
- **Arcs.** A curved track over a slot is flagged exactly like a straight segment. Test `ArcOverSlotFlagged`, Task 5.
- **A layer the board doesn't have.** A rule naming such a layer (`In3.Cu` on 4 layers) gives a visible marker, never a
  silent zero (upstream #25845). Test `DisabledReferenceLayerReported`, Task 5.
- **Zones not filled when DRC runs** (refill unticked). Zone outlines are used instead, so slots are still found. Test
  `UnfilledZoneUsesOutline`, Task 5.
- **The graphical rule editor.** Opening the rules in 10.0's DRC rule editor and saving keeps the `return_path` text
  unchanged. Test `RuleEditorKeepsText`, Task 1.

## File structure

| File | Responsibility |
|---|---|
| `common/drc_rules.keywords` | + `margin`, `margin_factor`, `net`, `return_path`, `stitch_distance` (alphabetical) |
| `pcbnew/drc/drc_rule.h` | `RETURN_PATH_CONSTRAINT`; option fields on `DRC_CONSTRAINT` |
| `pcbnew/drc/drc_rule_parser.{h,cpp}` | `parseReturnPathOptions()`; type lists |
| `pcbnew/drc/drc_item.{h,cpp}`, `pcbnew/board_design_settings.cpp` | two items, default severity warning |
| `pcbnew/drc/drc_return_path.{h,cpp}` (new) | geometry and reference helpers (`namespace RETURN_PATH`) |
| `pcbnew/drc/drc_test_provider_return_path.cpp` (new) | provider: gather, coverage, stitching, report |
| `pcbnew/drc/drc_engine.cpp` | show-match domain for the new constraint |
| `pcbnew/dialogs/panel_setup_rules.cpp`, `pcbnew/drc/rule_editor/drc_re_custom_rule_panel.cpp`, `panel_setup_rules_help_2constraints.md`, `panel_setup_rules_help_9more_examples.md` (+ the `.h` files CMake regenerates) | autocomplete, help |
| `pcbnew/CMakeLists.txt`, `qa/tests/pcbnew/CMakeLists.txt` | new sources and tests |
| `qa/tests/pcbnew/drc/test_drc_return_path_rules.cpp` (new) | suite `DRCReturnPathRules` |
| `qa/tests/pcbnew/drc/test_drc_return_path.cpp` (new) | `RETURN_PATH_FIXTURE`; suites `DRCReturnPathGeometry`, `DRCReturnPathRefs`, `DRCReturnPath`, `DRCReturnPathStitch` |
| `kicad-custom/scripts/build.sh`, `kicad-custom/AGENTS.md`, `kicad-custom/docs/roadmap.md` | test filter, status |

---

## Phase 0 — Setup

### Task 0: Worktree, baseline, plan in the fork

**Files:** Create `kicad-custom/docs/plans/2026-12-09-return-path-drc.md` (this document).

- [ ] **Step 1: Create the worktree**

  ```bash
  git -C ~/Documents/Project/KiCAD-Mods/kicad-source-mirror worktree add \
      ../worktrees/return-path -b feature/return-path-drc custom/10.0
  cd ~/Documents/Project/KiCAD-Mods/worktrees/return-path
  ```

- [ ] **Step 2: Build the test binary.** Run `../nice-build.sh kicad-custom/scripts/build.sh --no-install --target qa_pcbnew`.
  Expected: exit 0. The first build configures; it takes about 25 min cold, less with the shared ccache.
- [ ] **Step 3: Record the baseline.** Run
  `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew --report_level=short 2>&1 | tee <scratch>/return-path-baseline.log`.
  Expected: a log that lists any test that already fails on `custom/10.0`. Later tasks compare against it.
- [ ] **Step 4: Commit the plan.** Copy this file to `kicad-custom/docs/plans/2026-12-09-return-path-drc.md`, then
  `git commit -m "Return-path DRC 0/8: plan"`.

---

## Phase 1 — Rule syntax and DRC items (reviewable: the rule parses, the items show in Board Setup; nothing checks yet)

### Task 1: `return_path` constraint and parser

**Files:**
- Modify: `common/drc_rules.keywords`; `pcbnew/drc/drc_rule.h` (enum end, fields after `m_ImplicitMin`); `pcbnew/drc/drc_rule_parser.h`; `pcbnew/drc/drc_rule_parser.cpp` (type switch near 526, both type lists near 507/562, new branch beside `MIN_RESOLVED_SPOKES_CONSTRAINT`); `qa/tests/pcbnew/CMakeLists.txt` (near 160)
- Create/Test: `qa/tests/pcbnew/drc/test_drc_return_path_rules.cpp`

**Interfaces:**
- Produces:
  ```cpp
  enum DRC_CONSTRAINT_T { /* … */ SOLDER_MASK_SLIVER_CONSTRAINT, RETURN_PATH_CONSTRAINT };
  // DRC_CONSTRAINT, public, default member initialisers:
  LSET     m_ReferenceLayers;               // (layer …), OR'd; empty = resolve automatically
  wxString m_ReferenceNet;                  // (net …), wildcard; empty = any net (upstream's name)
  int      m_ReturnMargin = -1;             // (margin …) in IU; -1 = use the factor
  double   m_ReturnMarginFactor = 3.0;      // (margin_factor …), × h
  int      m_StitchDistance = 0;            // (stitch_distance …) in IU; 0 = no stitching check
  void DRC_RULES_PARSER::parseReturnPathOptions( DRC_CONSTRAINT& aConstraint );   // private
  ```
  The provider reads these fields through `constraint.GetParentRule()->FindConstraint( RETURN_PATH_CONSTRAINT )`.
  `EvalRules` doesn't copy them, so `drc_engine.cpp` stays unchanged.

- [ ] **Step 1: Write the failing tests** (suite `DRCReturnPathRules`). Use a helper
  `parse( text, reporter ) → std::vector<std::shared_ptr<DRC_RULE>>` that calls
  `DRC_RULES_PARSER( text, "test" ).Parse( rules, &reporter )` with a `WX_STRING_REPORTER`.

  ```cpp
  // ParsesFullSyntax
  auto rules = parse( R"((version 1) (rule rp (condition "A.NetClass == 'HS'")
      (constraint return_path (layer "In1.Cu") (layer "In2.Cu") (net "GND*")
                              (margin_factor 2.5) (stitch_distance 1mm))))", rep );
  BOOST_REQUIRE_EQUAL( rules.size(), 1 );
  auto c = rules[0]->FindConstraint( RETURN_PATH_CONSTRAINT );
  BOOST_REQUIRE( c );
  BOOST_CHECK( c->m_ReferenceLayers == LSET( { In1_Cu, In2_Cu } ) );
  BOOST_CHECK_EQUAL( c->m_ReferenceNet, wxS( "GND*" ) );
  BOOST_CHECK_CLOSE( c->m_ReturnMarginFactor, 2.5, 1e-9 );
  BOOST_CHECK_EQUAL( c->m_ReturnMargin, -1 );
  BOOST_CHECK_EQUAL( c->m_StitchDistance, pcbIUScale.mmToIU( 1.0 ) );
  BOOST_CHECK( !rep.HasMessageOfSeverity( RPT_SEVERITY_ERROR ) );
  ```

  The other cases, one test each:

  | Test | Constraint text | Assertions |
  |---|---|---|
  | `DefaultsWhenBare` | `(constraint return_path)` | layers empty, net empty, margin −1, factor 3.0, stitch 0, no error |
  | `AbsoluteMargin` | `… (margin 0.3mm))` | `m_ReturnMargin == mmToIU(0.3)` |
  | `UpstreamSyntaxParses` (Q1) | `(constraint return_path (layer "B.Cu") (net "GND"))` | layers `{B_Cu}`, net `GND`, no error |
  | `BadLayerIsError` | `(layer "In9.Cuu")` | error reported; message contains `Unrecognized layer` |
  | `UnknownOptionIsError` | `(foo 1)` | error reported |
  | `MarginAndFactorExclusive` | `(margin 0.3mm) (margin_factor 2)` | error reported |
  | `MinMaxRejected` | `(min 1mm)` | error reported |
  | `RuleEditorKeepsText` | the `ParsesFullSyntax` rule | `DRC_RULE_LOADER().LoadFromString( text )` gives 1 entry with `panelType == CUSTOM_RULE`; `DRC_RULE_SAVER().GenerateRulesText( entries )` contains `(margin_factor 2.5)` and `(stitch_distance 1mm)` |

- [ ] **Step 2: Run and see it fail.** Build `qa_pcbnew` (command as in Task 0). Expected: a compile error, `'RETURN_PATH_CONSTRAINT' was not declared`.
- [ ] **Step 3: Implement.**
  - Add the keywords.
  - Add `case T_return_path: c.m_Type = RETURN_PATH_CONSTRAINT;` and add `return_path` to both "expected" type lists.
  - The new branch calls `parseReturnPathOptions( c )`, then `AddConstraint`. It loops over `( … )` clauses:
    - `layer`: `parseLayer( &src )`, OR'd into `m_ReferenceLayers`.
    - `net`: a string or symbol.
    - `margin` and `stitch_distance`: `parseExpression()` plus `parseValueWithUnits()`. `stitch_distance` must be
      greater than 0.
    - `margin_factor`: a `DSN_NUMBER` read with `strtod`, which must be 0 or more. (`parseValueWithUnits` returns an
      int and would truncate 2.5.)
    - Anything else: `expected( "layer, net, margin, margin_factor or stitch_distance" )`.
    - After the loop, if both margin and margin_factor were seen: report
      `"return_path takes margin or margin_factor, not both."`
- [ ] **Step 4: Run and see it pass.** Run `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t DRCReturnPathRules`. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit** with `git commit -am "Return-path DRC 1/8: return_path rule syntax"` (add the new test file first).

### Task 2: DRC items, severities, Board Setup help and autocomplete

**Files:**
- Modify:
  - `pcbnew/drc/drc_item.h` (enum end; `DRCE_LAST`; two statics)
  - `pcbnew/drc/drc_item.cpp` (definitions; `allItemTypes` after `diffPairUncoupledLengthTooLong`; `Create()` cases)
  - `pcbnew/board_design_settings.cpp` (near 210)
  - `pcbnew/drc/drc_engine.cpp` (`getShowMatchDomainSpec`, near 2696)
  - `pcbnew/dialogs/panel_setup_rules.cpp`: `isConstraintTypeToken` near 475; the option tokens near 684; the
    constraint list near 700
  - `pcbnew/drc/rule_editor/drc_re_custom_rule_panel.cpp` (near 272)
  - `pcbnew/dialogs/panel_setup_rules_help_2constraints.md` and `…_9more_examples.md`
- Test: `qa/tests/pcbnew/drc/test_drc_return_path_rules.cpp`

**Interfaces:**
- Produces:
  - `DRCE_RETURN_PATH_GAP` and `DRCE_RETURN_PATH_STITCHING`, appended, with `DRCE_LAST = DRCE_RETURN_PATH_STITCHING`.
  - `DRC_ITEM::returnPathGap`: title `_HKI( "Return path gap" )`, key `return_path_gap`.
  - `DRC_ITEM::returnPathStitching`: title `_HKI( "Missing return-path stitching" )`, key `return_path_stitching`.

- [ ] **Step 1: Write the failing tests** (in `DRCReturnPathRules`):

  ```cpp
  // ItemsRegistered
  BOOST_CHECK_EQUAL( DRC_ITEM::Create( DRCE_RETURN_PATH_GAP )->GetSettingsKey(), wxS( "return_path_gap" ) );
  BOOST_CHECK_EQUAL( DRC_ITEM::Create( wxS( "return_path_stitching" ) )->GetErrorCode(), DRCE_RETURN_PATH_STITCHING );
  // DefaultSeverityWarning (Q4)
  BOARD board;
  BOOST_CHECK_EQUAL( board.GetDesignSettings().GetSeverity( DRCE_RETURN_PATH_GAP ), RPT_SEVERITY_WARNING );
  BOOST_CHECK_EQUAL( board.GetDesignSettings().GetSeverity( DRCE_RETURN_PATH_STITCHING ), RPT_SEVERITY_WARNING );
  // ItemsHaveSeverityControls: both codes appear in DRC_ITEM::GetItemsWithSeverities()
  ```

- [ ] **Step 2: Run and see it fail.** Expected: a compile error, `'DRCE_RETURN_PATH_GAP' was not declared`.
- [ ] **Step 3: Implement.**
  - Show-match domain: `RETURN_PATH_CONSTRAINT` → `ROUTING_ITEMS`.
  - Autocomplete: `return_path` in both constraint lists; after `(constraint return_path (` offer
    `layer|margin|margin_factor|net|stitch_distance`.
  - Help row: `return_path` | `layer/net/margin/margin_factor/stitch_distance` | "Checks that tracks run over a
    reference-plane fill, with a margin on each side (default 3 × the dielectric height to that plane), and, with
    `stitch_distance`, that a stitching via (or a capacitor, between different plane nets) is near every layer change
    that changes the plane."
  - Example (9more_examples): the `HS return path` rule from section 1.
  - Let the build regenerate the two `.h` files, and commit them.
- [ ] **Step 4: Run and see it pass.** Run `… -t DRCReturnPathRules`. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit:** `git commit -am "Return-path DRC 2/8: DRC items, severities, rules help"`.

---

## Phase 2 — Gap check (reviewable: spec tests "plane split / void flagged" and "fully over plane clean"; Gabriel can try it)

### Task 3: Geometry helpers and the test fixture

**Files:**
- Create: `pcbnew/drc/drc_return_path.h`, `pcbnew/drc/drc_return_path.cpp`; `qa/tests/pcbnew/drc/test_drc_return_path.cpp`
- Modify: `pcbnew/CMakeLists.txt` (DRC source list near 320); `qa/tests/pcbnew/CMakeLists.txt`

**Interfaces:**
- Produces (`namespace RETURN_PATH`):
  ```cpp
  // Sum of every stackup sublayer strictly between the two copper layers (dielectrics and copper between them), IU.
  // Order-independent; 0 if equal or not in the stackup.
  int DielectricGap( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aSignal, PCB_LAYER_ID aRef );

  class REFERENCE_PLANE   // zones on aLayer: not rule areas, not teardrops, net name matching aNetPattern (empty = any)
  {
  public:
      REFERENCE_PLANE( const BOARD& aBoard, PCB_LAYER_ID aLayer, const wxString& aNetPattern );
      bool           IsEmpty() const;
      SHAPE_POLY_SET FillNear( const BOX2I& aBox ) const;    // == union of fills ∩ aBox
      SHAPE_POLY_SET OuterNear( const BOX2I& aBox ) const;   // == same with every hole filled ∩ aBox
  };

  // Pieces of aRequired − FillNear(box) that touch aCopper or stick out of OuterNear(box) (Q5); pieces narrower
  // than 10 µm in x or y are dropped as arc-approximation noise. box = aRequired.BBox().
  SHAPE_POLY_SET UncoveredRegion( const SHAPE_POLY_SET& aCopper, const SHAPE_POLY_SET& aRequired,
                                  const REFERENCE_PLANE& aPlane );

  // Upstream's union-find: polygons touching after a 1 IU inflate share a group. Returns indices per group.
  std::vector<std::vector<int>> GroupTouching( const std::vector<SHAPE_POLY_SET>& aRegions );
  ```
- `REFERENCE_PLANE` internals:
  - Take each zone's `GetFill( layer )` when it has outlines; otherwise take `*Outline()` (board coordinates in
    10.0.8).
  - Merge them with `BooleanAdd`, then `Simplify()`. The result is outlines with holes, not fractured.
  - Keep one entry per polygon: its outline and bbox, plus each hole with its bbox.
  - `FillNear` = for each polygon whose bbox meets the box: (outline ∩ box) − (the holes whose bbox meets the box).
  - Never do a whole-layer boolean per track.
- Produces for Tasks 4–6, in the test file:
  ```cpp
  struct RETURN_PATH_FIXTURE   // BOARD with a project (m_settingsManager.LoadProject( "" ), SetProject), Edge.Cuts 0,0–60,40 mm
  {
      void       Stackup( const std::vector<double>& aDielectricsMm );   // copper layers = size()+1; top→bottom; m_HasStackup = true
      PCB_TRACK* Track( PCB_LAYER_ID, double x0, double y0, double x1, double y1, const wxString& aNet = "SIG", double aW = 0.2 );
      PCB_ARC*   Arc( PCB_LAYER_ID, VECTOR2D aStart, VECTOR2D aMid, VECTOR2D aEnd, const wxString& aNet = "SIG", double aW = 0.2 );
      PCB_VIA*   Via( double x, double y, const wxString& aNet, PCB_LAYER_ID aTop = F_Cu, PCB_LAYER_ID aBot = B_Cu );   // 0.6 / 0.3
      ZONE*      Zone( PCB_LAYER_ID, double x0, double y0, double x1, double y1, const wxString& aNet,
                       std::vector<BOX2D> aHolesMm = {} );
      FOOTPRINT* TwoPadPart( VECTOR2D aPad1, const wxString& aNet1, VECTOR2D aPad2, const wxString& aNet2 );   // SMD 0.6×0.6, F.Cu
      FOOTPRINT* ThPad( double x, double y, const wxString& aNet );       // PTH 1.0 / drill 0.6
      wxString   Rule( const wxString& aOptions, const wxString& aExtra = "" );
          // → (version 1)(rule rp (condition "A.NetName == 'SIG'") (constraint return_path <aOptions>) <aExtra>)
      struct HIT { int code; VECTOR2I pos; int layer; std::shared_ptr<DRC_ITEM> item; size_t pathShapes; };
      std::vector<HIT> Run( const wxString& aRules, bool aFill = true );
          // empty aRules → no rules file; else write it to a KI_TEST::SCOPED_TEMP_DIR and InitEngine it;
          // FillZones if aFill; BuildConnectivity; RunTests( MM, true, false ); keep only the two return-path codes,
          // sorted by (code, x); pathShapes = PCB_MARKER( item, pos ) after aPathGenerator.
      SETTINGS_MANAGER m_settingsManager; std::unique_ptr<BOARD> m_board;
  };
  int  Count( const std::vector<RETURN_PATH_FIXTURE::HIT>&, int aCode );
  #define CHECK_AT( hit, xMm, yMm )   // both coordinates within 0.05 mm
  ```

- [ ] **Step 1: Write the failing tests** (suite `DRCReturnPathGeometry`; all values in mm):

  | Test | Setup | Assertions |
  |---|---|---|
  | `DielectricGapFourLayer` | `Stackup( { 0.2, 1.0, 0.2 } )` | gap(F,In1) = gap(In1,F) = 0.2; gap(B,In2) = 0.2; gap(F,In2) = 1.2 + In1 copper thickness; gap(F,F) = 0 |
  | `PlaneFillNearMatchesClip` | GND zone (5,5)–(55,35) on In1, hole (25,18)–(27,22), unfilled | box (20,15)–(30,25): `FillNear` area = 92 mm² ± 0.01; `OuterNear` area = 100 mm² |
  | `PlaneNetPatternFilters` | In1: GND (5,5)–(29.5,35), PWR (30.5,5)–(55,35) | `"GND"` → 735 mm²; `""` → 1470 mm²; `"G*"` → 735 mm² |
  | `UncoveredUnderCopper` | copper rect x 10–50, y 19.9–20.1; required x 9.4–50.6, y 19.3–20.7; plane (5,5)–(55,35) with hole (25,18)–(27,22) | non-empty; bbox x 25–27, y 19.3–20.7 |
  | `EnclosedVoidBesideCopperIgnored` (Q5) | same, hole (25,20.4)–(27,22) | empty |
  | `PlaneEdgeInsideBandFlagged` | same, plane (5,5)–(55,20.5), no hole | non-empty; bbox y 20.5–20.7 |
  | `GroupTouchingMergesAdjacent` | rects A (0,0)–(1,1), B (1,0)–(2,1), C (5,5)–(6,6) | groups `{A,B}`, `{C}` |

- [ ] **Step 2: Run and see it fail.** Expected: a compile error, `drc/drc_return_path.h: No such file`.
- [ ] **Step 3: Implement** the four helpers as specified in Interfaces.
- [ ] **Step 4: Run and see it pass.** Run `… -t DRCReturnPathGeometry`. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit:** `git commit -m "Return-path DRC 3/8: geometry helpers and test fixture"`.

### Task 4: Reference-layer resolution

**Files:**
- Modify: `pcbnew/drc/drc_return_path.{h,cpp}`
- Test: `qa/tests/pcbnew/drc/test_drc_return_path.cpp`

**Interfaces:**
- Consumes: `DielectricGap`, `RETURN_PATH_FIXTURE`.
- Produces:
  ```cpp
  // Top first. aExplicit non-empty → those layers minus aSignalLayer (not checked against the board).
  // Else the item's netclass tuning-profile row for aSignalLayer (TUNING_PROFILE::m_TrackPropagationEntries,
  // defined refs only; board without project → skip). Else, walking LSET::CuStack() up and down from
  // aSignalLayer, the first layer with a zone (any net, not rule area, not teardrop) whose bbox meets aItem's bbox.
  std::vector<PCB_LAYER_ID> ResolveReferences( const BOARD& aBoard, const BOARD_CONNECTED_ITEM& aItem,
                                               PCB_LAYER_ID aSignalLayer, const LSET& aExplicit );
  // Smallest DielectricGap; upper one on a tie; UNDEFINED_LAYER if empty.
  PCB_LAYER_ID PrimaryReference( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aSignalLayer,
                                 const std::vector<PCB_LAYER_ID>& aRefs );
  // First zone on aLayer (not rule area, not teardrop, net matching aNetPattern) whose outline contains aPos.
  const ZONE* ReferenceZoneAt( const BOARD& aBoard, PCB_LAYER_ID aLayer, const VECTOR2I& aPos,
                               const wxString& aNetPattern );
  ```

- [ ] **Step 1: Write the failing tests** (suite `DRCReturnPathRefs`). Stackups:
  - 4-layer: `{ 0.2, 1.0, 0.2 }`.
  - 6-layer: `{ 0.1, 0.3, 0.2, 0.3, 0.1 }`, which gives h(In2,In1) = 0.3 and h(In2,In4) = 0.5 + In3 copper.

  Tracks go from (10,20) to (50,20).

  | Test | Setup | Expected |
  |---|---|---|
  | `MicrostripPicksNearestPlane` | 4L; In1 GND, In2 PWR (5,5)–(55,35) | F track → `{In1}`; B track → `{In2}` |
  | `StriplinePicksBothPlanes` | 6L; In1, In4 GND (5,5)–(55,35); In2 track | `{In1, In4}` (zone-less In3 skipped) |
  | `LocalPourBecomesReference` | as above + In3 GND (8,15)–(52,25) / instead (5,30)–(55,35) | `{In1, In3}` / `{In1, In4}` |
  | `ProfileRowWins` | 4L as first row; netclass `HS` with profile `HS50` (row: signal F.Cu, top UNDEFINED, bottom In2.Cu); `SIG` → `HS` via `SetNetclassPatternAssignment` + `SynchronizeNetsAndNetClasses( false )` | F track → `{In2}` |
  | `ExplicitLayersWin` | 4L; explicit `LSET( { In2_Cu } )` | `{In2}` |
  | `NoPlaneNoReference` | 4L, no zones | `{}` |
  | `PrimaryIsNearest` | 6L refs `{In1, In4}` for In2 | `PrimaryReference` → `In1_Cu` |
  | `ReferenceZoneAtFindsNet` | 4L In1 GND | at (30,20) → the GND zone; pattern `"PWR"` → nullptr |

- [ ] **Step 2: Run and see it fail.** Expected: a compile error, `'ResolveReferences' is not a member of 'RETURN_PATH'`.
- [ ] **Step 3: Implement** as specified in Interfaces.
- [ ] **Step 4: Run and see it pass.** Run `… -t DRCReturnPathRefs`. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit:** `git commit -m "Return-path DRC 4/8: reference-layer resolution"`.

### Task 5: Provider — gap check (spec tests 1 and 2)

**Files:**
- Create: `pcbnew/drc/drc_test_provider_return_path.cpp`
- Modify: `pcbnew/CMakeLists.txt`
- Test: `qa/tests/pcbnew/drc/test_drc_return_path.cpp`

**Interfaces:**
- Consumes: Task 1 fields, Task 2 codes, Tasks 3–4 helpers.
- Produces: the class `DRC_TEST_PROVIDER_RETURN_PATH : DRC_TEST_PROVIDER`, with `GetName()` returning `"return_path"`
  and registered with `DRC_REGISTER_TEST_PROVIDER`. It has private `checkCoverage()` and `checkStitching()`; the
  latter is an empty stub until Task 6.

- [ ] **Step 1: Write the failing tests** (suite `DRCReturnPath`). Pattern:

  ```cpp
  BOOST_FIXTURE_TEST_CASE( SlotUnderTrackFlagged, RETURN_PATH_FIXTURE )
  {
      Stackup( { 0.2, 1.0, 0.2 } );                            // h(F,In1) = 0.2 → margin 0.6
      PCB_TRACK* t = Track( F_Cu, 10, 20, 50, 20 );
      Zone( In1_Cu, 5, 5, 29.5, 35, "GND" );  Zone( In1_Cu, 30.5, 5, 55, 35, "GND" );
      auto hits = Run( Rule( R"((layer "In1.Cu"))" ) );
      BOOST_REQUIRE_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 1 );
      CHECK_AT( hits[0], 30.0, 20.0 );
      BOOST_CHECK_EQUAL( hits[0].layer, F_Cu );
      BOOST_CHECK( hits[0].item->GetMainItemID() == t->m_Uuid );
  }
  ```

  Every row below is one test case with the same pattern. Unless stated: 4-layer `{ 0.2, 1.0, 0.2 }`, a SIG track on
  F.Cu from (10,20) to (50,20), 0.2 mm wide. "Split" means GND zones (5,5)–(29.5,35) and (30.5,5)–(55,35) on In1.
  "Solid" means one GND zone (5,5)–(55,35).

  | Test | Planes / extra items | Rule options (`Rule(...)`) | Expected gaps, at |
  |---|---|---|---|
  | `NoRuleNoMarkers` | split | no rules (`Run( "" )`) | 0 |
  | `SolidPlaneClean` (spec) | solid In1 | `(layer "In1.Cu")` | 0 |
  | `SlotUnderTrackFlagged` (spec) | split | `(layer "In1.Cu")` | 1, (30.0, 20.0) |
  | `SplitToOtherNetFlagged` (spec) | GND (5,5)–(29.5,35) + PWR (30.5,5)–(55,35) | `(layer "In1.Cu") (net "GND")` | 1, (40.1, 20.0) |
  | `SplitToOtherNetAnyNet` | same | `(layer "In1.Cu")` | 1, (30.0, 20.0) |
  | `VoidUnderTrackFlagged` (spec) | solid with hole (25,18)–(27,22) | `` | 1, (26.0, 20.0) |
  | `VoidBesideTrackIgnored` (Q5) | solid with hole (25,20.4)–(27,22) | `` | 0 |
  | `MarginFollowsStackup` | GND (5,5)–(55,20.5) (plane edge 0.4 from copper) | `` / `(margin_factor 2.5)` / `(margin_factor 1.5)` / `(margin 0.3mm)` / `(margin 0)`; then `Stackup( { 0.1, 1.0, 0.2 } )` with `` | 1 / 1 / 0 / 0 / 0; then 0 |
  | `OwnViaAntipadExempt` (RF) | In1 and In2 solid GND; F (10,20)–(30,20), SIG via (30,20), B (30,20)–(50,20); zones filled | `` | 0 |
  | `ArcOverSlotFlagged` (RF) | split; `Arc( F_Cu, {20,20}, {30,22}, {40,20} )` instead of the track | `(layer "In1.Cu")` | 1, x 30.0 ± 0.05, y 21.5–22.5 |
  | `StriplineBothPlanes` (Q2) | 6L `{ 0.1, 0.3, 0.2, 0.3, 0.1 }`; In2 track; In1 solid; In4 split | `` / `(layer "In1.Cu")` | 1 at (30.0, 20.0), detail contains `In4.Cu` / 0 |
  | `IgnoreSeverityRuleSilent` | split | `(layer "In1.Cu")`, extra `(severity ignore)` | 0 |
  | `DisabledReferenceLayerReported` (RF) | solid | `(layer "In3.Cu")` | 1, detail contains `In3.Cu` and `not enabled` |
  | `NoPlaneFlagged` | no zones | `` | 1, detail contains `no reference plane` |
  | `UnfilledZoneUsesOutline` (RF) | split, `Run( …, false )` | `(layer "In1.Cu")` | 1, (30.0, 20.0) |
  | `MarkerShowsGapOutline` | split | `(layer "In1.Cu")` | `hits[0].pathShapes >= 4` |

- [ ] **Step 2: Run and see it fail.** Run `… -t DRCReturnPath`. Expected: the rows that expect 1 marker fail with
  `Count(...) == 0`, because no provider exists yet. `NoRuleNoMarkers`, `SolidPlaneClean` and the other 0-marker
  rows pass already.
- [ ] **Step 3: Implement `Run()` → `checkCoverage()`:**
  1. Return true early with `REPORT_AUX` if `!HasRulesForConstraintType( RETURN_PATH_CONSTRAINT )`, or if both codes'
     error limits are exceeded. Then call `reportPhase( _( "Checking return paths..." ) )`.
  2. **Gather** (single thread):
     - For each `PCB_TRACE_T` and `PCB_ARC_T`, get `c = EvalRules( RETURN_PATH_CONSTRAINT, t, nullptr, t->GetLayer() )`.
       Skip the item if there's no parent rule or the severity is ignore. Otherwise take the full constraint with
       `c.GetParentRule()->FindConstraint( RETURN_PATH_CONSTRAINT )`.
     - `refs = ResolveReferences( …, rc.m_ReferenceLayers )`.
     - If refs is empty: report a gap for the whole track, `"no reference plane above or below"`.
     - For each reference that isn't enabled on the board: report a gap for the whole track,
       `"reference layer %s is not enabled"`.
     - Otherwise create one JOB per (track, ref): `h = DielectricGap( stackup, layer, ref )` with
       `stackup = m_board->GetStackupOrDefault()`, and
       `margin = rc.m_ReturnMargin >= 0 ? rc.m_ReturnMargin : KiROUND( rc.m_ReturnMarginFactor * h )`.
     - Collect the plane keys (ref, `m_ReferenceNet`).
     - For each (net, ref), collect exempt discs: own-net vias and PTH pads that cross `ref` and sit inside a
       reference zone there (`ReferenceZoneAt`). The disc's base radius is
       `max( flashed on ref ? width/2 + clearance : 0, drill/2 + holeClearance )`. Clearance and hole clearance come
       from `EvalRules( CLEARANCE_CONSTRAINT / HOLE_CLEARANCE_CONSTRAINT, via, zone, ref ).Value().Min()`.
  3. **Planes:** build one `REFERENCE_PLANE` per key.
  4. **Per job, in parallel** (`submit_loop`):
     - `copper = TransformShapeToPolygon( layer, 0, maxError, ERROR_INSIDE )`.
     - `required` = the same with clearance = margin, minus the discs (base radius + margin, `ERROR_OUTSIDE`) that
       meet its bbox.
     - Store `UncoveredRegion( copper, required, plane )`.
  5. **Report** (single thread): group the pieces per (net, signal layer, ref, rule) with `GroupTouching`. Each group
     gives one `DRCE_RETURN_PATH_GAP`:
     - items: its tracks; position: the bbox centre of the union; layer: the signal layer;
     - `SetViolatingRule`;
     - detail: `(rule '%s'; %s on %s; margin %s = %s × h %s)`, or `margin %s` when absolute;
     - the path generator draws the union outlines as `SHAPE_T::SEGMENT` shapes with `SetPath`, as the creepage
       provider does.
- [ ] **Step 4: Run and see it pass.** Run `… -t DRCReturnPath`, then `… -t 'DRCReturnPath*'`. Expected: `*** No errors detected` for both.
- [ ] **Step 5: Commit:** `git commit -m "Return-path DRC 5/8: gap check provider"`.

---

## Phase 3 — Stitching (reviewable: spec test "layer change without a nearby stitching via flagged")

### Task 6: Stitching at layer changes

**Files:**
- Modify: `pcbnew/drc/drc_test_provider_return_path.cpp` (`checkStitching()`)
- Test: `qa/tests/pcbnew/drc/test_drc_return_path.cpp`

**Interfaces:**
- Consumes: `ResolveReferences`, `PrimaryReference`, `ReferenceZoneAt`, `m_StitchDistance`, and the fixture's `Via`,
  `ThPad` and `TwoPadPart`.

- [ ] **Step 1: Write the failing tests** (suite `DRCReturnPathStitch`; they count `DRCE_RETURN_PATH_STITCHING` only).
  - 6-layer: `Stackup( { 0.1, 0.3, 0.2, 0.3, 0.1 } )`; In1 and In4 solid GND (5,5)–(55,35); SIG F (10,20)–(30,20),
    through via (30,20), B (30,20)–(50,20). Rule: `Rule( "(stitch_distance 1mm)" )`.
  - 4-layer: `{ 0.2, 1.0, 0.2 }`; In1 GND and In2 PWR solid; the same SIG route.

  | Test | Stackup / extra | Expected stitch markers |
  |---|---|---|
  | `GndViaWithinDistanceClean` (spec) | 6L; GND through via (30.9,20) | 0 |
  | `GndViaTooFarFlagged` (spec) | 6L; GND via (33,20) | 1 at (30.0, 20.0); detail contains `In1.Cu` and `In4.Cu` |
  | `NoGndViaFlagged` (spec) | 6L; none | 1 at (30.0, 20.0) |
  | `ViaMissingOnePlaneIgnored` | 6L; GND blind via F→In1 at (30.9,20) | 1 |
  | `GndThPadCounts` | 6L; `ThPad( 30, 20.95, "GND" )` (0.95 mm away) | 0 |
  | `SharedPlaneNeedsNoVia` | 6L; SIG blind via F→In2 at (30,20); In2 (30,20)–(50,20) instead of B | 0 |
  | `NoStitchDistanceNoCheck` | 6L; rule `Rule( "" )`; no GND via | 0 |
  | `DifferentPlaneNetsFlagged` (Q3) | 4L GND/PWR | 1; detail contains `GND` and `PWR` |
  | `CapacitorBridgesPlanes` (Q3) | 4L; `TwoPadPart( {30,20.9}, "GND", {30,21.7}, "PWR" )` | 0 |
  | `CapacitorTooFarFlagged` (Q3) | 4L; pads (30,23) GND, (30,23.8) PWR | 1 |

- [ ] **Step 2: Run and see it fail.** Run `… -t DRCReturnPathStitch`. Expected: the five rows that expect 1 marker fail with `Count == 0`.
- [ ] **Step 3: Implement `checkStitching()`.**
  1. Take each `PCB_VIA` and each PTH `PAD` with a net. Find its connected tracks and arcs of the same net
     (`GetConnectivity()->GetConnectedItems`) and their layers. Skip it if fewer than 2 layers.
  2. For each layer pair (L1, L2), in `CuStack` order, with t1 and t2 tracks on those layers: evaluate the rule on t1
     and on t2 (each on its own layer). Keep the constraints that have `m_StitchDistance > 0`; the smallest distance
     wins. If none, skip the pair.
  3. `r1 = PrimaryReference( ResolveReferences( t1 … ) )`, and `r2` likewise. If either is undefined, skip (the gap
     check reports it). If `r1 == r2`, it passes.
  4. `n1` = the net of `ReferenceZoneAt( r1, pos, pattern )`, and `n2` likewise. If either is missing, skip.
  5. If `n1 == n2`, it passes when some via or PTH pad of that net is on both r1 and r2 within the distance (centre to
     centre).
  6. If `n1 != n2`, it passes when some footprint with exactly 2 pads, on nets {n1, n2}, has a pad within the distance.
  7. Report the first failing pair per via or pad and stop. The marker is `DRCE_RETURN_PATH_STITCHING` at the via, on
     L1, with items the via, t1 and t2. Detail:
     - same net: `(rule '%s'; no %s via joining %s and %s within %s[; nearest %s])`;
     - different nets: `(rule '%s'; planes change from %s to %s; no capacitor within %s)`.

  Precompute the stitch candidates per net once (vias and PTH pads; 2-pad parts by net pair); a linear distance scan is
  enough.
- [ ] **Step 4: Run and see it pass.** Run `… -t 'DRCReturnPath*'`. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit:** `git commit -m "Return-path DRC 6/8: stitching at layer changes"`.

---

## Phase 4 — Feature 2 hookup (only once feature 2's adapter is merged into `custom/10.0`)

### Task 7: Share h and references with the impedance adapter

**Precondition:** feature 2's phase 2 adapter is on `custom/10.0`. That adapter maps `BOARD_STACKUP` onto
`STACKUP_IMPEDANCE::IMPEDANCE_STACKUP` and offers the design doc's `GetReferenceLayers`. If it isn't there, skip this
task; nothing changes in behaviour, because both features already read the same stackup and the same tuning-profile
rows.

**Files:**
- Modify: `pcbnew/drc/drc_return_path.cpp` (`DielectricGap`)
- Test: `qa/tests/pcbnew/drc/test_drc_return_path.cpp`

- [ ] **Step 1: Rebase on the merged branch.** Run `git rebase custom/10.0`, then `… -t 'DRCReturnPath*'`. Expected: `*** No errors detected`.
- [ ] **Step 2: Write the failing test.** `ProfileFromImpedancePanelDrivesReferences`:
  - Build a 6-layer board with a single-ended profile for netclass `HS`, computed by feature 2's headless recompute
    (not hand-entered), whose In2.Cu row has references In1 and In4.
  - `ResolveReferences` for an In2 `HS` track returns `{In1_Cu, In4_Cu}`.
  - `DielectricGap( stackup, In2_Cu, In1_Cu )` equals the dielectric height the adapter used for that row.
- [ ] **Step 3: Implement.** Change `DielectricGap` to use the adapter's mapping:
  - It sums the `IMPEDANCE_STACKUP::Items` thicknesses between the two copper layers of the adapter's
    `BOARD_STACKUP` → `IMPEDANCE_STACKUP` mapping (metres → IU), so DRC and impedance read h from the same mapping.
  - `DielectricGapFourLayer` must stay green. If the two disagree, stop and report the numbers to Gabriel: impedance
    and DRC would be using different h.
  - Keep `ResolveReferences`' zone-based fallback either way (design summary, Change 2).
- [ ] **Step 4: Run and see it pass.** Run `… -t 'DRCReturnPath*'`. Expected: `*** No errors detected`.
- [ ] **Step 5: Commit:** `git commit -m "Return-path DRC 7/8: share h with the impedance adapter"`.

---

## Phase 5 — Finish

### Task 8: Suites, real-board check, notes

**Files:** Modify `kicad-custom/scripts/build.sh` (the `--tests` filter near 198: add `:DRCReturnPath*`),
`kicad-custom/AGENTS.md` (status), `kicad-custom/docs/roadmap.md` (row 3: "built, awaiting review").

- [ ] **Step 1: Run the router suite.** `KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew -t 'PNS*:PnsWalkaroundArcs:PnsRotatedFrame:PnsRotatedRouting'`. Expected: `*** No errors detected`.
- [ ] **Step 2: Run the whole `qa_pcbnew`** (DRC and everything else) and compare with the Task 0 baseline. Expected:
  the same failing test names as the baseline, nothing new, and every `DRCReturnPath*` test passing.
- [ ] **Step 3: Real board, headless.**
  - Build `kicad-cli`: `../nice-build.sh kicad-custom/scripts/build.sh --no-install --target kicad-cli`.
  - Copy one of Gabriel's 4-layer boards to a scratch folder. Add
    `(rule all (condition "A.NetClass != ''") (constraint return_path (stitch_distance 1mm)))` to its `.kicad_dru`.
  - Run `time kicad-custom/scripts/kicad-custom --build-tree kicad-cli pcb drc --severity-all --format json -o out.json board.kicad_pcb`.
  - Repeat without the rule.
  - Expected: the time difference is under 5 s, and the markers in `out.json` (`return_path_gap` and
    `return_path_stitching`) sit where a visual check confirms gaps. If over 5 s, profile before going on.
- [ ] **Step 4: Update the notes, and commit:** `git commit -am "Return-path DRC 8/8: test filter, notes"`.
- [ ] **Step 5: Stop and report** to Gabriel: what changed, the limitations (stock-10 rule-file incompatibility; the
  "nearest zone" fallback; stitching uses the primary plane only), and this manual recipe:
  1. Run `kicad-custom --build-tree pcbnew`.
  2. On a 4-layer board (F / In1 GND / In2 PWR / B), pour GND on In1. Cut a 1 mm slot in it under a track, then
     refill.
  3. Board Setup → Custom Rules: add
     `(rule rp (condition "A.NetName == '<your net>'") (constraint return_path (stitch_distance 1mm)))`.
     Leave out `(net "GND")` here: with it, a B.Cu track over the PWR plane would also get a gap marker.
  4. Run DRC. Expected: one "Return path gap" warning at the slot, with its outline drawn.
  5. Move the track over solid plane. Expected: the marker goes away.
  6. Add an F→B via. Expected: a "Missing return-path stitching" warning, because the planes change from GND to PWR.
  7. Put a capacitor between GND and PWR within 1 mm of the via. Expected: the warning goes away.
  8. Board Setup → Violation Severity: both items are listed under Signal Integrity.

**Execution:** subagent-driven is recommended. Tasks 3–6 depend on exact helper signatures, and a fresh reviewer per
task catches geometry mistakes early. A wrong gap check ships silently wrong DRC results.
