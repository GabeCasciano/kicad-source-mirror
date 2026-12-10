# Feature #4 (xSignals: length/delay through series parts): research notes

Trees: `custom/10.0` @ d30d5b7255 (10.0.8 + rotated grid + rename); upstream/master @ d74cd5af30 (2026-12-09);
upstream/10.0 @ dcdc0f08d5 (10.0.9-rc1). Line numbers are master unless marked 10.0.8.

## TL;DR

Upstream's **Net Chains** are KiCad's xSignals. They are **master-only (v11)**: MR !2565, merged 2026-05-12, 37
commits, 176 files. Nothing is on 10.0 or 10.0.9-rc1.
**Chains are defined in the schematic**: 2-pin "passthrough" symbols drawn inline are inferred as bridges, and the
user commits and names a chain. The netlist carries chains to the board (`NETINFO_ITEM` gets a chain name and two
terminal pads), and both file formats are bumped. **The pcbnew half is substantial and fairly self-contained**:
series-part bridging length and delay, trunk and stub topology, the `net_chain_length`, `stub_length` and
`return_path` constraints, `inNetChain()` and related predicates, a tuner HUD with the chain total and chain min/max
and a derived per-net budget, and net inspector rows. **Gaps against the spec**: no component-class or field driven
inference, **no matched groups (skew) on chain totals**, AC-coupled diff pairs aren't paired, and the HUD has no
explicit "remaining".

**Recommendation: a hybrid.** Port the pcbnew half (about 4k lines). Replace the schematic-side source with a
pcbnew-side chain builder (component class, field, or auto), with overrides in `.kicad_pro` so files still open in
stock 10. Then add chain-total skew and diff-pair chain pairing.

## 1. Upstream history

- **MR !2565 "Adds Net Chain (signals) support"** (sethhillbrand, opened 2026-04-20, merged 2026-05-12, milestone
  11.0): https://gitlab.com/kicad/code/kicad/-/merge_requests/2565.
  - Fast-forwarded: 6f54b24fde..1cc816fa33, 37 commits (22 Seth Hillbrand, 15 Damjan Prerad).
  - Closes **#5838** "Wish: Signals (or grouping of multiple nets)", whose motivating case is series resistors.
  - Size: +34890 −367, which is about 10k lines of source, 3.4k wxFormBuilder, 7.6k QA tests and 13.7k QA data.
    The schematic side is about 8.7k lines and the pcbnew side about 4.5k.
  - Key commits: da76679024 (primitives, authored 2025-09-04), ad8cb24c00 (netclass, predicates), 9204d21cac
    (`stub_length`, `return_path`), fee5d3382b / 2c201fdbb6 (tuner HUD), 9ce11e3ba0 (`CHAIN_TOPOLOGY` DRC).
