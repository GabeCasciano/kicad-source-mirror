# kicad-custom

Gabriel's patched KiCad 10, based on upstream **10.0.8** (the version shows as
`10.0.8-…-custom`). It is the KiCad on this machine (it replaces the flatpak)
and keeps its own settings, apart from any upstream KiCad. Boards and projects
stay readable by stock KiCad 10 unless a custom feature that needs new file
data is used.

What's in it so far:

- **Rotated grid** (PCB editor, Place menu: Grid Angle…, Align Grid to
  Footprint, Reset Grid Angle). The grid, cursor snapping and the interactive
  router (shove, walkaround, drag, 45°/90° corners) work square to the grid's
  angle. The angle is saved per board in the `.kicad_pro`. Details and history:
  `docs/plans/2026-12-09-rotated-grid.md`.
- **Adjust Shape** (PCB and footprint editors, right-click a zone, rule area or
  graphic polygon ▸ Shape Modification). Click a point on the edge, click out a
  path, click the edge again: the path becomes the new edge. Outside adds, inside
  cuts a notch. Details: `docs/plans/2026-12-29-adjust-shape-design.md`.
- Planned features, in order: `docs/roadmap.md`.

## Names and folders

| | kicad-custom | upstream KiCad (native) |
|---|---|---|
| Shown as | KiCad Custom (About, window titles, desktop entries) | KiCad |
| Start it | `kicad` or `kicad-custom [app] [file]`, or `pcbnew`, `eeschema`, `kicad-cli`, … | `kicad` |
| Install | `/opt/kicad-custom`, commands in `/usr/local/bin` | `/usr` |
| Settings | `~/.config/kicad-custom/10.0` | `~/.config/kicad/10.0` |
| Data (plugins, scripts, 3rd-party libs) | `~/.local/share/kicad-custom/10.0` | `~/.local/share/kicad/10.0` |
| Cache | `~/.cache/kicad-custom/10.0` | `~/.cache/kicad/10.0` |
| Desktop entries / app id | `org.kicad.kicad-custom*` | `org.kicad.kicad*` |

- Libraries: KiCad's official 10.0.8 symbol/footprint/3D/template libraries in
  `/opt/kicad-libraries/10.0`, put there by the first install (with
  `scripts/install-libraries.sh`, which clones KiCad's GitLab). The launcher
  passes them in as `KICAD10_*_DIR`.
- First start copies the current native settings (`~/.config/kicad/10.0`,
  i.e. the old rotated-grid build's) into its own folder; with none, it takes
  the flatpak's library tables. It never overwrites its own settings later
  (a kicad-cli run before the first start doesn't count as a start).
- KiCad files (`.kicad_pro`, `.kicad_pcb`, `.kicad_sch`, gerbers) open in
  kicad-custom; the install registers KiCad's file types for the whole system
  (`/usr/local/share`).
- Overriding the folders: `KICAD_CONFIG_HOME=X` puts the settings in `X/10.0`,
  as upstream (the launcher's first-start import goes there too).
  `KICAD_DOCUMENTS_HOME=X` and `KICAD_CACHE_HOME=X` put data and cache in
  `X/kicad-custom/10.0`, where upstream uses `X/kicad/10.0`, so both can share
  one `X` side by side.

## Build, install, run

```sh
kicad-custom/scripts/build.sh            # configure (first time), build, install, register
kicad-custom/scripts/build.sh --tests    # also run router, DRC, rotated-grid, identity tests
kicad-custom/scripts/build.sh --target pcbnew_kiface   # fast iteration, no install
kicad-custom --build-tree pcbnew         # run from this checkout's build folder
kicad-custom/scripts/install-system.sh --drop-before   # remove the build that the last install replaced
```

- The install goes to `/opt/kicad-custom`, owned by root, and asks for sudo
  (`scripts/install-system.sh`). The build it replaces stays as
  `/opt/kicad-custom.before` until `--drop-before` or the next install. To go
  back: remove `/opt/kicad-custom` and rename `.before` to it. With another
  `KICAD_PREFIX` the install is for this user only, as it was before 2027.

- Build deps: `build.sh` prints the `apt install` line if anything is missing.
- Installs come from the `custom/10.0` checkout only: the install refuses,
  before building, in a checkout on any other branch, since it would replace the
  daily kicad-custom (`--force` overrides). Building without installing
  (`--no-install`, `--target`) works on any branch.
- It also refuses while kicad-custom is running from the prefix; from a build folder configured for another build
  (`build.sh --check-only` runs just these checks).
- `kicad-custom/scripts/install-libraries.sh` fetches the libraries on their
  own (e.g. on a machine without the flatpak).
- Plugins: run the KiCAD-Plugins repo's `install.sh` after the first start;
  it links them into `~/.local/share/kicad-custom/10.0/plugins` too.
- Tests for the scripts: `kicad-custom/scripts/tests/test_*.sh`.

## Branches and checkouts

- `custom/10.0` — the integration branch; installs come from its checkout.
- `feature/<name>` — one per feature, each in its own git worktree with its
  own build folder (`KiCAD-Mods/worktrees/<name>`), removed once it is merged;
  the compile cache is shared between them.
- `rotgrid/10.0` — the earlier rotated-grid build. Its features are all in
  `custom/10.0`; its install was removed on 2027-01-02.

Moving to a new upstream 10.0.x: `git fetch upstream --tags`, then
`git rebase --onto 10.0.9 10.0.8 custom/10.0`, rebuild with `--tests`, push
with `--force-with-lease` (the fork is personal).
