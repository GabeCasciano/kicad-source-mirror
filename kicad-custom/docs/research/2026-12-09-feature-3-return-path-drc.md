# Feature #3 (return-path DRC): research notes

Trees: `custom/10.0` @ d30d5b7255 (10.0.8 + rotated grid + rename); upstream/master @ d74cd5af30 (2026-12-09);
upstream/10.0 @ dcdc0f08d5 (10.0.9-rc1). Line numbers are master unless marked 10.0.8.

## TL;DR

Upstream's `return_path` constraint is **master-only (v11)**. It landed on 2026-05-12 inside the net-chain MR !2565.
It is narrow: only **net-chain members** are checked, against **one explicitly named reference layer**, with **zero
margin** (copper width only). There are no automatic reference layers, no dielectric-height margin, no stitching or
layer-change check, and vias and pads are ignored. It sits inside the matched-length provider and needs
`NETINFO_ITEM::GetNetChain()`, so it **can't be cherry-picked alone**. Nothing is on 10.0 or 10.0.9-rc1.
**Recommendation:** reimplement as a standalone provider for all nets. Copy upstream's ~230 lines of coverage logic
(zone-union cache, per-item subtract, grouping of uncovered runs). Keep `return_path` syntax-compatible
(`(layer ...)`, `(net ...)`) and add the margin and stitching checks.

## 1. Upstream history

- **MR !2565 "Adds Net Chain (signals) support"** (sethhillbrand, opened 2026-04-20, merged 2026-05-12, milestone
  11.0): https://gitlab.com/kicad/code/kicad/-/merge_requests/2565. 37 commits, da76679024 to 1cc816fa33,
  fast-forwarded with no merge commit. Closes #5838. The return-path parts:
  - 9204d21cac "Add stub_length and return_path DRC constraints" (authored 2025-12-23). The first version only asked
    "does any zone exist on the reference layer?" and put one marker at (0,0) for each chain net.
  - 8d906eda21 "Tighten chain DRC and finish the netchain rename" (2026-05-04): bbox filter, `test_drc_return_path_zone_bbox.cpp`.
  - 9ce11e3ba0 "Hookup net-chain DRC" (2026-05-07): per-segment coverage (`checkReturnPath`, `zoneUnionFor`), the
    `(net "...")` filter, and the per_segment and reference_net tests (whole commit: 17 files, +2527 −215).
- Later, master only: 2ff9895cf2 (2026-07-29, QA boards moved to `qa/data/pcbnew/net_chains/return_path_*`),
  8731acba79 (2026-09-12, board-space outlines for footprint zones), 92319e9559 (2026-10-15, enum moved to
  `drc_constraint_types.h`), 5f31ab7905 (2026-10-20, IPC API round trip of `reference_net`, #25846).
- **#25845** "return_path: a missing or misspelled reference layer silently disables the check" (closed 2026-10-20,
  label 11.0): https://gitlab.com/kicad/code/kicad/-/work_items/25845.
  - Reported: no `(layer)`, a wrong-case layer name or a misspelled sub-option all give 0 violations.
  - Reported: with two `(layer)` clauses only the last is checked, so a stripline can't name both of its planes.
  - Asked for: use the tuning-profile reference layers.
  - It is closed, but **master is unchanged**. The parser still skips unknown sub-options
    (`drc_rule_parser.cpp:673-705`), and `checkReturnPath` returns silently when `GetLayerID()` fails.
- Not the same thing: master's f360829c97 "ADDED: Via stitching and guarding zones" (2026-08-17, 73 files, +6593) is
  a generator. Its only DRC (`drc_test_provider_via_stitch.cpp`) checks for overlapping stitch zones, not return vias.
  No upstream issue or MR exists for a margin-based reference check or for stitching vias at layer changes.
  upstream/10.0 and 10.0.8 have no `return_path` or `NET_CHAIN` code (`git grep`).

## 2. What master's `return_path` does

Source: `pcbnew/drc/drc_test_provider_matched_length.cpp` (`checkReturnPath` at 860-1043, `zoneUnionFor` at 700-744).
- Syntax: `(constraint return_path (layer "B.Cu") (net "GND*"))`.
  - The rule's own `(layer)` or condition scopes the **signal** side: items come from `EvalRules(..., item->GetLayer())`.
  - Type `NET_CHAIN_RETURN_PATH_CONSTRAINT`; `DRC_CONSTRAINT::m_ReferenceLayer` and `m_ReferenceNet` hold names.
  - Violation `DRCE_NET_CHAIN_RETURN_PATH_BREAK`, key `net_chain_return_path`, default error.
