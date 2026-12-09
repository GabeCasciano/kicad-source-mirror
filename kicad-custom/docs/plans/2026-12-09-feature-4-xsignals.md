# Feature 4: xSignals (length/delay through series parts) — design summary, questions, plan

Status: **approved** (Gabriel, 2026-12-09): defaults for Q1–Q4; Q5 → resistor arrays are IN (Task 2, +1 day). Branch `feature/xsignals` from `custom/10.0`. Inputs: roadmap item 4,
`kicad-custom/AGENTS.md`, research `scratchpad/research/feature-4-xsignals.md` (copied into the fork in Task 0),
upstream master @ d74cd5af30 (MR !2565 + pcbnew follow-ups), feature 2's design, feature 5's plan (it consumes chains).

## 1. Design summary

**What Gabriel gets**
- **Chains.** Board Setup ▸ Design Rules ▸ **xSignals**, per project: "Form chains through series parts: Off / Auto /
  Only marked parts". Off (every existing project) = stock KiCad. Auto: a footprint with exactly two pads on nets
  bridges them unless it is DNP or a net tie, touches a power net (a power_in/power_out pad or a copper zone on it) or
  sits across a diff pair (P↔N termination). Only marked: component class `xSignal` or field `xSignal` = `force`.
  Field `xSignal` = `block`/`force` (on the symbol; Update PCB copies it) overrides any mode. Bridged nets form a chain.
- **Names and ends.** A chain takes the short name of its member net with a user-given name (shortest, then
  alphabetical): `/DQ0` + `Net-(R12-Pad2)` → `DQ0`. Its two ends are found automatically (pads on its nets other than
  series-part pads, shunt-to-rail parts and one-pad parts). The xSignals page lists every chain (members, parts, ends,
  P/N partner, total, notes) and can rename a chain or set its ends; both are saved in `.kicad_pro`.
- **Totals.** Length = copper end to end, measured exactly like KiCad 10's net length, + each series part's pad-centre
  distance; delay = the same with the tuning profiles' ps/mm. Stubs are not in the total; `stub_length` checks them.
- **Where it shows.** DRC: `net_chain_length` on the total; new `net_chain_skew` over a matched group of chains (plain
  nets count as themselves; `(within_diff_pairs)` pairs P/N chains through AC caps); `stub_length`; `A.inNetChain('DQ*')`,
  `A.hasNetChain()`. Tuner HUD: "net | chain", net value and net min/max, chain total and chain min/max, and
  **Remaining** (target − chain total); the skew tuner compares P-chain with N-chain totals. Net inspector: Net Chain
  and Chain Length/Delay columns, group by chain (when the board has chains). Highlight/Select Net Chain actions.

**Approach: the research's hybrid, with two changes.** Port the pcbnew half of upstream's Net Chains, so the model
(`NETINFO_ITEM::GetNetChain()`, terminal pads), rule tokens and DRC/tuner/inspector code are v11's and a rebase drops
the port commits. Replace upstream's source of chains (schematic → netlist → board file) with a pcbnew-side builder:
no format change, and it works on existing schematics. Change 1, **one chain total**: upstream's trunk counts track
up to pad centres and skips pad-to-die, while its tuner and per-net DRC clip at the pad edge, so they disagree by
≈0.25 mm per pad entry on 0402s; the fork measures the trunk like net length and DRC, HUD and inspector all call
`ComputeNetChainTotals()`. Change 2, **chain skew is a new token** `net_chain_skew`; `skew` keeps its v11 meaning.

**Ported** (MR diff `6f54b24fde..1cc816fa33`, pcbnew files only, + c24c11a140, 78e81cc4fd, 91b987854f, e03179edba,
f8d3dc3d4c, 0587fc24cb, 9b0a524585): `netinfo.*` chain fields, `net_chain_bridging.*`, `drc/drc_chain_topology.*`,
DRC rules/parser/items/matched-length provider, `inNetChain`/`hasNetChain`, rules help, tuning pattern and meander
placers, net inspector, highlight/select tools, msg-panel rows, 12 upstream tests. **Not ported:** eeschema, netlist
reader/updater, chain syntax in board/schematic files, IPC API, cross-probing, chain netclasses, chain colours,
`return_path` (feature 3), tuning-profile bridge delay (schema v2, a5e880ee32) and its check (bbf9c95cd8).
**Fork-only:** `pcbnew/xsignals/` (builder, model, totals, path API, page model), `XSIGNALS_SETTINGS`, `net_chain_skew`,
P/N chain extras in the tuner, HUD Remaining, Board Setup page; patches: trunk measurement, builder bridges, bridge delay.

**Files.** Stock 10: `.kicad_pcb`/`.kicad_sch` unchanged (version 20260206, no chain tokens); `.kicad_pro` gets one
top-level key `kicad_custom_xsignals` (`{}` when unused; stock 10 keeps unknown top-level keys, checked for
`rotated_grid`); a `.kicad_dru` using the new tokens is a rules error in stock 10's DRC (the board still opens).
v11: model and tokens are upstream's; after a rebase the builder serves boards without a `net_chains` block and the
`.kicad_pro` overrides can move into the board; `net_chain_skew` stays a fork token. Stock v11 sees no fork chains.

**API for feature 5** (`pcbnew/xsignals/`): `BOARD::GetNetChains().ForNet( netCode )` → `NET_CHAIN` {name, members
(end A first), bridges {footprint, padA, padB, length, delay}, ends, coupledChain}; `GetNetChainPath()` → ordered
segments end A → end B (PAD/TRACK/ARC/VIA/BRIDGE: item, layer, length, delay) plus stubs; `ComputeNetChainTotals()`.
This is the shape feature 5's `SiChainForNet()` assumes. DNP-attribute parts never bridge (an open part).

**Risks.** (1) Upstream #25843 (terminal pads lost on reload) is avoided by construction: chains and ends are rebuilt
at the end of every `SynchronizeNetsAndNetClasses()` (load, BuildListOfNets, DRC init, Update PCB); pinned by a test.
(2) Port conflicts: 4 hunks in `pcb_tuning_pattern.cpp` vs 10.0.x tuner fixes; router headers next to rotated-frame
code. (3) Auto mode finds harmless extra chains (crystals, LED + R, pull-ups to rails without power pins or zones);
visible on the page, removed with `xSignal=block`. (4) Upstream's sibling aggregate scans every track per member
net; replaced by the totals helper. (5) New inspector columns shift saved column indices (9b0a524585 ported).

**Size: large-medium.** ≈6.5 k lines: ≈3.5 k ported (≈1.2 k of it upstream tests), ≈3 k new (≈1.2 k tests); 14
tasks in 6 phases, ≈8–9 working days. Phases A–C (chains, totals, DRC; no UI) are ≈60 % and useful on their own.

## 2. Questions for Gabriel

Answer "defaults are fine" to take all five.

1. **Where chains come from.**
   - Default: the per-project setting above (Off until switched on; Auto preselected), plus the `xSignal` field
     (`block`/`force`) and component class `xSignal` for "Only marked parts".
   - Reason: zero setup on a real board; extra chains nobody constrains only appear as inspector/page rows.
2. **How auto chains are named.**
   - Default: the short name of the member net with a user-given name (shortest, then alphabetical); two chains with
     the same short name use full names; no named net → `Chain-<first net>`. Renames saved in `.kicad_pro`.
   - Reason: rules like `inNetChain('DQ*')` work without naming anything, and names follow net renames.
3. **Delay of the series part itself.**
   - Default: its pad-centre distance counts as length; its delay is that distance at the ps/mm of the footprint's
     layer in the net's tuning profile (0 without time-domain tuning).
   - Alternatives: always 0 (v11's default); one ps/mm per tuning profile (v11's `net_chain_bridge_prop_delay`,
     a tuning-profile schema change stock 10 drops on save); a per-part field such as `xSignal Delay = 12ps` (+½ day).
   - Reason: physically plausible with no setup, and identical parts cancel out in matched groups.
4. **How P/N chains pair through AC caps.**
   - Default: two chains pair when their member nets are KiCad diff pairs (`TX_P`/`TX_N`, `TX_AC_P`/`TX_AC_N`, on
     either side of the caps).
   - Reason: no extra naming; it is the rule KiCad already uses for nets.
5. **Resistor arrays (e.g. 4 × 22 Ω in one 8-pad part) in DDR lanes.**
   - Default: not in this feature; only 2-pad parts bridge.
   - Alternative: field `xSignal = array` makes pads n ↔ N+1−n bridges (+1 day).
   - **Gabriel's answer: include arrays (+1 day).** Pinned in Task 2 ("Array rule") and Task 8 (`DdrByteLaneWithArrays`).
   - Reason: the spec says 2-pin parts, and arrays need a pad-pairing rule we would have to invent.