- **pcbnew follow-ups on master**: 515ba35bae (IPC API), c24c11a140 (partition API), f8d3dc3d4c and 0587fc24cb (net
  inspector chain values), 91b987854f (skew HUD), a8f4ae4b71 (chain netclass persisted in the board, #25065).
  a5e880ee32 + bbf9c95cd8 (JamesJCode, 2026-07-30) add a bridge propagation delay per tuning profile (**schema v2**,
  `net_chain_bridge_prop_delay`) and a DRC check that a chain's nets share one profile. MR !2763 "Restore the physical
  fallback for net chain bridge delay" was **closed unmerged** (2026-08-18), so bridge delay is 0 unless the profile
  sets it.
- **Schematic side rewritten in Sept 2026**: bab776a4e9, 4c5e2ad4ba (`NETCHAIN_MANAGER`), a46f628419, then a new
  connectivity engine (b2051cdd54 … 9f93bd95ba, 2026-09-17). Later schematic fixes won't apply to a May-era backport.
- **Issues** (https://gitlab.com/kicad/code/kicad/-/work_items/<n>): #20710 (chain highlighting, closed); #24498 and
  #25065 (chain netclass, fixed); #25620 (open, dead "Net chain" menu in the symbol editor). **#25843** "Net chain
  terminal pads are dropped when a board is loaded" was closed 2026-10-20, but the master code path is unchanged:
  `NETINFO_ITEM::Clear()` drops the pad pointers in `buildListOfNets()`, and `ResolveTerminalPads()` is only called
  from the parser, so after a reload DRC falls back from trunk to sum.

## 2. What exists on master

- **Schematic model.** `SCH_NETCHAIN` (`eeschema/sch_netchain.h`) holds the name, member nets, symbols, two terminal
  pins, a netclass and a colour. `NETCHAIN_MANAGER` (`eeschema/connectivity/conn_netchain_manager.cpp`, 1646 lines)
  holds potential (inferred) and committed (named) chains.
- **Inference** (`buildBridgeAdjacency`, about 113-230): a bridge is a symbol with **exactly 2 pins, both on wires**.
  It bridges if flagged FORCE, or if DEFAULT with no power pins and **both wires collinear** (drawn inline). BLOCK never
  bridges; the flag is `(passthrough default|block|force)` on the symbol in `.kicad_sch`. Power-touching edges are then
  dropped, power-adjacent leaves pruned, stubs trimmed from groups of more than 4 nets, and connected components become
  potential chains. **There is no component-class or field rule.**
- **UI**: a Schematic Setup panel, the Create Net Chain dialog, a pin context menu, highlighting, and ERC pin-to-pin
  checks. pcbnew has **no UI to create or edit chains**; they come only from the netlist or the board file.
- **Formats**: netlist tokens `net_chains`, `net_chain`, `net_chain_class`, `terminal_pins`; board
  `(net_chains (net_chain (name ..) (members (net ..)..) (terminal_pad <uuid>)..))`; board and schematic versions
  **20260512**; `.kicad_pro` `net_settings.net_chain_classes` and `net_chain_netclasses`.
- **PCB model and length**: `NETINFO_ITEM::m_netChain` and `m_terminalPads[2]` (`pcbnew/netinfo.h:122-146`).
  `net_chain_bridging.{h,cpp}`: a footprint with chain pads on two or more nets adds its pad-to-pad distance (the
  maximum pair for 3+ pads), and delay = length × the profile's bridge ps/mm. `drc_chain_topology.{h,cpp}` (831
  lines): trunk = the unique path between terminal pads, with stubs off it (status OK, NO_TERMINAL_PADS,
  DISCONNECTED or CYCLE).
- **DRC** (`drc_test_provider_matched_length.cpp`): `net_chain_length` (min/max, `time_domain`) checks the trunk, or
  the sum plus bridging as a fallback, and wins over `length`. Also `stub_length`, `return_path` (see feature 3), and
  the predicates `inNetChain('x')`, `hasNetChain()`, `inNetChainClass('x')`. **`skew` is still per net**
  (`checkSkews`, 188-319), and `within_diff_pairs` pairs nets by name: **no matched groups on chain totals.**
- **Tuner** (`pcb_tuning_pattern.cpp`): prefers `NET_CHAIN_LENGTH_CONSTRAINT` and subtracts bridging (516-601);
  placers subtract the other members' routed length (`ROUTER_IFACE::GetSignalAggregate`, `GetNetBoardLength`). The HUD
  shows "net | chain", the net value with net min/max, and the **chain total with chain min/max**, but no explicit
  "remaining". The diff-pair aggregate needs P and N **in one chain**, so AC-coupled pairs (two chains) get nothing.

## 3. Backport feasibility

- In the core pcbnew files, pre-MR master was still close to 10.0.8. `drc_test_provider_matched_length.cpp` differed
  by 12 lines and `pcb_tuning_pattern.cpp` by 169. **The MR is the right backport unit.**
- `git merge-tree` simulation of the squashed MR onto `custom/10.0`: **158 of 176 files merge cleanly; 18 conflict,
  27 hunks.** They are: API (`board.proto`, `api_pcb_enums.cpp`, skippable), `net_settings.{h,cpp}`,
  `sch_io_kicad_sexpr_parser.cpp`, `sch_file_versions.h`, `sch_edit_frame.h`, `pcb_tuning_pattern.cpp` (4 hunks,
  against a 10.0.x time-domain fix), `board_netlist_updater.h`, `pcb_netlist.h`, `pcb_io_kicad_sexpr.h`, and QA
  CMakeLists and tests. The only ones near fork code are `pns_kicad_iface.h` and `pns_router.h` (rotated frame):
  adjacent declarations, keep both.
- **The semantic risk is bigger than the textual risk.** The board and schematic versions 20260512 belong to master's
  11.0 sequence: stock 10 refuses those files, and v11 would assume intermediate features the fork never writes. It
  pulls in eeschema connection-graph internals, ERC, the netlist exporter and reader, and a 1.1k-line dialog.
  Upstream's later schematic fixes target the rewritten engine, and #25843 comes along.
- **The pcbnew half alone** is about 4.0k lines without netlist, I/O, API or wxFB code. Its conflicts are
  `pcb_tuning_pattern.cpp` (4 hunks) plus trivial header, CMake and QA ones. The fork doesn't touch DRC, generators,
  netinfo or the net inspector (checked with `git diff 10.0.8 custom/10.0`). The pcbnew follow-ups are small
  (c24c11a140 about 750 lines with tests, f8d3dc3d4c 292, 0587fc24cb 38, 91b987854f 95). a5e880ee32 changes the
  tuning-profile schema and dialog, so it **collides with feature 2**.

## 4. Gaps against the feature description

| Spec item | Master | Gap |
|---|---|---|
| Auto chains through 2-pin series parts | Schematic heuristic (inline wires) + commit and name | pcbnew-side auto builder |
| By component class or field | Per-symbol force/block only | Component class (in 10.0.8) or footprint field |
| Totals for length and delay | Trunk or sum + bridging; time domain works | Bridge delay is 0 by default (Q3) |
| DRC on totals | `net_chain_length`, `stub_length` | Port |
| Matched groups on totals | **None** (`skew` per net) | Group CONNECTIONs by chain before `checkSkews` |
| Diff pairs through AC caps | Not paired | Pair P and N chains (Q4) |
| Tuner shows total + remaining | Total and min/max; budget hidden | Add a "remaining" line |

## 5. Recommended approach (hybrid)

1. **Port the pcbnew half** of !2565 file by file from 1cc816fa33, plus the small follow-ups: the `NETINFO_ITEM` chain
   and terminal fields (fixing #25843 by resolving pads after `buildListOfNets`), `net_chain_bridging`,
   `drc_chain_topology`, the `net_chain_length` and `stub_length` constraints and items, the `inNetChain`,
   `hasNetChain` and `inNetChainClass` predicates, the tuner, HUD and `GetSignalAggregate`, and the net inspector and
   highlighting. Skip the netlist reader and updater, `pcb_io` net_chains, the API, eeschema, and upstream
   `return_path` (feature 3 owns it). Keep upstream's identifiers and rule tokens so `.kicad_dru` files carry over to v11.
2. **Fork-only `NET_CHAIN_BUILDER`** (pcbnew). A footprint bridges when it has exactly two connected pads on different
   nets and passes a filter: a component class (for example `SeriesPart`; `pcbnew/component_classes/` is in 10.0.8),
   or a footprint field such as `xSignal` = auto, force or block (synced from the symbol field on Update PCB), or, in
   auto mode, any 2-pad part not touching a power or plane net. Bridges are joined with union-find. Terminals are the
   remaining pads when there are exactly two, otherwise set by the user. The builder rebuilds on load, netlist update
   and connectivity change; the result is derived, so it needs no undo.
3. **Persistence**: user overrides (names, terminals, chain class, block list) go under one top-level `.kicad_pro` key,
   following the fork's `rotated_grid` precedent, which stock 10 keeps untouched. Avoid master's
   `net_settings.net_chain_*` keys. `.kicad_pcb` and `.kicad_sch` formats stay unchanged.
4. **Fork additions**: chain-total `skew`, with `within_diff_pairs` pairing chains; a diff-pair tuner aggregate for P
   and N chains; a HUD line "remaining = target − routed − bridging".
5. Rough effort: step 1 is 3-4 days (mostly tests and the tuner merge); step 2 is 2-3 days, with a small Board Setup
   panel; step 4 is about 2 days.

## 6. Key files (10.0.8 unless new)

- Model: `pcbnew/netinfo.h`, `netinfo_item.cpp`, `netinfo_list.cpp`, `board.{h,cpp}`; new
  `pcbnew/net_chain_bridging.{h,cpp}`, `pcbnew/drc/drc_chain_topology.{h,cpp}`, `pcbnew/net_chain_builder.{h,cpp}`.
- DRC: `pcbnew/drc/drc_rule.h`, `drc_rule_parser.cpp`, `drc_item.{h,cpp}`, `drc_engine.cpp`, and
  `drc_test_provider_matched_length.cpp` (gather loop at 361, `checkSkews` at 147). Also
  `common/drc_rules.keywords`, `pcbnew/pcbexpr_functions.cpp` (registration around 1647), and the rules help files.
- Tuner and router: `pcbnew/generators/pcb_tuning_pattern.{h,cpp}` (constraint lookup at 448, 1970 and 2244; HUD at
  108-161 and 2035-2079); `pcbnew/router/pns_router.h` and `pns_kicad_iface.{h,cpp}` (the fork changes these);
  `pns_meander_placer*.cpp`, `pns_dp_meander_placer.cpp`, `pns_meander_skew_placer.{h,cpp}`.
- UI and settings: `pcbnew/widgets/pcb_net_inspector_panel.{h,cpp}`, `pcbnew/tools/board_inspection_tool.cpp`,
  `pcb_painter.cpp`, a Board Setup panel, and `common/project/project_file.{h,cpp}` (a top-level key).

## 7. Test plan sketch

- Port upstream's pure-pcbnew tests, rewriting boards to version 20260206 with chains set by the builder:
  `qa/tests/pcbnew/net_chains/` (total_length, bridging_delay, trunk_delay, partition, skew_tuning,
  tuning_bridging_clamp, terminal_pads) and `qa/tests/pcbnew/drc/` (chain_topology, chain_length_trunk,
  length_with_chain, stub_length, tuner_chain_bridging_agreement).
- Builder unit tests: 0, 1 and 2 series parts; class and field filters; force and block; power and plane exclusion;
  3-pad parts ignored; stable names.
- Boards in `qa/data/pcbnew/xsignals/`: no series part (total = `length`); R series (L1 + L2 + bridge); R + C; DP
  through AC caps (chains paired, `skew within_diff_pairs` on totals); a 4-chain matched group with one chain 1 mm long
  (1 violation); a time-domain variant; a T-stub for `stub_length`.
- Tuner: budget = target − other routed − bridging, clamped; HUD values through `TUNING_STATUS_VIEW_ITEM`.
- Run with `qa_pcbnew --run_test=NetChain*,DRCChain*,XSignals*`.

## 8. Dependency on feature 2

Soft. Delay totals already use the tuning-profile ps/mm through `LENGTH_DELAY_CALCULATION` in 10.0.8; feature 2 only
makes those values computed. If the bridge delay lives in the profile, use upstream's JSON key
`net_chain_bridge_prop_delay`, and land it together with feature 2's profile and dialog changes. Feature 3 owns
`return_path`.

## 9. Open questions for Gabriel

1. **Where are chains defined?** (a) The full upstream backport: chains in the schematic and new
   `.kicad_sch`/`.kicad_pcb`/netlist syntax, so files no longer open in stock KiCad 10. (b) Derived in pcbnew from
   component class, field or auto, with overrides in `.kicad_pro`, so files stay stock-compatible. Recommended: (b).
2. **Names in auto mode** (rules say `inNetChain('DDR_DQ*')`): derive them from a terminal net name, or must the user
   name each chain?
3. **Delay through a series part**: 0, pad-to-pad length × layer ps/mm (upstream before July 2026), one value per
   tuning profile (upstream v2), or a per-footprint field?
4. **AC-coupled pairs**: pair the P and N chains by chain-name suffix (`_P`/`_N`), or by the terminal nets'
   diff-pair names?

Sources: GitLab REST API (MRs !2565 and !2763; issues) on 2026-12-09; `git log`, `show`, `grep` and `merge-tree` on
upstream/master, upstream/10.0 and custom/10.0.
