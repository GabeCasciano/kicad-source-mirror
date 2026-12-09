# Feature #2 (stackup-driven impedance profiles): research notes

Tree: kicad-source-mirror @ rotgrid/10.0 (10.0.8 + rotated grid). Line numbers are for 10.0.8 unless marked "master".
Master = upstream/master @ 2d76f6536e (2026-12-09). 10.0 branch = origin/10.0 (tagged 10.0.9-rc1).

## TL;DR

KiCad 10 already ships most of feature #2 as **Tuning Profiles**: a target impedance (single or differential),
per-copper-layer rows (signal layer, top and bottom reference layer, width, diff-pair gap, delay), stackup-based
width, gap and delay calculation using the PCB Calculator models (now in `common/transline_calculations`),
assignment to netclasses, and per-layer implicit DRC and router constraints. What's missing is a headless
calculator (all the maths is inside a wx dialog), automatic recalculation when the stackup changes, warnings when
min-width rules make a target impossible, a "reference layers for L" or "Z0 and delay for a segment" API, accuracy
fixes that only exist on master, and the open diff-pair router bug after vias. **Extend Tuning Profiles; do not add
a parallel netclass Z0 field.**

## 1. Upstream work (GitLab and master)

Merged, and the basis of KiCad 10:
- MR !2212 "Implement time-domain length tuning" (JamesJCode, merged 2025-04-17): https://gitlab.com/kicad/code/kicad/-/merge_requests/2212
- MR !2331 "Implement Tuning Profiles" (JamesJCode, merged 2025-10-15; commit b7ce289e4e "ADDED: PCB Tuning Profiles"):
  https://gitlab.com/kicad/code/kicad/-/merge_requests/2331
- Commit 542a21c213 (2025-11-13) replaced the original "Generate net class DRC rules" checkbox with a
  violation severity (see section 5).
- Announcement (JamesJ, 2025-10-15): https://forum.kicad.info/t/post-v9-new-features-and-development-news/58848/63
- Manual (10.0, Board Setup → Tuning profiles): https://docs.kicad.org/10.0/en/pcbnew/pcbnew.html#board-setup-tuning-profiles
  The manual says one reference layer means microstrip and two mean stripline. The code doesn't do that: it picks
  microstrip only for F.Cu and B.Cu (section 2).
- Old feature requests now covered by Tuning Profiles: #15691 "Impedance control calculation from the stackup"
  (closed 2026-07-15), #11212 (per-layer diff-pair width and gap, closed 2022), MR !286 "Separate netclass track width
  for inner layers" (closed, not merged, 2020).

Open or recent issues that touch feature #2 directly (https://gitlab.com/kicad/code/kicad/-/work_items/<n>):
| # | State | Summary |
|---|---|---|
| 26242 | open, 10.0+11.0, confirmed | Tuning-profile width and delay go stale silently after stackup edits. `OnStackupChanged()` is never called. |
| 26243 | open, 11.0 | Stacked dielectric sublayers are averaged arithmetically; they should use a series (harmonic) mean. |
| 26241 | open, 11.0 | Time-domain skew and length rules pass silently when the net's delay is 0 (no profile, or time-domain off). |
| 25676 | open, 10.0, confirmed | The diff-pair router doesn't switch to the profile's per-layer width and gap after a via, once some track is already routed. |
| 20364 | open, wishlist | Automatically adjust width between outer and inner layers for impedance-controlled routing. Largely met by profiles. |
| 26157 | open, 11.0 | No tests check the stripline calculator's impedance values. |
| 25884 / 25849 | open, wishlist | Export per-layer widths and impedance from profiles to Specctra DSN, ODB++ and IPC-2581. |
| 26100 | closed, 10.0.9 | Diff-pair impedance in tuning profiles was wrong. Fixed by MR !2914 (coupled-stripline odd-mode Z in a dielectric); cherry-picked to 10.0 as b86722b66a, which is **not in 10.0.8**. |
| 25266 | closed 2026-09-16 | The DP router used the board-minimum width instead of the profile width (QA test 5326bcf3bc). |
| 26117, 25613 | closed, 10.0.7/10.0.9 | Import duplicates layers; profile rename broke netclass links. |