- Gathering: items are grouped by rule, then by net. `chainAgg` keeps only nets with a non-empty `GetNetChain()`
  (567-570), so a rule on ordinary nets is a silent no-op.
- `zoneUnionFor(layer, pattern)`: the fill (or the outline, if unfilled) of every non-rule-area zone on the reference
  layer whose full net name passes `WildCompareString`. Cached per (layer, pattern).
- Per chain track or arc: `TransformShapeToPolygon(clearance 0)`, then `BooleanSubtract(union)`; anything left is
  flagged. Flagged pieces are merged with union-find (touching after a 1 IU inflate). One marker per group, at the
  bbox centre, with its items attached.
- What it doesn't do: no margin or fringe; one reference layer only, never taken from the stackup or profile; ignores
  vias, pads, layer changes and changes of reference net; doesn't exempt the antipads of the net's own vias, so a
  track end at a via can false-flag; runs single-threaded, with a whole-layer boolean per item.
- QA is loose: two reference_net cases only assert `n <= 1`, and whether `(net "GND")` matches a zone named `/GND` is
  effectively untested.
- Size: about 230 lines of check logic, a 35-line parser block, about 20 lines for the enum and DRC item. Tests are 3
  files (592 lines); the 4 boards (about 150 lines each) are format 20260624, which 10.0.8 can't read.

## 3. Reuse: backport or reimplement

- **A cherry-pick doesn't work.** A `git merge-tree` simulation on `custom/10.0` gives 5 conflicting files for
  9204d21cac and 9 for 9ce11e3ba0 (one a modify/delete on `net_chain_bridging.h`). Both need the chain model.
  Backporting all of MR !2565 for this is out of proportion (see feature 4) and would still check chains only.
- **What can be copied** (same GPL3+ licence): the `zoneUnionFor` pattern, the subtract-and-group logic, the marker
  placement, and the test style (a DRU string written to a temp dir; `KI_TEST::SCOPED_TEMP_DIR` is in 10.0.8).
- **Conflict risk against 10.0.8 and the fork: low.** The fork has not touched `pcbnew/drc`, `board_design_settings`
  or `pcbexpr` (checked with `git diff 10.0.8 custom/10.0`). The work is one new file plus small additive hunks in
  shared tables.
- **Against v11:** put the enum values at the end, and reuse the field names `m_ReferenceLayer` and `m_ReferenceNet`.
- **Feature 4:** if it backports upstream's chain DRC, **drop `checkReturnPath`**, so `return_path` has one owner
  and nothing is reported twice.

## 4. Gaps against the feature description

| Spec item | Master | Needed |
|---|---|---|
| New DRC provider | Part of the matched-length provider | `DRC_TEST_PROVIDER_RETURN_PATH` |
| Any net or netclass | Chain members only | Every track or arc the rule matches |
| Footprint + margin (3 × h by default) | Copper width only | Inflate by k × h (from the stackup) or by an absolute margin |
| Reference-net fill | Zone fills, wildcard net | Keep; stripline policy (Q2) |
| Reference layers for L | One explicit layer, silent if wrong | Feature 2 refs (profile, else adjacent copper); errors when bad |
| Stitching via at a reference change | None | New check at signal vias and TH pads |
| Custom rule + severity | Yes, chains only | New options, two DRC items, rule `(severity)` |

## 5. Recommended approach

1. New `pcbnew/drc/drc_test_provider_return_path.cpp` (`DRC_REGISTER_TEST_PROVIDER`). It checks every track or arc
   where `EvalRules(RETURN_PATH_CONSTRAINT, item, nullptr, layer)` matches, per item on the DRC thread pool.
