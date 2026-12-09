# Rename the patched KiCad build to "kicad-custom" — design

Approved by Gabriel 2026-12-09 ("Start working on the plan"). Task 0 of his
feature list: done first, on its own branch, merged before any feature.

## Why

The patched KiCad 10 (today "kicad-rotgrid") becomes the base for a series of
features (impedance profiles, return-path DRC, xSignals, SI, PDN, any-angle
routing). It needs one stable identity, **kicad-custom**, that installs and runs
beside upstream KiCad without touching upstream's settings, and that always shows
which upstream release it is built on.

## Goals

- Identifies as kicad-custom wherever a user or packager looks: About dialog,
  window titles, `--version`, install prefix, launcher, desktop entries, app id.
- Version keeps the upstream number: `10.0.8-…-custom`.
- Side by side with upstream: own install prefix, own launcher, own desktop
  files and icons, own **config** (`~/.config/kicad-custom/10.0`), data and
  cache folders. Library tables and default library paths still point at the
  stock (flatpak) libraries.
- Gabriel's running rotated-grid KiCad is never disturbed.

## Non-goals / anti-goals

- No file-format change; the generator name/version written into saved files
  stays upstream's. A board saved without custom features opens in KiCad 10.
- No renaming of the executables inside the install (kicad, pcbnew, …): KiWay
  loads `_pcbnew.kiface` etc. by name and the IPC plugin runner expects them.
  The separate prefix + a `kicad-custom` launcher give the side-by-side split.
- ~~Not the default handler for KiCad files (the flatpak stays default).~~
  Superseded 2026-12-09 — see "Change: kicad-custom replaces the flatpak".
- Nothing installed over `~/opt/kicad-rotgrid`; it stays until Gabriel removes it.

## Approaches considered

1. **Build-time knobs + small source edits (chosen).** `KICAD_CONFIG_DIR`
   (already a CMake cache var) names the config folder; a new compile-time
   name constant replaces the hardcoded `"kicad"` for the data and cache
   folders; one display-name constant ("KiCad Custom") feeds About/titles;
   `KICAD_VERSION_EXTRA=custom`; desktop/MIME/metainfo files installed under
   new ids. Small, reviewable, survives rebases onto new 10.0.x tags.
2. **Launcher-only (env vars `KICAD_CONFIG_HOME`, `KICAD_CACHE_HOME`).** No
   source change, but the About box, titles and `--version` still say KiCad,
   and starting the binary without the launcher writes upstream's folders.
   Fails the "everywhere" requirement.
3. **Rename every executable and library.** Meets "separate binary names"
   literally but touches KiWay, the plugin runner, the CMake install layout
   and packaging scripts — large, fragile under rebases, no user benefit over
   a separate prefix.

## Decisions (Gabriel's, from the spec and the approved short design)

- Display name "KiCad Custom"; version suffix `custom`.
- Separate config, data and cache folders; first start copies the current
  rotated-grid settings from `~/.config/kicad/10.0`.
- Install prefix `~/opt/kicad-custom`; `kicad-custom` on PATH (bemenu lists it).
- Desktop entries + icons of its own; offered in "Open with" for KiCad files,
  not the default.
- `install.sh` (plugins repo) also links plugins into the kicad-custom data folder.
- Where things live (Gabriel, 2026-12-09): all kicad-custom work — notes, plans,
  build/launch scripts — lives in this fork under `kicad-custom/`, not in the
  KiCAD-Plugins repo. That repo keeps only its plugins and the legacy
  kicad-rotgrid tooling that the running install uses.
- Branches: `feature/kicad-custom` from `rotgrid/10.0`, merged into a new
  integration branch `custom/10.0`; every later feature branches from
  `custom/10.0` in its own git worktree + build dir (shared ccache).
- Deliverable includes a list of every place changed.

## Change: kicad-custom replaces the flatpak (Gabriel, 2026-12-09)

Asked mid-implementation: "Can we drop the flatpak version of kicad, the source
version is so much nicer". Chosen: replace it fully.

- Libraries move out of the flatpak: `kicad-custom/scripts/install-libraries.sh`
  puts the official 10.0.8 libraries in `~/opt/kicad-libraries/10.0/{symbols,
  footprints,3dmodels,template}` — copied from the flatpak's library packages
  while installed, else cloned from KiCad's GitLab at tag `10.0.8`. Both
  launchers (kicad-custom and the legacy kicad-rotgrid) look there first.
- kicad-custom is the default app for every KiCad file type (`.kicad_pro`,
  `.kicad_pcb`, `.kicad_sch`, gerbers), pinned explicitly in `mimeapps.list`.
- KiCad's file types (`*.kicad_pcb` …) were defined on this machine only by the
  flatpak; kicad-custom's MIME definitions and file icons are installed into the
  user's MIME database and icon theme.
- The flatpak itself (`org.kicad.KiCad` + its 4 library packages) is uninstalled
  only after Gabriel has tried kicad-custom, and with his go-ahead at that time.
  Its settings folder (`~/.var/app/org.kicad.KiCad`) is left in place.

## Left to the builder

- Exact constant/macro names and where they live (e.g. alongside
  `KICAD_CONFIG_DIR` in the top-level CMakeLists).
- Desktop-file/icon ids (proposal: `org.kicad.kicad-custom*`), and how the
  installed icons are found from a `~/opt` prefix (absolute icon paths in the
  user desktop files are fine).
- Whether the X11/Wayland window class changes (only if it doesn't disturb
  single-instance checks or settings paths).

## Verification

- Builds in its own worktree/build dir; existing PNS + DRC suites and the
  rotated-grid tests pass.
- `kicad-cli version` shows `…-custom`; About/titles say KiCad Custom
  (screenshot or string check).
- Settings written only under `~/.config/kicad-custom`, `~/.local/share/kicad-custom`,
  `~/.cache/kicad-custom` (checked by running kicad-cli with a scratch HOME).
- A board + project saved by kicad-custom opens in the flatpak KiCad 10 with no
  warnings; `rotated_grid` key survives.