Answers touch only: Q1 → Tasks 2 and 12; Q2, Q4 → Task 3; Q3 → Task 4; Q5 → Task 2.

---

# xSignals Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Chains of nets through 2-pad series parts in kicad-custom's PCB editor, with chain length/delay totals used by DRC (length, matched-group skew, P/N through AC caps, stubs), the tuner (chain total, remaining) and the net inspector, without changing any board or schematic file format.

**Architecture:** Port upstream master's pcbnew Net Chains (model, bridging, trunk topology, DRC, tuner, inspector) and feed it from a fork-only builder (`pcbnew/xsignals/`) driven by a `.kicad_pro` setting; one totals function serves every consumer; fork additions are `net_chain_skew`, P/N chain pairing, Remaining, a path API for feature 5 and a Board Setup page.

**Tech Stack:** C++20 / wxWidgets 3.2 (KiCad 10.0.8 fork), CMake + Ninja + mold + ccache, Boost.Test (`qa_pcbnew`, `qa_common`).

**Spec:** `kicad-custom/docs/roadmap.md` item 4 + the Design summary and question answers above + research `kicad-custom/docs/research/2026-12-09-feature-4-xsignals.md` (copied in Task 0). Read `kicad-custom/AGENTS.md` first.

## Global Constraints

- Worktree `WT=/home/gabe/Documents/Project/KiCAD-Mods/worktrees/xsignals`, branch `feature/xsignals` from `custom/10.0`, build dir `$WT/build`. Every build: `NB=/home/gabe/Documents/Project/KiCAD-Mods/worktrees/nice-build.sh`, `$NB $WT/kicad-custom/scripts/build.sh --no-install --target <t>`. Never install; never stop or write `~/opt/kicad-rotgrid` or `~/opt/kicad-custom`.
- Tests: `cd $WT && KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/<suite>/qa_<suite> -t <Suite>`; passing output is `*** No errors detected`.
- Upstream code is read from the shared object store only (`git show`, `git diff`, `git cherry-pick -n` in `$WT`); never change the `kicad-source-mirror` checkout. Port mechanics: `git diff 6f54b24fde 1cc816fa33 -- <paths> | git apply -3`, follow-ups `git cherry-pick -n <sha>`, new files `git show upstream/master:<path> > <path>`. Drop hunks for anything under "Not ported" in the summary. Port commits are titled `port: <what> (upstream <shas>)`; fork changes `xsignals: <what>`, never mixed, so a v11 rebase can drop the ports.
- Default identical to upstream: mode `off` (the default and every existing project) → no chains, no new DRC results, no HUD or inspector change (chain columns hidden), no `.kicad_pcb` change; `.kicad_pro` holds `"kicad_custom_xsignals": {}` at most and loading/saving an untouched project doesn't modify it.
- `.kicad_pro` format: `"kicad_custom_xsignals": {"version": 1, "mode": "off"|"auto"|"marked", "chain_names": {"<member net full name>": "<chain name>"}, "terminals": {"<chain name>": ["U1.3", "U2.7"]}}`. Version > 1 → kept verbatim, mode treated as off, page read-only. Never touch `net_settings` or the `tuning_profiles` schema (stays 1).
- Upstream identifiers stay as upstream spells them: `NETINFO_ITEM::GetNetChain/SetNetChain/GetTerminalPad/SetTerminal`, `NET_CHAIN_LENGTH_CONSTRAINT`, `NET_CHAIN_STUB_LENGTH_CONSTRAINT`, tokens `net_chain_length`, `stub_length`, functions `inNetChain('x')`, `hasNetChain()`, `DRCE_NET_CHAIN_STUB_TOO_LONG`, `CHAIN_TOPOLOGY`, `EnumerateChainBridges`, `BoardChainBridging`, actions `highlightNetChain`, `selectNetChain`. Fork names: `net_chain_skew` / `NET_CHAIN_SKEW_CONSTRAINT` (appended at the end of `DRC_CONSTRAINT_T`), `pcbnew/xsignals/*`, `XSIGNALS_*`, field and component class `xSignal` (values `force`/`block`, case-insensitive).
- Units: lengths IU (nm), delays attoseconds (`pcbIUScale.IU_PER_PS` = 1e6). Test tolerances ±2 IU (length), ±1000 as (delay).
- Test layouts follow the convention in Task 2 (`XSIGNALS_BOARD`): a line from x = 0 to x = E through k parts totals **E − 0.5·(k+1) mm**.
- New files carry KiCad's GPLv3-or-later header. No new icons.
- Done means: every suite named here passes; full `qa_pcbnew`/`qa_common` show no failures beyond `../baseline-xsignals.txt`; `build.sh --tests` (PNS + rotated grid + identity) passes.
- Every commit message ends with:
  `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`
  `Claude-Session: https://claude.ai/code/session_01TnYqLYATbjcuKJAeUEfADd`

## Review Focus