No open MR was found for headless or automatic impedance recalculation, min-width warnings, or a reference-layer API.
The open MRs that touch stackups are !2891 (Draft "UpdateBoardStackup API") and !2774 (64 copper layers).

Master-only (v11) work that matters here. None of it is on the 10.0 branch (checked by commit subject):
- 35b8ad5ee7 "Plumb recent PCB calculator improvements in to tuning profiles": adds a per-dielectric spec
  frequency and frequency model (Djordjevic-Sarkar) to the stackup, and adds `frequency` and `model_solder_mask` to
  profiles.
- 740d9383e8, 53fba9525a, 7289130540, c5dd112b9d: offset (asymmetric) coupled stripline via STRIPLINE_A, with the
  midplane-distance fix. 10.0.8 treats every coupled stripline as centred.
- ace0e654bb, b82367b4d7, accbe8b024: solder-mask cover correction for microstrip. 10.0.8 sets H_T=1e20, so outer
  layers are always modelled bare.
- 62231d5f4a: coupled microstrip Zdiff uses the dispersed Z0_O. acebf32cb3: losses. a43d44b531: ZF0 updated to CODATA 2022.
- 4043a391b5, dcabf32b3a, be5587abd2, 703586e100: coax, coplanar, waveguide and twisted pair moved to `common/transline_calculations`.
- `qa/tests/common/transline_calculations/*` (master): round-trip, offset-stripline, soldermask and D-S tests. A
  useful template for the "within 2%" tests.
- Tuning profile schema bumped to v2 (adds `frequency`, `model_solder_mask`, `net_chain_bridge_prop_delay`).
- Not feature #2, but relevant to features 3 and 4: master has **Net Chains** (Seth Hillbrand, 2025-09 onwards), a
  `return_path` DRC constraint (9204d21cac, 9ce11e3ba0), and net-chain bridge delay in profiles (a5e880ee32,
  bbf9c95cd8).
- On master the calculation **still lives in the dialog** (`pcbnew/dialogs/panel_setup_tuning_profile_info.cpp`), and
  there is still no `OnStackupChanged` caller.

## 2. KiCad 10 tuning profiles: data model and use

Classes (`include/project/tuning_profiles.h`):
- `DELAY_PROFILE_TRACK_PROPAGATION_ENTRY` (81-139): signal layer, top and bottom reference layers, `m_width` (IU nm),
  `m_diffPairGap`, `m_delay` (attoseconds per mm; `IU_PER_PS_PER_MM=1e6`, `include/base_units.h:79`), and
  `m_enableTimeDomainTuning`. `GetDelay()` returns 0 unless time-domain is on (line 101).
- `TUNING_PROFILE` (145-189): `m_ProfileName`, `m_Type` {SINGLE, DIFFERENTIAL}, **`m_TargetImpedance`** (a double, Ω),
  `m_EnableTimeDomainTuning`, `m_TrackPropagationEntries`, `m_ViaPropagationDelay`, `m_ViaOverrides`
  (`DELAY_PROFILE_VIA_OVERRIDE_ENTRY`, 30-74), and the non-persisted `m_TrackPropagationEntriesMap` keyed by layer.
- `TUNING_PROFILES` (195-218) is a `NESTED_SETTINGS` of PROJECT_FILE (`common/project/project_file.cpp:178`;
  accessor `PROJECT_FILE::TuningProfileParameters()`, `include/project/project_file.h:159`). It is KICOMMON_API.
- Netclass link: `NETCLASS::{Has,Get,Set}TuningProfile` and `GetTuningProfileParent` (`include/netclass.h:260-264`).
  Inheritance and effective netclass: `common/project/net_settings.cpp:1035-1038, 1131-1135`.