2. Syntax, a superset of upstream's:
   `(constraint return_path [(layer "In1.Cu")]... [(net "GND*")] [(margin 0.3mm) | (margin_factor 3)])`.
   - Stitching is a separate `(constraint return_via (max 1mm))`, so its severity can be set on its own.
   - With no `(layer)`, the reference layers come from feature 2.
   - Bad layers and unknown sub-options are **parse errors** (the #25845 lesson).
3. Two DRC items, `DRCE_RETURN_PATH_GAP` and `DRCE_RETURN_PATH_STITCH`, default severity warning (Q4).
4. Coverage:
   - Required = the track polygon inflated by the margin, or by k × h (h = dielectric thickness from L to the reference).
   - Covered = the reference-net fill union on the reference layer, clipped to the item's bbox.
   - Exempt: discs (antipad + margin) around the net's own vias and pads; the stitching check covers those spots.
   - Uncovered runs are grouped as upstream does.
5. Stitching, at each via or TH pad where the net goes from L1 to L2:
   - If refs(L1) and refs(L2) share a layer and net, it passes.
   - Otherwise it needs a reference-net via spanning both reference layers within `max` (via list or a DRC_RTREE).
   - Different reference nets (for example GND→PWR) are flagged (Q3).
6. Rough size: provider 500-700 lines; parser, enum, items and help about 150; tests about 600 plus 6-8 small boards.

## 6. Key files (10.0.8)

- New: `pcbnew/drc/drc_test_provider_return_path.cpp`, added to `pcbnew/CMakeLists.txt` (DRC list near line 321).
- Rule plumbing: `pcbnew/drc/drc_rule.h` (enum, reference fields, margin); `pcbnew/drc/drc_rule_parser.cpp`
  (constraint switch near 560); `common/drc_rules.keywords` (`net`, `margin`, `margin_factor`, `return_path`, `return_via`).
- Violations: `pcbnew/drc/drc_item.{h,cpp}`, and the default severities in `pcbnew/board_design_settings.cpp` (169-195).
- `pcbnew/drc/drc_engine.cpp`: the `EvalRules` reporting switch (around 1466); optional implicit rules from profiles (Q4).
- UI and help: `pcbnew/dialogs/panel_setup_rules.cpp` (token list around 697),
  `panel_setup_rules_help_2constraints.{md,h}`, `_9more_examples.{md,h}`, and
  `pcbnew/drc/rule_editor/drc_rule_editor_utils.cpp` (134).
- Feature 2's headless calculator API.
- Tests: `qa/tests/pcbnew/drc/test_drc_return_path.cpp` and `qa/data/pcbnew/return_path/`.

## 7. Test plan sketch

- Unit tests: a pure `uncoveredRegions(trackPoly, margin, fillUnion, exemptDiscs)`; reference-layer resolution with
  and without a profile; h from a JLC 4-layer stackup; parser errors (bad layer, bad sub-option).
- Boards, run with `qa_pcbnew --run_test=DRCReturnPath*`. Stackups: 4-layer F / In1 GND / In2 PWR / B, and 6-layer
  F / GND / S / S / GND / B.

| Case | Expected |
|---|---|
| Solid plane | 0 |
| Slot under the track | 1, at the slot |
| Void in the plane | 1 |
| Track along the plane edge: margin 3h / margin 0 | 1 / 0 |
| F→B with GND→PWR refs | 1 stitch |
| 6-layer F→B, GND stitching via at 0.5 mm / at 3 mm / none (max 1 mm) | 0 / 1 / 1 |
| F→In2 sharing In1 GND | 0 |
| Stripline with one plane missing | per Q2 |
| Own via antipad under the track end | 0 |
| Net not matched, or `(severity ignore)` | 0 |
| Unknown layer | parse error |

## 8. Dependency on feature 2

- Needs "reference layers for layer L" and the dielectric thickness from L to each reference. The API should take
  (net or netclass, layer), because references are stored per profile.
- Feature 3 can start without feature 2. Explicit `(layer)` with an absolute `(margin)` needs nothing from it; the
  profile's top and bottom reference layers already exist in 10.0.8 (`tuning_profiles.h:87-131`); until feature 2
  lands, h can come from `BOARD_STACKUP::GetLayerDistance()` minus the copper half-thicknesses.

## 9. Open questions for Gabriel

1. **Token**: extend upstream's `return_path`, or use a fork-only name? Stock v11 checks only chains, with zero
   margin, so the same rule file would mean something different there.
2. **Stripline**: must the track be covered on **both** reference planes, or is one enough?
3. **Reference-net change** (GND→PWR across a split or a via): always flag it, or accept a stitching capacitor
   between the two nets within the distance?
4. **Defaults**: warning or error? Should netclasses with a tuning profile get the check without a custom rule
   (implicitly, the way profile width rules work)?

Sources: GitLab REST API (MRs, issues) on 2026-12-09; `git log`, `show`, `grep` and `merge-tree` on upstream/master,
upstream/10.0 and custom/10.0.