1. **A 100 Ω termination across a P/N pair** (any 2-pad part between diff-paired nets) in Auto mode must not merge P and N into one chain. Pinned in Task 2 `DiffPairTerminationNeverJoins`.
2. **An end part deleted, replaced or re-annotated, or Update PCB / board reload,** must never leave a chain pointing at a dead pad or at stale ends. Pinned in Task 3 `RemovingAnEndFootprintRebuilds` and `ChainsSurviveBuildListOfNets` (#25843).
3. **Routing that ends off-centre in a pad or changes layer** must give one chain total in DRC, the tuner and the inspector. Pinned in Task 5 `TrunkEqualsSumOnUnbranchedChain` and Task 9 `SkewReadoutMatchesDrc`.
4. **A rule whose condition matches only some of a chain's nets** still judges the whole chain. Pinned in Task 7 `ChainLengthIgnoresWhichNetsMatched`.
5. **Every existing project (xSignals off)** behaves and saves exactly as before. Pinned in Task 1 `XSignalsDefaultsToOff`, Task 7 `ModeOffChainRulesMatchNothing`, Task 13 `SavedBoardHasNoChainTokens` and `ExistingBoardsHaveNoChains`.

## File structure

| Path | Responsibility |
|---|---|
| `include/project/xsignals_settings.h`, `common/project/xsignals_settings.cpp` | settings struct, JSON in/out |
| `pcbnew/xsignals/net_chains.{h,cpp}` | chain model owned by `BOARD`; writes NETINFO chain fields |
| `pcbnew/xsignals/net_chain_builder.{h,cpp}` | which parts bridge; names, ends, P/N partners |
| `pcbnew/xsignals/net_chain_totals.{h,cpp}` | the one chain total, per-net length, Remaining |
| `pcbnew/xsignals/net_chain_path.{h,cpp}` | ordered trunk and stubs (feature 5) |
| `pcbnew/xsignals/xsignals_panel_model.{h,cpp}`, `pcbnew/dialogs/panel_setup_xsignals.{h,cpp}` | Board Setup page logic (no windows) and page |
| Ported: `pcbnew/netinfo*`, `net_chain_bridging.*`, `drc/drc_chain_topology.*`, `drc/drc_rule*`, `drc/drc_item.*`, `drc/drc_engine.cpp`, `drc/drc_test_provider_matched_length.cpp`, `pcbexpr_functions.cpp`, `generators/pcb_tuning_pattern.*`, `router/pns_{router.h,kicad_iface.*,meander*,dp_meander_placer.cpp}`, `widgets/pcb_net_inspector_panel*`, `tools/{board_inspection_tool,pcb_selection_tool,pcb_actions}.*`, `footprint.*`, `pad.cpp`, `pcb_track.cpp`, `common/drc_rules.keywords`, rules help `.md` | upstream Net Chains, pcbnew half |
| `qa/tests/pcbnew/xsignals/*` (helper + fork suites), `qa/tests/pcbnew/{net_chains,drc}/…` (ported), `qa/data/pcbnew/net_chains/*` (down-versioned), `qa/data/pcbnew/xsignals/byte_lane.*` | tests and data |

---

## Phase 0 — Setup

### Task 0: Worktree, baseline, notes

**Files:**
- Create: `kicad-custom/docs/research/2026-12-09-feature-4-xsignals.md` (copy of the research), `kicad-custom/docs/plans/2026-12-09-xsignals.md` (this document); modify `kicad-custom/docs/roadmap.md` (row 4 → "in progress")
- Create (not committed): `/home/gabe/Documents/Project/KiCAD-Mods/worktrees/baseline-xsignals.txt`

- [ ] **Step 1:** `git -C /home/gabe/Documents/Project/KiCAD-Mods/worktrees/custom worktree add ../xsignals -b feature/xsignals custom/10.0` → `git worktree list` shows it.
- [ ] **Step 2:** `$NB $WT/kicad-custom/scripts/build.sh --no-install --tests` → build completes, no "tests FAILED" line (cold ≈ 25 min).
- [ ] **Step 3:** Baseline: full `qa_pcbnew` and `qa_common` with `--report_level=short --log_level=error --color_output=no`; save summaries and failing test names to `../baseline-xsignals.txt`.
- [ ] **Step 4:** Copy the docs; commit `kicad-custom: feature 4 (xSignals) research and plan`.

## Phase A — Chains (headless)

### Task 1: `kicad_custom_xsignals` in `.kicad_pro`

**Files:**
- Create: `include/project/xsignals_settings.h`, `common/project/xsignals_settings.cpp`
- Modify: `include/project/project_file.h` (member), `common/project/project_file.cpp` (param next to `rotated_grid`), `common/CMakeLists.txt`
- Test: `qa/tests/common/test_project_file.cpp` (suite `ProjectFile`)

**Interfaces:**
- Produces:
```cpp
enum class XSIGNALS_MODE { OFF, AUTO, MARKED };
struct XSIGNALS_SETTINGS
{
    static constexpr int VERSION = 1;
    XSIGNALS_MODE                                     m_Mode = XSIGNALS_MODE::OFF;
    std::map<wxString, wxString>                      m_ChainNames;   // member net full name → chain name
    std::map<wxString, std::pair<wxString, wxString>> m_Terminals;    // chain name → ("U1.3", "U2.7")
    bool           IsReadOnly() const;                // loaded version > VERSION
    nlohmann::json ToJson() const;                    // {} when off and no overrides; verbatim when read-only
    void           FromJson( const nlohmann::json& ); // unknown mode → OFF; malformed entries skipped; never throws
};
// PROJECT_FILE: XSIGNALS_SETTINGS m_XSignals;
// m_params: PARAM_LAMBDA<nlohmann::json>( "kicad_custom_xsignals", ToJson, FromJson, nlohmann::json::object() )
```

- [ ] **Step 1: Failing tests**
  - `XSignalsDefaultsToOff`: a project file without the key → `m_Mode == OFF`, maps empty; `SaveToFile` returns false and the file is byte-identical (pattern of `NoRewriteWhenUnchanged`).
  - `XSignalsRoundTrip`: `{"version":1,"mode":"auto","chain_names":{"/DQ0_R":"BL0_DQ0"},"terminals":{"BL0_DQ0":["U1.A3","U5.B2"]}}` loads into the fields; set `m_Mode = MARKED`, `SaveProject()`, parse: `["kicad_custom_xsignals"]["version"] == 1`, `["mode"] == "marked"`, both maps intact, `["rotated_grid"]` and `["meta"]` intact. Reload gives MARKED.
  - `XSignalsUnknownModeIsOff`: `"mode": "bogus"` → OFF, no throw.
  - `XSignalsNewerVersionKeptVerbatim`: `{"version":2,"mode":"auto","future":1}` → `IsReadOnly()`, `m_Mode == OFF`; after `SaveProject()` the key equals the original JSON.
- [ ] **Step 2:** `$NB $WT/kicad-custom/scripts/build.sh --no-install --target qa_common` → FAIL (no `m_XSignals`).
- [ ] **Step 3:** Implement as in the interface.
- [ ] **Step 4:** `qa_common -t ProjectFile` → `*** No errors detected` (old and new cases).
- [ ] **Step 5:** Commit `xsignals: per-project setting in .kicad_pro (kicad_custom_xsignals, version 1)`.

### Task 2: Chain model and builder — which parts bridge

**Files:**
- Port (one `port:` commit): `pcbnew/netinfo.h`, `pcbnew/netinfo_item.cpp`, `pcbnew/netinfo_list.cpp` (MR + 78e81cc4fd), `pcbnew/footprint.{h,cpp}` (`FindPadByUuid`), "Net Chain" msg-panel rows in `pcbnew/pad.cpp`, `pcbnew/pcb_track.cpp`; test `qa/tests/pcbnew/net_chains/test_net_chain_terminal_pad_assignment.cpp`
- Create: `pcbnew/xsignals/net_chains.{h,cpp}`, `pcbnew/xsignals/net_chain_builder.{h,cpp}`, `qa/tests/pcbnew/xsignals/xsignals_test_board.{h,cpp}`, `qa/tests/pcbnew/xsignals/test_net_chain_builder.cpp`
- Modify: `pcbnew/board.{h,cpp}`, `pcbnew/CMakeLists.txt`, `qa/tests/pcbnew/CMakeLists.txt`

**Interfaces:**
- Consumes: `XSIGNALS_SETTINGS` (Task 1).
- Produces:
```cpp
// pcbnew/xsignals/net_chains.h
struct NET_CHAIN_BRIDGE { const FOOTPRINT* footprint = nullptr; const PAD* padA = nullptr; const PAD* padB = nullptr;
                          int64_t Length() const; };                    // pad-centre distance, IU
struct NET_CHAIN
{
    wxString                      name;
    std::vector<NETINFO_ITEM*>    members;        // Task 3: end-A side first
    std::vector<NET_CHAIN_BRIDGE> bridges;        // Task 3: same order; padA nearer end A
    std::vector<const FOOTPRINT*> parallelParts;  // further parts across an already-bridged net pair (count nothing)
    KIID                          terminalA, terminalB;   // niluuid = not determined (Task 3)
    wxString                      coupledChain;           // Task 3
    std::vector<wxString>         notes;                  // shown on the xSignals page
};
class NET_CHAINS
{
public:
    const std::vector<NET_CHAIN>& All() const;
    const NET_CHAIN* Find( const wxString& aName ) const;
    const NET_CHAIN* ForNet( int aNetCode ) const;
    const NET_CHAIN* Coupled( const NET_CHAIN& aChain ) const;   // Task 3
    uint64_t         Generation() const;                          // +1 per rebuild
    void             ApplyTo( BOARD& aBoard ) const;  // members: SetNetChain(name), SetTerminal(0/1); other nets cleared
};
// pcbnew/xsignals/net_chain_builder.h
inline const wxString XSIGNALS_FIELD = wxS( "xSignal" );
inline const wxString XSIGNALS_COMPONENT_CLASS = wxS( "xSignal" );
class NET_CHAIN_BUILDER
{
public:
    static NET_CHAINS Build( BOARD& aBoard, const XSIGNALS_SETTINGS& aSettings );
    static bool IsPowerNet( const BOARD& aBoard, int aNetCode ); // a pad with pin type power_in/power_out, or a copper zone (not rule area)
    static bool IsBridge( BOARD& aBoard, const FOOTPRINT& aFootprint, XSIGNALS_MODE aMode );
};
// pcbnew/board.h
const NET_CHAINS& GetNetChains() const;
void              RebuildNetChains();   // Build + ApplyTo with GetProject()->GetProjectFile().m_XSignals; no project → empty
```
- Bridge rule (pinned): exactly two pads with net code > 0, on different nets; not DNP; not a net tie. Then field `xSignal`: `block` → no; `force` → yes (skips the power and diff-pair checks); otherwise neither net is a power net, the nets aren't diff-paired (`BOARD::DpCoupledNet`), and mode is AUTO, or MARKED with component class `xSignal`. Nets are joined with union-find; each set of ≥ 2 nets is a chain. Several parts across the same net pair: the shortest pad distance is the bridge, the rest go to `parallelParts`. Until Task 3 a chain's name is its first member's full net name (sorted).
- `BOARD::SynchronizeNetsAndNetClasses()` calls `RebuildNetChains()` right before `InvokeListeners( OnBoardNetSettingsChanged )`. That covers load, `BuildListOfNets()` (after `NETINFO_ITEM::Clear()`), DRC init, Update PCB and Board Setup.
- Test fixture (`xsignals_test_board.h`):
```cpp
struct XSIGNALS_BOARD       // BOARD + default project (SETTINGS_MANAGER::LoadProject("")) + DRC engine
{
    NETINFO_ITEM* Net( const wxString& aName );                         // created on first use
    struct PAD_SPEC { double x, y; wxString net; wxString pinType = wxS( "passive" ); };   // mm
    FOOTPRINT*    Part( const wxString& aRef, const std::vector<PAD_SPEC>& aPads, PCB_LAYER_ID aLayer = F_Cu );
    void AddSeriesLine( const std::vector<wxString>& aNets, double aY, const std::vector<double>& aPartX,
                        double aEndX, const wxString& aPartPrefix = wxS( "R" ) );
    void Track( double aX1, double aY1, double aX2, double aY2, const wxString& aNet, PCB_LAYER_ID aLayer = F_Cu );
    void SetMode( XSIGNALS_MODE aMode );                                    // project setting + RebuildNetChains()
    void SetTimeDomainProfile( double aFCuPsPerMm, double aBCuPsPerMm );     // profile "TD" on Default, time domain on
    std::vector<DRC_ITEM> RunDrc( const std::string& aDru, int aErrorCode ); // all other codes ignored
    const NET_CHAIN& Chain( const wxString& aName );                          // BOOST_REQUIRE it exists
    void Save( const wxString& aBasePath );                                   // .kicad_pcb, .kicad_pro, .kicad_dru
    SETTINGS_MANAGER m_settings; std::unique_ptr<BOARD> m_board;
};
#define CHECK_IU( a, b ) BOOST_CHECK_LE( std::llabs( (int64_t) ( a ) - (int64_t) ( b ) ), 2 )
#define CHECK_AS( a, b ) BOOST_CHECK_LE( std::llabs( (int64_t) ( a ) - (int64_t) ( b ) ), 1000 )
```
  Layout convention (all mm, F.Cu): 0.5 × 0.5 SMD rect pads; 0.2 mm tracks between consecutive pad centres. `AddSeriesLine` puts end pads on `U1` at (0, y) and `U2` at (aEndX, y) (both footprints also get a `GND` pad, pin type `power_in`, so they never bridge) and part k (`R1`, `R2`, … numbered across the board) at (x_k, y) / (x_k + 1, y) between `aNets[k]` and `aNets[k+1]`. KiCad 10 drops 0.25 mm of each track end inside a pad, so a line with k parts totals E − 0.5·(k+1).

- **Array rule (pinned; Gabriel's Q5 answer):** a footprint with 2N pads (N ≥ 2, pad numbers 1…2N) is an *isolated
  array* when its `xSignal` field is `array`, or — with no `xSignal` field — its FPID item name starts with
  `R_Array_Convex_` or `R_Array_Concave_` (KiCad's Resistor_SMD arrays; CAT16/YC164-style isolated parts). Each element
  is pad n ↔ pad 2N+1−n and is judged exactly like a 2-pad part (nets > 0 and different, not power, not diff-paired,
  mode/class as above); each qualifying element becomes its own `NET_CHAIN_BRIDGE` (same `footprint`, that element's
  `padA`/`padB`), so one array can sit in several chains. DNP → no element bridges. `xSignal=array` on a part whose pad
  count is odd or < 4, or whose pads aren't numbered 1…2N → no bridges and the note "<ref>: xSignal=array needs pads
  1…2N". Bussed arrays (a common pin) are never arrays unless forced; their common pad lands on a power net or the
  pairing fails the rule. `IsBridge()` keeps its 2-pad meaning; add
  `static std::vector<std::pair<const PAD*, const PAD*>> ArrayElements( const FOOTPRINT& aFootprint, wxString* aNote );`
  (empty = not an array) to `NET_CHAIN_BUILDER`. `parallelParts` stays per footprint.
- [ ] **Step 1: Failing tests** (suite `NetChainBuilder`; upstream's `NetChainTerminalPadAssignment` ported as is)
  - `ModeOffBuildsNothing`: `AddSeriesLine({"L1","L1_B"}, 0, {10}, 62)`, mode OFF → `All().empty()`, `Net("L1")->GetNetChain().IsEmpty()`.
  - `OneSeriesPartJoinsTwoNets`: same, AUTO → 1 chain, members {L1, L1_B}, 1 bridge on `R1`; `Net("L1_B")->GetNetChain() == chain.name`.
  - `TwoSeriesPartsJoinThreeNets`: `{"L2","L2_B","L2_C"}`, parts {10, 31} → 1 chain, 3 members, bridges R1, R2.
  - `PlainNetIsNoChain`: `{"L0"}`, no parts → `ForNet(L0) == nullptr`.
  - `PowerNetNeverJoins`: R9 between `L1` and `+3V3`, plus a 3-pad U5 whose `+3V3` pad is `power_in` → R9 bridges nothing; R8 between `L1_B` and `VTT` where a copper zone is on `VTT` (no power pins) → nothing.
  - `DiffPairTerminationNeverJoins`: lines `{"TX_P","TX_AC_P"}` and `{"TX_N","TX_AC_N"}` plus R100 between `TX_AC_P` and `TX_AC_N` → two chains, never one; R100 in neither chain's bridges.
  - `DnpNetTieAndThreePadPartsNeverJoin`: R1 with the DNP attribute, a net-tie footprint, and a 3-pad part across `L1`/`L1_B` → no chain.
  - `FieldOverridesMode`: AUTO + R1 field `xSignal=Block` → no chain; MARKED + `xSignal=force` → chain; `force` on R9 (to `+3V3`) → chain.
  - `MarkedModeUsesComponentClass`: MARKED; R1 static component class `xSignal`, R2 none → only R1 bridges.
  - `ParallelPartsCountOnce`: R1 (pads 1.0 apart) and R2 (2.0 apart) both between `L1` and `L1_B` → 1 bridge (R1); `parallelParts == {R2}`.
  - `ResistorArrayBridgesPadPairs`: AUTO; RN1 with 8 pads, pads 1–4 at (10, 0/2/4/6) on `A0…A3`, pads 8–5 at (11, 0/2/4/6) on `A0_R…A3_R`, field `xSignal=array` → 4 chains `{Ai, Ai_R}`, each with exactly one bridge on RN1 whose pads are (1,8), (2,7), (3,6), (4,5) respectively; bridge `Length()` = 1 mm.
  - `ResistorArrayByFootprintName`: same layout, no field, FPID `Resistor_SMD:R_Array_Convex_4x0402` → the same 4 chains; FPID `Resistor_SMD:R_0402_1005Metric` with 8 pads and no field → no chain.
  - `ArrayElementRulesApplyPerElement`: as `ResistorArrayBridgesPadPairs` but pad 5 on `+3V3` (a `power_in` pad elsewhere) → 3 chains (A0…A2), A3 none; with RN1 DNP → no chain.
  - `MalformedArrayIsNoBridge`: `xSignal=array` on a 5-pad part → no chain, `notes` of the affected nets' page rows contain "xSignal=array needs pads 1…2N".
- [ ] **Step 2:** `$NB … --target qa_pcbnew` → FAIL (compile: no `NET_CHAIN_BUILDER`).
- [ ] **Step 3:** Port commit, then implement the interfaces (fork commit).
- [ ] **Step 4:** `qa_pcbnew -t 'NetChainBuilder:NetChainTerminalPadAssignment'` → `*** No errors detected`.
- [ ] **Step 5:** Commit `xsignals: chain builder (bridges, membership) and board-owned chains`.

### Task 3: Names, ends, P/N partners, staying current

**Files:**
- Modify: `pcbnew/xsignals/net_chain_builder.cpp`, `pcbnew/xsignals/net_chains.cpp`, `pcbnew/board.cpp` (`OnItemsCompositeUpdate`), `pcbnew/pcb_edit_frame.cpp` and `pcbnew/python/scripting/pcbnew_scripting_helpers.cpp` (call `RebuildNetChains()` right after their `SynchronizeComponentClasses()`, so MARKED sees classes; the latter is kicad-cli's loader)
- Test: `qa/tests/pcbnew/xsignals/test_net_chain_builder.cpp`

**Interfaces:**
- Produces (rules, pinned):
  - **Name:** a `m_ChainNames` entry for any member (several → alphabetically first key wins, note); else among members without `HasAutoGeneratedNetname()`, the shortest short name, ties alphabetical; two chains with the same short name both use full names; no such member → `Chain-` + first member full name.
  - **Ends:** candidates = pads on member nets minus bridge pads, pads of one-pad footprints, and pads of 2-pad footprints whose other pad is on a power net. Exactly two → ends, A = lower reference (natural sort), then pad number. Otherwise none, with note "N end pads (U1.1, U3.1, …): set the ends on the xSignals page". `m_Terminals` (`REF.PAD`) overrides; an unknown pad → note, automatic rule.
  - **Order:** members by BFS from end A's net through bridges (no ends: from the net the name came from); each bridge's `padA` on the side nearer A.
  - **Partner:** X and Y pair when every diff-pair partner (`DpCoupledNet`) of X's members lies in Y and vice versa, with at least one pair; otherwise none (note if partners are spread over several chains).
  - **Staying current:** `BOARD::OnItemsCompositeUpdate()` rebuilds before notifying listeners when an added, removed or changed item is a `FOOTPRINT`, `PAD` or `ZONE`; track-only changes don't rebuild. Rebuilds are derived state: no undo entries.

- [ ] **Step 1: Failing tests** (suite `NetChainBuilder`)
  - `EndsAreTheTwoEndPads`: L2 line → `terminalA` = U1's L2 pad, `terminalB` = U2's L2_C pad; every member's `GetTerminalPad(0/1)` is those pads.
  - `ShuntPartPadIsNotAnEnd`: plus R9 from `L2_B` to `+3V3` (power) → same ends.
  - `ThreeEndPadsGiveNoEnds`: plus U3 (3 pads: `L2_B`, `GND` power_in, `U3_X`) → `terminalA == niluuid`; a note contains "3 end pads".
  - `EndsFromSettings`: that board + `m_Terminals["L2"] = {"U1.1", "U3.1"}` → ends U1.1 and U3.1.
  - `NamesFromUserNamedNets`: members `/BUS/DQ0` + `/BUS/DQ0_R` → `DQ0`; `/A/CLK…` and `/B/CLK…` chains → `/A/CLK`, `/B/CLK`; only `Net-(R1-Pad1)`, `Net-(R1-Pad2)` → `Chain-Net-(R1-Pad1)`; `m_ChainNames["/BUS/DQ0_R"] = "BL0_DQ0"` → `BL0_DQ0`.
  - `CoupledChainsThroughAcCaps`: `{"TX_P","TX_AC_P"}` (C at 10) and `{"TX_N","TX_AC_N"}` (C at 12) → chains `TX_P`, `TX_N`; `Coupled(TX_P)->name == "TX_N"` and back.
  - `ChainsSurviveBuildListOfNets` (#25843): after `m_board->BuildListOfNets()`, every L2 member still has `GetNetChain() == "L2"` and `GetTerminalPad(1)` = U2's pad.
  - `RemovingAnEndFootprintRebuilds`: `m_board->Remove( U2 )`, `OnItemsCompositeUpdate( {}, { U2 }, {} )` → no NETINFO terminal pointer points at a U2 pad; `Chain("L2").terminalB != oldUuid`. (Delete U2 after the asserts.)
  - `TrackOnlyUpdateKeepsChains`: `OnItemsCompositeUpdate` with one changed track → `Generation()` unchanged.
- [ ] **Step 2:** build `qa_pcbnew` → FAIL (names, ends, partners not yet implemented).
- [ ] **Step 3:** Implement the rules above.
- [ ] **Step 4:** `qa_pcbnew -t NetChainBuilder` → `*** No errors detected`.
- [ ] **Step 5:** Commit `xsignals: chain names, ends, P/N partners; rebuild on load and part edits (#25843)`.

## Phase B — Measuring (headless)

### Task 4: Bridging and topology from upstream; bridges and their delay from the builder

**Files:**
- Create from `upstream/master` (`port:` commit): `pcbnew/net_chain_bridging.{h,cpp}`, `pcbnew/drc/drc_chain_topology.{h,cpp}`; `pcbnew/CMakeLists.txt`; tests `qa/tests/pcbnew/net_chains/test_net_chain_total_length.cpp` (`SignalTotalLength`), `test_net_chain_bridging_delay.cpp` (`NetChainBridgingDelay`), `test_net_chain_partition.cpp` (`NetChainPartition`)
- Modify (fork commit): `pcbnew/net_chain_bridging.{h,cpp}`
- Test: `qa/tests/pcbnew/xsignals/test_net_chain_bridges.cpp`

**Interfaces:**
- Consumes: `NET_CHAINS::Find` (Task 2).
- Produces:
  - `EnumerateChainBridges( board, chain, default )`: when `board->GetNetChains().Find( chain )` exists → exactly its bridges (length = pad-centre distance, delay = `NetChainBridgeDelay`); otherwise upstream's inference unchanged (chains tagged by hand, or from a netlist after a v11 rebase). `BoardChainBridging` and `BoardChainBridgingLength` follow.
  - `int64_t NetChainBridgeDelay( const BOARD& aBoard, const PAD& aA, const PAD& aB );` — `LENGTH_DELAY_CALCULATION::CalculatePropagationDelayForShapeLineChain()` of the straight A→B line with context {netclass of A's net, footprint layer, that netclass's track width}; 0 without time-domain tuning. (Q3; only this function changes with another answer.)
  - `ChainBridgingDelayPerMm()`: master reads `TUNING_PROFILE::m_NetChainBridgePropagationDelay` (not in 10.0.8); the fork returns the as/mm of the chain's first bridge context, 0 if none.

- [ ] **Step 1: Failing tests** (suite `NetChainBridges`)
  - `BuilderBridgesWin`: L2 line plus a 3-pad U9 with pads on `L2` and `L2_B` → `EnumerateChainBridges` returns R1, R2 only; `BoardChainBridging` length = 2.0 mm.
  - `BridgeDelayFollowsLayerProfile`: `SetTimeDomainProfile( 6.0, 7.0 )` → `CHECK_AS( NetChainBridgeDelay( R1 pads ), 6'000'000 )`; R1 flipped to B.Cu → 7'000'000; time domain off → 0.
  - `HandTaggedChainsUseUpstreamInference`: mode OFF, L2 nets tagged with `SetNetChain("X")` → 2 bridges (upstream path).
- [ ] **Step 2:** build `qa_pcbnew` → FAIL (`NetChainBridgeDelay` undefined).
- [ ] **Step 3:** Port commit (fix 10.0.8 compile differences only), then the fork commit. Ported `NetChainBridgingDelay` expectations that assumed the profile field or zero delay change to the fork rule, each marked `// kicad-custom: bridge delay (Task 4)`.
- [ ] **Step 4:** `qa_pcbnew -t 'NetChainBridges:SignalTotalLength:NetChainBridgingDelay:NetChainPartition'` → `*** No errors detected`.
- [ ] **Step 5:** Commit `xsignals: chain bridges and bridge delay from the builder`.

### Task 5: One chain total

**Files:**
- Modify (fork commit): `pcbnew/drc/drc_chain_topology.{h,cpp}`
- Create: `pcbnew/xsignals/net_chain_totals.{h,cpp}`, `qa/tests/pcbnew/xsignals/test_net_chain_totals.cpp`
- Port: `qa/tests/pcbnew/drc/test_drc_chain_topology.cpp` (`DRCChainTopology`) and `qa/tests/pcbnew/net_chains/test_net_chain_trunk_delay.cpp` (`NetChainTrunkDelay`) with their six boards from `upstream/master:qa/data/pcbnew/net_chains/`, down-versioned (`(version 20260206)`, `(generator_version "10.0")`); a board 10.0.8 still rejects is rebuilt with `XSIGNALS_BOARD::Save()` (note it in the commit)

**Interfaces:**
- Consumes: Tasks 2–4.
- Produces:
```cpp
struct NET_CHAIN_TOTALS
{
    int64_t length = 0, delay = 0;              // IU, attoseconds
    int64_t bridgeLength = 0, bridgeDelay = 0;
    bool    fromTrunk = false;                  // false: Σ member nets + bridges (no ends, cycle, disconnected)
    CHAIN_TOPOLOGY::STATUS status = CHAIN_TOPOLOGY::STATUS::NO_ITEMS;
};
NET_CHAIN_TOTALS ComputeNetChainTotals( BOARD& aBoard, const NET_CHAIN& aChain );
std::map<wxString, NET_CHAIN_TOTALS> ComputeAllNetChainTotals( BOARD& aBoard );   // inspector, page
int64_t NetRoutedLength( BOARD& aBoard, int aNetCode, int64_t* aDelay = nullptr ); // matched-length DRC semantics
// CHAIN_TOPOLOGY (fork addition, used by Task 6):
struct TRUNK_EDGE { BOARD_CONNECTED_ITEM* item; const PAD* bridgePadA; const PAD* bridgePadB;
                    VECTOR2I a, b; PCB_LAYER_ID layer; double length, delay; };
const std::vector<TRUNK_EDGE>& Trunk() const;   // end A → end B
```
- Trunk measurement (fork): a track end inside a pad's copper on that layer but off its centre joins the pad's node through a zero-length edge; a track end at a pad centre loses its in-pad part exactly as `LENGTH_DELAY_CALCULATION::OptimiseTraceInPad` does (delay scaled by the kept fraction); pad-to-die length and delay of every pad on the trunk are added. Result: for an unbranched chain, trunk = Σ `NetRoutedLength` + bridges.

- [ ] **Step 1: Failing tests** (suite `NetChainTotals`; `Totals(x)` = `ComputeNetChainTotals( *m_board, Chain( x ) )`)
  - `ZeroOneTwoSeriesParts` (**spec test 1**): lines `{"L0"}` (y 0), `{"L1","L1_B"}` parts {10} (y 4), `{"L2","L2_B","L2_C"}` parts {10, 31} (y 8), all to x = 62 → `CHECK_IU( NetRoutedLength(L0), 61.5 mm )`; `Totals(L1).length` 61.0 mm; `Totals(L2).length` 60.5 mm (= 9.5 + 1.0 + 19.5 + 1.0 + 29.5), `bridgeLength` 2.0 mm, `fromTrunk`.
  - `ZeroOneTwoSeriesPartsDelay`: `SetTimeDomainProfile( 6.0, 7.0 )` → `CHECK_AS` 369.0 ps (L0), 366.0 ps, 363.0 ps; `bridgeDelay(L2)` 12.0 ps.
  - `TrunkEqualsSumOnUnbranchedChain`: L2 whose middle net runs F.Cu → via at (15, 0) → B.Cu → via at (25, 0) → F.Cu, and whose last track ends 0.15 mm off U2's pad centre (inside the pad) → `length == Σ NetRoutedLength(members) + bridgeLength` (±2 IU), `fromTrunk`.
  - `StubNotInTotal`: L2 plus a T at (20, 0) on `L2_B`, track (20, 0) → (20, 5) to R9 (pads (20, 5) on `L2_B`, (21, 5) on `+3V3`; a 3-pad U5 has a `power_in` `+3V3` pad) → `length` 60.5 mm, `fromTrunk`; Σ member nets = 63.25 mm (9.5 + 19.5 + 4.75 + 29.5).
  - `NoEndsFallsBackToSum`: L2 plus U3 (3 pads) with track (25, 0) → (25, 3) to U3's `L2_B` pad → `!fromTrunk`, `length` 63.25 mm (61.25 + 2.0).
- [ ] **Step 2:** build `qa_pcbnew` → FAIL (`ComputeNetChainTotals` undefined).
- [ ] **Step 3:** Port the two upstream suites and their boards; fork topology change; implement the totals. Ported trunk values that counted in-pad copper drop by it, each marked `// kicad-custom: in-pad clipping (Task 5)`.
- [ ] **Step 4:** `qa_pcbnew -t 'NetChainTotals:DRCChainTopology:NetChainTrunkDelay:NetChainBridges'` → `*** No errors detected`.
- [ ] **Step 5:** Commit `xsignals: one chain total (trunk measured like net length)`.

### Task 6: Path API for feature 5

**Files:**
- Create: `pcbnew/xsignals/net_chain_path.{h,cpp}`, `qa/tests/pcbnew/xsignals/test_net_chain_path.cpp`

**Interfaces:**
- Consumes: `CHAIN_TOPOLOGY::Trunk()`, `Stubs()` (Task 5).
- Produces:
```cpp
struct NET_CHAIN_SEGMENT
{
    enum class KIND { PAD, TRACK, ARC, VIA, BRIDGE };
    KIND                        kind;
    const BOARD_CONNECTED_ITEM* item = nullptr;     // PAD / PCB_TRACK / PCB_ARC / PCB_VIA; null for BRIDGE
    const NET_CHAIN_BRIDGE*     bridge = nullptr;   // BRIDGE only
    VECTOR2I                    start, end;
    PCB_LAYER_ID                layer = UNDEFINED_LAYER, toLayer = UNDEFINED_LAYER;   // toLayer: VIA only
    int64_t                     length = 0, delay = 0;                                 // as counted in the total
};
struct NET_CHAIN_PATH { CHAIN_TOPOLOGY::STATUS status; std::vector<NET_CHAIN_SEGMENT> trunk;   // A → B, empty unless OK
                        std::vector<CHAIN_TOPOLOGY::STUB> stubs; };
NET_CHAIN_PATH GetNetChainPath( BOARD& aBoard, const NET_CHAIN& aChain );
```
- Consecutive per-layer via edges merge into one VIA segment; zero-length pad-stitch edges are dropped; the halves of a T-split track are two segments with the same `item`.

- [ ] **Step 1: Failing tests** (suite `NetChainPath`)
  - `PathOfTwoPartChain`: L2 → kinds {PAD, TRACK, BRIDGE, TRACK, BRIDGE, TRACK, PAD}; lengths {0, 9.5, 1.0, 19.5, 1.0, 29.5, 0} mm; first `item` is U1's L2 pad, last U2's; bridge footprints R1, R2; Σ lengths == `ComputeNetChainTotals().length`.
  - `PathWithViaAndStub`: the via board of Task 5 has exactly two VIA segments (F_Cu → B_Cu, then B_Cu → F_Cu); the stub board has `stubs.size() == 1`, stub length 4.75 mm.
  - `NoPathWithoutEnds`: the U3 board → `status == NO_TERMINAL_PADS`, `trunk.empty()`.
- [ ] **Steps 2–4:** FAIL (undefined) → implement → `qa_pcbnew -t NetChainPath` passes.
- [ ] **Step 5:** Commit `xsignals: ordered chain path (trunk segments, stubs) for SI`.

## Phase C — DRC

### Task 7: Chain DRC from upstream; length judged on the chain total

**Files:**
- Port (`port:` commit): `pcbnew/drc/drc_rule.h`, `drc_rule_parser.cpp`, `common/drc_rules.keywords`, `pcbnew/drc/drc_item.{h,cpp}`, `drc_engine.cpp`, `drc_test_provider_matched_length.cpp`, `pcbnew/pcbexpr_functions.cpp` (`inNetChain`, `hasNetChain`), rules help `pcbnew/dialogs/panel_setup_rules_help_*.md` (the build regenerates the `.h`; commit both); tests `qa/tests/pcbnew/drc/test_drc_chain_length_trunk.cpp`, `test_drc_length_with_chain.cpp`, `test_drc_stub_length.cpp`, `test_drc_tuner_chain_bridging_agreement.cpp` with their boards (down-versioned as in Task 5)
- Modify (fork commit): `drc_test_provider_matched_length.cpp`
- Test: `qa/tests/pcbnew/xsignals/test_drc_net_chain.cpp`

**Interfaces:**
- Consumes: `ComputeNetChainTotals` (Task 5).
- Produces: `net_chain_length` (min/opt/max, mm or ps) judges every chain touched by the rule's items on `ComputeNetChainTotals()` of the whole chain, whichever members the condition matched (replaces upstream's aggregate of matched nets); reported as `DRCE_LENGTH_OUT_OF_RANGE` with the chain name. `stub_length` → `DRCE_NET_CHAIN_STUB_TOO_LONG`. Upstream's return-path code is not ported.

- [ ] **Step 1: Failing tests** (suite `DRCNetChain`)
  - `ChainLengthOnTotal`: L2 line; `(rule "len" (condition "A.inNetChain('L2')") (constraint net_chain_length (min 60.6mm) (max 70mm)))` → 1 violation; `(min 60.4mm)` → 0. `SetTimeDomainProfile( 6.0, 7.0 )`: `(min 364ps)` → 1, `(min 362ps)` → 0.
  - `ChainLengthIgnoresWhichNetsMatched`: condition `A.NetName == 'L2'` (first net only), `(min 60.6mm)` → 1; its error detail contains "60.5".
  - `StubLength`: the stub board of Task 5; `(constraint stub_length (max 4mm))` → 1 `DRCE_NET_CHAIN_STUB_TOO_LONG`; `(max 5mm)` → 0.
  - `ModeOffChainRulesMatchNothing`: mode OFF, the rules above → 0 violations; `hasNetChain()` is false for every track.
- [ ] **Step 2:** build `qa_pcbnew` → FAIL (unknown token `net_chain_length`).
- [ ] **Step 3:** Port commit, then the fork commit.
- [ ] **Step 4:** `qa_pcbnew -t 'DRCNetChain:DRCChainLengthTrunk:DRCLengthWithChain:DRCStubLength:DRCTunerChainBridgingAgreement:DRCSkew:DRCLengths'` → `*** No errors detected`. (Upstream's libeval chain test covers only `inNetChainClass`; not ported.)
- [ ] **Step 5:** Commit `xsignals: chain length DRC on the chain total`.

### Task 8: `net_chain_skew` — matched groups and P/N chains

**Files:**
- Modify: `pcbnew/drc/drc_rule.h`, `drc_rule_parser.cpp` (token `net_chain_skew`: min/max, time units, `(within_diff_pairs)`), `common/drc_rules.keywords`, `drc_test_provider_matched_length.cpp` (gather list + `checkChainSkews()`), rules help `.md` (constraint row + a byte-lane example)
- Test: `qa/tests/pcbnew/xsignals/test_drc_net_chain.cpp`; create `qa/data/pcbnew/xsignals/byte_lane.{kicad_pcb,kicad_pro,kicad_dru}` with `XSIGNALS_BOARD::Save()`

**Interfaces:**
- Produces `NET_CHAIN_SKEW_CONSTRAINT`. Semantics (pinned): entries = one per chain touched by the rule's items (`ComputeNetChainTotals`) plus one per matched net in no chain (its per-net length/delay); then KiCad 10's skew check unchanged (reference = longest entry; min never applied to the reference; `DRCE_SKEW_OUT_OF_RANGE`). `within_diff_pairs` pairs entries by `NET_CHAINS::Coupled` (chains) or `DpCoupledNet` (plain nets) and skips unpaired ones. The message is `skew`'s with chain names; the violation carries every item of the entry's chain.

- [ ] **Step 1: Failing tests** (suite `DRCNetChain`)
  - `MatchedGroupOfChains` (**spec test 2**): `CH0`…`CH3` at y = 0, 2, 4, 6, parts {10, 31}, end 62 except CH2 at 61 → totals 60.5 / 60.5 / 59.5 / 60.5. `(condition "A.inNetChain('CH*')") (constraint net_chain_skew (max 0.5mm))` → 1 violation, on CH2's items; `(max 1.1mm)` → 0; stock `(constraint skew (max 0.5mm))`, same condition → 9.
  - `DiffPairThroughAcCaps`: `{"TX_P","TX_AC_P"}` y 0, C at {10}, end 40 → 39.0; `{"TX_N","TX_AC_N"}` y 1, C at {12}, end 40.6 → 39.6. Condition `A.inNetChain('TX_*')`: `net_chain_skew (max 0.5mm) (within_diff_pairs)` → 1; `(max 0.7mm)` → 0; stock `skew (max 0.7mm) (within_diff_pairs)` → 2 (per-net 9.5/11.5 and 28.5/27.1).
  - `DdrByteLane` (**spec test 3**): `DQ0`…`DQ7`, `DM0` (nets `DQi`/`DQi_R`, `DM0`/`DM0_R`) at y = 0, 2, …, 16, one part at x = 5 + 3i, end 40 except DQ5 at 39.2; `DQS0_P`/`DQS0_N` plain at y = 18, 19, end 39.5 → every entry 39.0 except DQ5 38.2. Condition `A.inNetChain('DQ*') || A.inNetChain('DM0') || A.NetName == 'DQS0_*'`: `net_chain_skew (max 0.5mm)` → 1 (DQ5); stock `skew (max 0.5mm)` → 18; with `SetTimeDomainProfile( 6.0, 7.0 )`: `net_chain_skew (max 3ps)` → 1 (4.8 ps), `(max 5ps)` → 0.
  - `DdrByteLaneWithArrays` (Gabriel's Q5): the same lane with DQ0–DQ3 through RN1 and DQ4–DQ7 through RN2 (`R_Array_Convex_4x0402`, element pads 1 mm apart, at the parts' x) and DM0 through a 2-pad R → identical results to `DdrByteLane` (`net_chain_skew (max 0.5mm)` → 1, DQ5).
- [ ] **Steps 2–4:** FAIL (unknown token) → implement → `qa_pcbnew -t 'DRCNetChain:DRCSkew'` passes.
- [ ] **Step 5:** Save the `DdrByteLane` board as `qa/data/pcbnew/xsignals/byte_lane.*` (mode auto; rules: the 0.5 mm `net_chain_skew` and `net_chain_length (min 38.8mm) (opt 39mm) (max 39.2mm)` on `A.inNetChain('DQ*')`) for Tasks 10–13. Commit `xsignals: net_chain_skew (matched chain groups, P/N chains through AC caps)`.

## Phase D — Tuner

### Task 9: Tuner chain support from upstream; P/N chains in the skew tuner

**Files:**
- Port (`port:` commit): `pcbnew/generators/pcb_tuning_pattern.{h,cpp}`, `pcbnew/router/pns_router.h`, `pns_kicad_iface.{h,cpp}`, `pns_meander.{h,cpp}`, `pns_meander_placer_base.{h,cpp}`, `pns_meander_placer.cpp`, `pns_dp_meander_placer.cpp`, `pns_meander_skew_placer.{h,cpp}` (MR + 91b987854f + e03179edba); tests `qa/tests/pcbnew/net_chains/test_net_chain_skew_tuning.cpp` (`SignalSkewTuning`), `test_tuning_bridging_clamp.cpp` (`TuningBridgingClamp`). Conflicts: in `pcb_tuning_pattern.cpp` keep the 10.0.x behaviour of f670304351, c3314ab482, 678428b0e5, 24dcac87b7, e04e4773ca; in `pns_kicad_iface.h`/`pns_router.h` keep the rotated-frame declarations beside the new ones.
- Modify (fork commit): `pns_router.h`, `pns_kicad_iface.{h,cpp}`, `pns_meander_skew_placer.cpp`, `pns_dp_meander_placer.cpp`
- Test: `qa/tests/pcbnew/xsignals/test_xsignals_tuner.cpp`

**Interfaces:**
- Consumes: `ComputeNetChainTotals`, `NetRoutedLength` (Task 5).
- Produces:
```cpp
// PNS::ROUTER_IFACE
virtual bool GetChainExtras( NET_HANDLE aNet, long long& aLength, long long& aDelay ) const { return false; }
// PNS_KICAD_IFACE_BASE: chain total − NetRoutedLength( aNet ) (other members + bridges); false if no chain.
// GetSignalAggregate( P, N ): upstream meaning kept (other members' routed copper, bridges excluded), computed from
//   NetRoutedLength per member instead of scanning every track per net.
// MEANDER_SKEW_PLACER: active = len(active) + extras(active), coupled = len(coupled) + extras(coupled), each from
//   GetChainExtras of its own net (P and N may be in different, coupled chains); DP_MEANDER_PLACER adds
//   (extras(P) + extras(N)) / 2.
```

- [ ] **Step 1: Failing tests** (suite `XSignalsTuner`)
  - `ChainExtrasPerNet`: the `DiffPairThroughAcCaps` layout (Task 8) → `GetChainExtras(TX_P)` 29.5 mm (1.0 + 28.5), `GetChainExtras(TX_N)` 28.1 mm; a plain net → false.
  - `SkewReadoutMatchesDrc`: (9.5 + 29.5) − (11.5 + 28.1) = −0.6 mm, equal to chain total P − chain total N.
  - `AggregateKeepsUpstreamMeaning`: L2 → `GetSignalAggregate( L2_B, L2_B )` extra length 39.0 mm (9.5 + 29.5).
- [ ] **Steps 2–4:** FAIL → port + fork commits → `qa_pcbnew -t 'XSignalsTuner:SignalSkewTuning:TuningBridgingClamp'` and `-t 'PNS*:PnsWalkaroundArcs:PnsRotatedFrame:PnsRotatedRouting'` pass.
- [ ] **Step 5:** Commit `xsignals: P/N chain totals in the skew and diff-pair tuners`.

### Task 10: Chain total and Remaining on the tuner HUD

**Files:**
- Modify: `pcbnew/generators/pcb_tuning_pattern.{h,cpp}`, `pcbnew/xsignals/net_chain_totals.{h,cpp}`
- Test: `qa/tests/pcbnew/xsignals/test_xsignals_tuner.cpp`

**Interfaces:**
- Produces: `std::optional<int64_t> ChainRemaining( int64_t aTotal, const MINOPTMAX<int>& aTarget );` — target = opt if set, else the midpoint when both bounds are set → target − total; with one bound only: bound − total when it is violated, else 0; no bounds → nullopt. `TUNING_STATUS_VIEW_ITEM::SetChainRemaining( std::optional<double> )` draws a row "Remaining  +0.500 mm" (signed, time units when tuning by delay) under the chain row, green inside min/max, red outside. The HUD chain value and the msg-panel "Net Chain Full Length/Delay" come from `ComputeNetChainTotals()` plus the session's live delta (upstream's delta logic).

- [ ] **Step 1: Failing test** `ChainRemainingArithmetic`: target (60, 61, 62) mm with total 60.5 → +0.5 mm, 61.25 → −0.25; (min 60, max 62) with 60.5 → +0.5; (max 62 only) with 63 → −1.0, with 61 → 0; (min 60 only) with 59 → +1.0; no bounds → nullopt; (opt 363 ps) with 360 ps → +3 ps.
- [ ] **Steps 2–4:** FAIL → implement → `qa_pcbnew -t XSignalsTuner` passes.
- [ ] **Step 5:** Manual (build `pcbnew` and `pcbnew_kiface`, run `kicad-custom/scripts/kicad-custom --build-tree`): open `byte_lane`, tune `DQ5_R` → HUD shows "DQ5_R | DQ5", chain 38.2000 mm with 38.8/39.2, Remaining +0.800 mm turning green once inside. Screenshot under Xvfb if Gabriel is away. Commit `xsignals: chain total and Remaining on the tuning HUD`.

## Phase E — UI

### Task 11: Net inspector columns, highlight and select chain

**Files:**
- Port (`port:` commit): `pcbnew/widgets/pcb_net_inspector_panel.{h,cpp}`, `pcb_net_inspector_panel_data_model.h` (MR + f8d3dc3d4c + 0587fc24cb + 9b0a524585), the `group_by_net_chain` setting it needs, `pcbnew/tools/board_inspection_tool.{h,cpp}` (`HighlightNetChain`), `pcbnew/tools/pcb_selection_tool.{h,cpp}` (`selectNetChain`), `pcbnew/tools/pcb_actions.{h,cpp}`, the menu entries upstream adds, and from `pcb_painter.{h,cpp}` only the highlight-set code (no chain colours)
- Modify (fork commit): `pcb_net_inspector_panel.cpp`
- Test: `qa/tests/pcbnew/xsignals/test_net_chain_totals.cpp`

**Interfaces:**
- Consumes: `ComputeAllNetChainTotals` (Task 5).
- Produces: the inspector's chain values come from one `ComputeAllNetChainTotals()` per rebuild (replacing upstream's per-pad-pair loop); Net Chain and Chain Length (Chain Delay when the row is in time-domain units) are visible by default only when the board has chains.

- [ ] **Step 1: Failing test** `AllTotalsForInspector` (suite `NetChainTotals`): `byte_lane` → 9 entries; `DQ5` 38.2 mm, the others 39.0 mm.
- [ ] **Steps 2–4:** FAIL → port + fork commits → `qa_pcbnew -t NetChainTotals` passes; build `pcbnew_kiface`.
- [ ] **Step 5:** Manual: `byte_lane` → inspector shows Net Chain `DQ0`… and 39.0000 / 38.2000 mm; group-by-chain works; Inspect ▸ Highlight Net Chain on a `DQ3_R` track lights both nets; Select ▸ Net Chain selects both nets' copper; a board without chains shows the stock columns. Commit `xsignals: net inspector chain columns, highlight/select chain`.

### Task 12: Board Setup ▸ xSignals page

**Files:**
- Create: `pcbnew/xsignals/xsignals_panel_model.{h,cpp}`, `pcbnew/dialogs/panel_setup_xsignals.{h,cpp}` (hand-written wx, no `.fbp`)
- Modify: `pcbnew/dialogs/dialog_board_setup.{h,cpp}` (lazy sub-page under Design Rules after Tuning Profiles; Import Settings copies `m_XSignals`), `pcbnew/CMakeLists.txt`
- Test: `qa/tests/pcbnew/xsignals/test_xsignals_panel_model.cpp`

**Interfaces:**
- Consumes: `NET_CHAIN_BUILDER::Build`, `ComputeAllNetChainTotals`, `XSIGNALS_SETTINGS`.
- Produces:
```cpp
class XSIGNALS_PANEL_MODEL
{
public:
    XSIGNALS_PANEL_MODEL( BOARD& aBoard, const XSIGNALS_SETTINGS& aSettings );
    const NET_CHAINS&        Preview() const;                  // built from the edited settings; board untouched
    void                     SetMode( XSIGNALS_MODE aMode );   // rebuilds the preview
    bool Rename( const wxString& aChain, const wxString& aNewName, wxString* aError );
    bool SetEnds( const wxString& aChain, const wxString& aText, wxString* aError );  // "U1.3, U2.7"; "" clears
    const XSIGNALS_SETTINGS& Settings() const;
};
```
- `Rename` stores `m_ChainNames[first member full name, sorted] = new name` and drops other keys pointing into that chain; it rejects empty names, names with whitespace or `'`, and another chain's name. `SetEnds` needs exactly two existing `REF.PAD` pads on the chain's nets.
- Page: mode radio buttons (Off / Auto: every eligible 2-pad part / Only marked parts), a short help text (field and class names, two rule examples), a grid Chain | Members | Parts | Ends | Pair | Total | Notes with Chain and Ends editable; OK writes `m_XSignals` and calls `RebuildNetChains()`; read-only with a notice when `IsReadOnly()`.

- [ ] **Step 1: Failing tests** (suite `XSignalsPanelModel`)
  - `RenameStoresOverride`: L2 → `Rename("L2", "LANE0")` → `Preview().Find("LANE0")` has L2's members; `Settings().m_ChainNames == {{"L2", "LANE0"}}`.
  - `RenameRejectsBadNames`: `""`, `"A B"`, and an existing chain's name → false, `*aError` non-empty.
  - `SetEndsParsesPads`: `"U1.1, U2.1"` → ok and stored; `"U1.1"` → error contains "two pads"; `"U9.1, U2.1"` → error contains "U9.1".
  - `ModeChangeRebuildsPreview`: OFF → `Preview().All().empty()`; AUTO → 1 chain.
- [ ] **Steps 2–4:** FAIL → implement the model, then the page → `qa_pcbnew -t XSignalsPanelModel` passes; build `pcbnew_kiface`.
- [ ] **Step 5:** Manual: on `byte_lane` switch Off → the inspector's chain columns go and DRC finds no chain violations; Auto → 9 chains listed with totals; rename `DQ0` → `BL0_DQ0` survives save and reopen; field `xSignal=block` on DQ5's part → DQ5 leaves the list. Commit `xsignals: Board Setup page`.

## Phase F — Verification and hand-off

### Task 13: Compatibility, full suites, notes, stop

**Files:**
- Create: `qa/tests/pcbnew/xsignals/test_xsignals_compat.cpp`
- Modify: `kicad-custom/AGENTS.md` (status, "What xSignals changed" table, limitations, manual test recipe), `kicad-custom/docs/roadmap.md` (row 4 → "built, awaiting review")

- [ ] **Step 1: Failing tests** (suite `XSignalsCompat`)
  - `SavedBoardHasNoChainTokens`: build the byte lane, save with `PCB_IO_KICAD_SEXPR` → the text contains `(version 20260206)` and no `net_chain`; reload with the same project → the same 9 chain names and totals.
  - `ExistingBoardsHaveNoChains`: `KI_TEST::LoadBoard( "skew_group_matched_drc" )` → `GetNetChains().All().empty()` and no net has a chain.
- [ ] **Step 2:** `qa_pcbnew -t XSignalsCompat` passes.
- [ ] **Step 3: Stock 10 stand-in** (kicad-rotgrid is 10.0.8 without this feature; read-only use, scratch config): copy `byte_lane.*` to a temp dir; `KICAD_CONFIG_HOME=$(mktemp -d) ~/opt/kicad-rotgrid/bin/kicad-cli pcb drc --output <tmp>/r.rpt <tmp>/byte_lane.kicad_pcb` → with the `.kicad_dru` removed: exit 0 and a report; with it: the report names a rules error (expected, documented). `kicad_custom_xsignals` is still in the `.kicad_pro`.
- [ ] **Step 4:** In the worktree, build `kicad-cli` and run `build/kicad/kicad-cli pcb drc` on `byte_lane` → the report lists the DQ5 `net_chain_skew` violation and DQ5's `net_chain_length` violation.
- [ ] **Step 5:** Full `qa_pcbnew` and `qa_common` → no failures beyond `../baseline-xsignals.txt`; `$NB $WT/kicad-custom/scripts/build.sh --no-install --tests` passes.
- [ ] **Step 6:** Notes: AGENTS.md gets the file table, limitations (bussed/odd arrays never bridge; arrays only by field or `R_Array_*` name; branched chains' tuner extras approximate; stock v11 ignores fork chains; new rule tokens are a rules error in stock 10) and the manual recipe from Tasks 10–12. Commit `kicad-custom: xSignals done — notes, roadmap`. Push the branch to the fork; stop for Gabriel's review (no merge, no install).