JSON in `.kicad_pro` (`common/project/tuning_profiles.cpp:29-190`; schema version 0 in 10.0.8, 2 on master):
```
"tuning_profiles": { "meta": {"version": 0},
  "tuning_profiles_impedance_geometric": [ { "profile_name", "type" (0 single, 1 diff), "target_impedance",
     "enable_time_domain_tuning", "via_prop_delay",
     "layer_entries": [ {"signal_layer","top_reference_layer","bottom_reference_layer","width","diff_pair_gap","delay"} ],
     "via_overrides": [ {"signal_layer_from","signal_layer_to","via_layer_from","via_layer_to","delay"} ] } ] }
"net_settings": { "classes": [ { ..., "tuning_profile": "<name>" } ] }   // net_settings.cpp:80,138
```
So it already stores **per-layer width, gap and delay plus the target impedance**. It doesn't store the computed Z0
per layer, the stackup fingerprint the values came from, or a computed-versus-manual flag.

"Compute from stackup" path: yes, but **only in the UI**, inside `PANEL_SETUP_TUNING_PROFILE_INFO`
(`pcbnew/dialogs/panel_setup_tuning_profile_info.cpp`):
- A refresh button in each width, gap and delay cell calls `calculateTrackParametersForCell()` (703-822). Microstrip if
  the layer is F.Cu or B.Cu (715), otherwise stripline.
- `getMicrostripBoardParameters()` (878-942) and `getStriplineBoardParameters()` (945-1024) read
  `m_board->GetStackupOrDefault()`. They use the private helpers `getStackupLayerId` (622), `getDielectricLayers`
  (683, every dielectric item between the signal and reference layers) and `calculateAverageDielectricConstants`
  (655, thickness-weighted *arithmetic* mean of εr and tanδ: issue #26243).
- `calculateSingleMicrostrip` (1028), `calculateSingleStripline` (1104), `calculateDifferentialMicrostrip` (1179) and
  `calculateDifferentialStripline` (1281) set the model parameters (fixed 1 GHz, rough=0, ρ=copper), then
  `Synthesize` or `Analyse`. Units go from metres to IU.
- 10.0.8 model limitations: microstrip has no solder mask (H_T=1e20). Coupled stripline is symmetric only
  (H = top+t+bottom, no STRIPLINE_A). A single εr is averaged over both stripline dielectrics. Differential needs
  the user to fix the gap or the width first. Inner layers always need both references (no "inner layer with one
  plane" case). The board used is `m_frame->GetBoard()` (`dialog_board_setup.cpp:199-207`), and only the copper
  *count* is synced from the staged stackup page (376-420). From the code, unsaved stackup edits in the same dialog
  session are **not** used.
- Default reference layers on a new row are the adjacent copper layers (`OnAddTrackRow`, 511-575).

Runtime use (delay only; width and gap come from DRC rules, section 5):
- `TUNING_PROFILE_PARAMETERS_IFACE` (`pcbnew/length_delay_calculation/tuning_profile_parameters_iface.h`) is a
  pluggable provider: `OnStackupChanged()` (75, never called), `OnSettingsChanged()` (81),
  `GetPropagationDelays`, `GetViaPropagationDelay`, `GetTrackLengthForPropagationDelay`, `CanCalculateLengthForDelay`
  and `CalculatePropagationDelayForShapeLineChain`. `TUNING_PROFILE_GEOMETRY_CONTEXT` carries
  {NetClass, Layer, Width, IsDiffPairCoupled, DiffPairCouplingGap}: the geometry is already passed in, but the
  default provider ignores it.
- Default provider: `TUNING_PROFILE_PARAMETERS_USER_DEFINED` (installed at `length_delay_calculation.h:132`; swap it
  with `LENGTH_DELAY_CALCULATION::SetTuningProfileParametersProvider`, `.cpp:920`). It looks up the stored per-layer
  ps/mm (`tuning_profile_parameters_user_defined.cpp:78-120, 177-194`). Via delay = `m_ViaPropagationDelay` ×
  `StackupHeight` (`GetLayerDistance`) (137-161), or an override.
- Caches are rebuilt by `BOARD::SynchronizeTuningProfileProperties()` (`board.cpp:3045`), called after Board Setup OK
  (`pcb_edit_frame.cpp:1643`), on load (`files.cpp:919`) and at DRC init (`drc_engine.cpp:435`).
- Consumers: the length tuner picks time-domain mode when the profile enables it (`generators/pcb_tuning_pattern.cpp:465-474`);
  the matched-length and skew DRC (`drc/drc_test_provider_matched_length.cpp:82-205`); the net inspector; `pcb_track.cpp`;
  and the router (`pns_kicad_iface.cpp`).

## 3. Transmission-line models

- **The reusable models are in `common/transline_calculations/`**: `transline_calculation_base.{h,cpp}`,
  `microstrip`, `stripline`, `coupled_microstrip`, `coupled_stripline`, plus `units.h` and `units_scales.h`. They are
  pure C++ (only `<cmath>` and `<unordered_map>`), with no wx.
- CMake: `COMMON_TRANSLINE_CALCULATION_SRCS` (`common/CMakeLists.txt:727-733`) goes into `COMMON_SRCS` (755), which
  builds the `common` STATIC library (881). pcbnew and the pcbnew QA tests already link it, and the tuning-profile
  dialog already uses it. The classes aren't KICOMMON_API-exported (that isn't needed for static linking).
- API (`transline_calculation_base.h`): `TRANSLINE_CALCULATION_BASE::SetParameter(TRANSLINE_PARAMETERS, double)`,
  `GetParameter`, `Analyse()`, `bool Synthesize(SYNTHESIZE_OPTS {DEFAULT, FIX_WIDTH, FIX_SPACING})`, and
  `GetAnalysisResults()` / `GetSynthesisResults()`, which return `unordered_map<param, pair<double, TRANSLINE_STATUS>>`.
  All values are SI (metres, Hz). Synthesis is a numeric 1D/2D minimisation over Analyse (`MinimiseZ0Error1D/2D`).
  - MICROSTRIP inputs: EPSILONR, H, H_T, T, PHYS_WIDTH or Z0, FREQUENCY, TAND, SIGMA, ROUGH, MUR, MURC.
    Outputs: Z0, EPSILON_EFF, UNIT_PROP_DELAY (ps/cm), and losses.
  - STRIPLINE: EPSILONR, T, STRIPLINE_A (distance to the top plane), H (total), PHYS_WIDTH or Z0, giving Z0 and
    UNIT_PROP_DELAY. It handles offset strips.
  - COUPLED_MICROSTRIP and COUPLED_STRIPLINE: Z0_E, Z0_O, Z_DIFF, PHYS_WIDTH, PHYS_S, giving Z_DIFF and
    UNIT_PROP_DELAY_ODD/EVEN. In 10.0.8 the coupled stripline is symmetric only.
- `pcb_calculator/transline/*` (microstrip.h:30-41 `MICROSTRIP_UI`, c_stripline.h:25-41, etc.) are thin UI wrappers
  around a `m_calc` of the common class. Coax, coplanar, waveguide and twisted pair are still calculator-only in
  10.0.8 (moved on master). `transline.h` pulls `gal/color4d.h`, so don't link the wrappers. Use the common classes.
- Only one non-calculator user exists: the tuning-profile dialog. No headless or runtime user (DRC, router or
  length calculation) on 10.0.8 or master.
- Known accuracy bugs in 10.0.8: coupled-stripline Z_odd in a dielectric (fix b86722b66a, in 10.0.9-rc1); arithmetic
  εr averaging (#26243); no cover or solder mask; no asymmetric coupled stripline; non-dispersed Z0_O in coupled
  microstrip Zdiff (master 62231d5f4a).

## 4. BOARD_STACKUP access

- Get it with `BOARD::GetStackupOrDefault()` (`board.h:882`; it returns a copy, with a default if none is defined) or
  `BOARD_DESIGN_SETTINGS::GetStackupDescriptor()` (`include/board_design_settings.h:268`).
- `BOARD_STACKUP::GetList()` (`board_stackup.h:242`) is the ordered top-to-bottom vector of `BOARD_STACKUP_ITEM*`.
  Each item has `GetType()` (BS_ITEM_TYPE_COPPER, DIELECTRIC, SOLDERMASK, ...), `GetBrdLayerId()` (copper/mask layer;
  UNDEFINED_LAYER for dielectrics), `GetDielectricLayerId()`, `IsEnabled()`, and per-sublayer
  `GetSublayersCount()`, `GetThickness(i)`, `GetEpsilonR(i)`, `GetLossTangent(i)` and `HasEpsilonRValue()`
  (`DIELECTRIC_PRMS`, 71-91; item 100-215).
  - Copper thickness: the copper item's `GetThickness()`.
  - Dielectric above or below layer L: walk the list from L's index to the next copper item in each direction.
    Solder mask items also carry εr and thickness, which matters for coated microstrip.
- Existing helpers: `BOARD_STACKUP::GetLayerDistance(L1, L2)` (`board_stackup.h:311`, `.cpp:887`). It counts half the
  thickness of an internal copper layer at each end and is meant for via height (used by router `StackupHeight` at
  `pns_kicad_iface.cpp:1345` and by via delay). `BuildBoardThicknessFromStackup()`. `IsCopperLayerLowerThan()`
  (layer_ids.h). Master adds `GetDrillDepth()`.
- **Not found**: any public "adjacent copper layers or reference candidates for L", or "dielectric stack between L1
  and L2" helper on BOARD_STACKUP. The only copies are private to the tuning dialog (section 2). Master has an ad hoc
  `adjacentCopper` map in `pcbnew/pcb_io/odbpp/odb_entity.cpp:510`. Neither tree stores which plane is a reference
  (no net or role per copper layer); the profile row's top and bottom reference layers are the only record.

## 5. Netclass and rules plumbing

- Netclass width and gap become **implicit DRC rules** in `DRC_ENGINE::loadImplicitRules()`:
  - `makeNetclassRules` (`drc_engine.cpp:269`): TRACK_WIDTH opt=`nc->GetTrackWidth()` (303-310); DP width under
    `A.inDiffPair('*')` (320-327); DIFF_PAIR_GAP (337-344) plus a clearance override when gap < clearance (347-360).
  - **"4) tuning profile rules"** (463-587): for each netclass with a profile and each layer entry with width > 0,
    an implicit rule with source `DRC_IMPLICIT_SOURCE::TUNING_PROFILE` and condition
    `A.hasExactNetclass('<nc>') && A.Layer == '<L>'` (plus `A.inDiffPair('*')` for differential profiles). It sets
    TRACK_WIDTH min=max(board min, w), opt=w, max=w; DIFF_PAIR_GAP min=max(board min clearance, g), opt=max=g; and a
    CLEARANCE min=g for `AB.isCoupledDiffPair()` when g < netclass clearance.
  - Precedence: rules are evaluated in order and later ones win ("overrides previous constraints",
    `drc_engine.cpp:~1780-1840`). Netclass rules come first, then tuning-profile rules, then custom `.kicad_dru`
    rules. **Per-layer values therefore already work** through tuning profiles or custom rules with `(layer ...)`
    or `A.Layer == ...`.
  - Severity: `DRCE_TUNING_PROFILE_IMPLICIT_RULES` ("Tuning profile track geometries",
    `drc_item.cpp:309-311`) defaults to **IGNORE** (`board_design_settings.cpp:211`). By default DRC doesn't flag
    profile width or gap mismatches (`drc_test_provider_track_width.cpp:96-108` skips IGNORE), but the router still
    uses them.
- Router: `PNS_PCBNEW_RULE_RESOLVER::QueryConstraint` (`pns_kicad_iface.cpp:547`) maps CT_WIDTH and
  CT_DIFF_PAIR_GAP to `DRC_ENGINE::EvalRules(..., board_layer)` using dummy items on the layer. Lines 764-772 keep
  IGNORE-severity TUNING_PROFILE constraints usable by the router. `PNS_KICAD_IFACE_BASE::ImportSizes` (1112-1326)
  seeds width, DP width and gap from the start layer using the constraint's **opt**, but never below
  `m_TrackMinWidth` or `m_MinClearance`. `ROUTER_TOOL::updateSizesAfterRouterEvent` (`router_tool.cpp:892-1000`,
  called on layer switch and via placement at 886 and 1170) re-queries width, DP width and gap for the new layer.
  `PNS::SIZES_SETTINGS` holds only the current layer's values. Issue #25676 is the open DP-after-via bug.
- Cleanest hook: **fill `DELAY_PROFILE_TRACK_PROPAGATION_ENTRY::m_width` and `m_diffPairGap` (and `m_delay`) from a
  headless calculator.** DRC and router then pick them up with no new plumbing. For automatic mode, recompute in
  `BOARD::SynchronizeTuningProfileProperties()` or `LENGTH_DELAY_CALCULATION::SynchronizeTuningProfileProperties()`,
  or wire the unused `OnStackupChanged()`. Alternatively, generate the rules at "4) tuning profile rules" from
  computed rather than stored values. For delay, a new `TUNING_PROFILE_PARAMETERS_IFACE` implementation could
  compute per-segment delay from the context's actual width and gap.
- Min-width conflict: the implicit rule clamps min to the board minimum but sets max=w, so when w < board min it
  produces min > max with **no warning**. The router silently uses the board minimum. The dialog checks nothing
  against `m_TrackMinWidth`, `m_MinClearance` or custom rules. This is a real gap.

## 6. UI files

- Board Setup page registration: `pcbnew/dialogs/dialog_board_setup.cpp` (Tuning Profiles page at 199-207; page-change
  sync of layer count and profile names at 376-420; rename propagation at 342-360).
- Tuning profiles: `pcbnew/dialogs/panel_setup_tuning_profiles.{cpp,h}` (a notebook of profiles; `_base.fbp`
  wxFormBuilder), and `pcbnew/dialogs/panel_setup_tuning_profile_info.{cpp,h}` plus
  `panel_setup_tuning_profile_info_base.{cpp,h,fbp}`. This holds the per-layer grid (`TRACK_GRID_SIGNAL_LAYER`,
  `TOP_REFERENCE`, `BOTTOM_REFERENCE`, `TRACK_WIDTH`, `TRACK_GAP`, `DELAY`; .h:86-92) with
  `GRID_CELL_RUN_FUNCTION_EDITOR` refresh buttons (.cpp:101-129). **This grid is already where per-layer computed
  widths are shown**, so it is the natural place for a computed-Z0 column, a stale marker and min-width warnings.
- Netclasses: `common/dialogs/panel_setup_netclasses.cpp` (shared with eeschema). The `GRID_DELAY_PROFILE` column
  (enum at 65; load and save at 279 and 478; choices at `UpdateDelayProfileNames` 1029; the column is labelled
  "Tuning Profile" in `panel_setup_netclasses_base.cpp:60`) only shows the profile name.
- Physical stackup: `pcbnew/board_stackup_manager/panel_board_stackup.{cpp,h}` plus `panel_board_stackup_base.fbp`
  (master adds the frequency and model columns here).
- Rules help text: `pcbnew/dialogs/panel_setup_rules_help_*.md`.
- Tests: `qa/tests/pcbnew/drc/test_drc_tuning_profiles.cpp` (one DRC regression case). There are no transline
  numeric tests in 10.0.8; master has `qa/tests/common/transline_calculations/`.

## Implications for the plan

Reuse, don't duplicate:
1. Keep `TUNING_PROFILE` (target Z, type, per-layer width, gap, delay and reference layers) as the data model and the
   netclass's `tuning_profile` as the link. Don't add a separate Z0/Zdiff netclass field; it would collide with
   upstream's model and the v11 schema (version 2).
2. Use `common/transline_calculations` directly from pcbnew (already linked). Don't touch the pcb_calculator wrappers.
3. Inject results by filling the profile entries (or computing them at rule build time). DRC and router already apply
   per-layer width and gap through the "4) tuning profile rules" implicit rules and `EvalRules(layer)`.

What's missing, and the actual scope of the fork's feature #2:
- A **headless `STACKUP_IMPEDANCE_CALCULATOR`** (pcbnew, no wx) made by moving the dialog's
  getMicrostrip/StriplineBoardParameters and calculate* logic out of `panel_setup_tuning_profile_info.cpp`. This is
  also the API for features 3 and 5: `GetReferenceLayers(L)` (adjacent copper, or the profile's references when set),
  `GetDielectricStack(L1, L2)`, `CalcWidth(L, Z0)`, `CalcGap(L, Zdiff, w)`, and `Analyse(L, w, gap) → {Z0, Zdiff,
  εeff, ps/mm}`. "Z0 and delay for a segment" = Analyse at the segment's layer and actual width, plus its netclass's
  profile references. A custom `TUNING_PROFILE_PARAMETERS_IFACE` implementation can expose per-segment delay.
- **Automatic recompute and stale detection** (#26242): store a stackup hash or a "computed" flag per entry, or
  recompute on `SynchronizeTuningProfileProperties`. Mark rows edited by hand.
- **Min-width and clearance warnings** in the grid and a DRC or setup check: w < `m_TrackMinWidth`, g < `m_MinClearance`,
  or a custom rule with a higher min on that layer (evaluate with `DRC_ENGINE::EvalRules`, as the router does).
- An optional "default severity" change: the profile geometry violation is IGNORE by default.

Risks:
- **Accuracy for the ~2% Saturn tests**: 10.0.8 lacks b86722b66a (coupled stripline Z_odd fix, needed for any Zdiff
  stripline test), the offset coupled stripline, solder-mask cover and dispersion fixes, and the harmonic εr mean.
  Plan to cherry-pick b86722b66a (and probably 53fba9525a, 740d9383e8, c5dd112b9d, 62231d5f4a and ace0e654bb with
  their QA tests), or rebase on 10.0.9. JLCPCB outer layers are solder-mask-coated, and Saturn models that optionally,
  so pin the test assumptions: bare microstrip versus coated, and which εr Saturn uses.
- **Merge conflicts with v11**: master heavily changed the same dialog, schema, coupled stripline, drc_engine.cpp
  and pns_kicad_iface.cpp (about 880 and 840 diff lines vs 10.0.8). Keep fork changes additive (a new calculator
  file, minimal hooks), and keep the JSON compatible with v2 keys if you add fields.
- Microstrip is chosen only on F.Cu and B.Cu (it ignores whether a reference exists), and an inner layer with one
  plane is unsupported. Decide whether to fix that (the manual implies a single reference means microstrip).
- Calculation uses the committed board stackup, not staged Board Setup edits. A recompute-on-OK path must run after
  the stackup page's TransferDataFromWindow.
- Router DP width after a via (#25676) is an upstream bug that will show up in feature testing.

Sources: GitLab REST API searches (issues and MRs) on 2026-12-09; https://forum.kicad.info/t/post-v9-new-features-and-development-news/58848/63;
https://docs.kicad.org/10.0/en/pcbnew/pcbnew.html#board-setup-tuning-profiles; git history of upstream/master and origin/10.0.
