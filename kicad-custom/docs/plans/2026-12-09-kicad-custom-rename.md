# Rename to kicad-custom — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The patched KiCad 10 identifies as **kicad-custom** (About, titles, version, folders, launcher, desktop entries, app id) and installs beside upstream without touching upstream's settings.

**Architecture:** Reuse KiCad's own variant knobs — `KICAD_CONFIG_DIR`, `KICAD_VERSION_EXTRA`, and the flatpak/nightly app-id machinery in `cmake/KiCadAppNames.cmake` — plus two new compile-time names (product display name, user data/cache dir name) and three small pure helpers that brand titles. Packaging (build script, launcher, desktop files, MIME defaults) lives in this fork under `kicad-custom/scripts/`; the KiCAD-Plugins repo only learns the new plugin folder.

**Tech Stack:** C++17/wxWidgets 3.2 (KiCad 10.0.8), CMake + Ninja + mold + ccache, Boost.Test (`qa_common`), bash.

**Spec:** `kicad-custom/docs/plans/2026-12-09-kicad-custom-rename-design.md` (this repo). Read it first, and `kicad-custom/AGENTS.md`.

**Repos and paths (this machine, gabe-deb-desk):**
- KiCad source: `/home/gabe/Documents/Project/KiCAD-Mods/kicad-source-mirror` (fork `GabeCasciano/kicad-source-mirror`; branch `rotgrid/10.0` = what Gabriel is running from `~/opt/kicad-rotgrid`). Its `build/` dir is the rotgrid build.
- Worktree for this work: `/home/gabe/Documents/Project/KiCAD-Mods/worktrees/kicad-custom` (branch `feature/kicad-custom`, already created), build dir `<worktree>/build`. All fork-specific non-source files go under `<worktree>/kicad-custom/`.
- Integration checkout (created in Task 6): `/home/gabe/Documents/Project/KiCAD-Mods/worktrees/custom` on `custom/10.0`; installs and the `~/.local/bin/kicad-custom` link come from there.
- KiCAD-Plugins (`/home/gabe/Documents/Project/KiCAD-Mods/KiCAD-Plugins`, push to `main` allowed): only `install.sh` changes. Its `kicad-build/` stays as the legacy kicad-rotgrid tooling — don't modify it.

## Global Constraints

- Display name **`KiCad Custom`**; folder/id name **`kicad-custom`**; version suffix **`custom`** (`10.0.8-…-custom`); install prefix **`~/opt/kicad-custom`**; launcher **`kicad-custom`** on PATH via `~/.local/bin`.
- Config `~/.config/kicad-custom/10.0`, data `~/.local/share/kicad-custom/10.0`, cache `~/.cache/kicad-custom/10.0`. Env overrides `KICAD_CONFIG_HOME`, `KICAD_DOCUMENTS_HOME`, `KICAD_CACHE_HOME` keep working.
- No file-format change: generator name/version in saved `.kicad_pcb`/`.kicad_sch`/`.kicad_pro` stay upstream's (`pcbnew`, `eeschema`, `10.0`).
- Executable names inside the install stay upstream's (kicad, pcbnew, eeschema, kicad-cli, …).
- Shared on purpose (do not rename): the instance-checker dir `/tmp/org.kicad.kicad` (keeps both apps from opening the same file at once) and the IPC socket dir (`/tmp/kicad/api*.sock`, already per-process when taken).
- **Never** install over, rebuild in place of, or stop `~/opt/kicad-rotgrid`; leave `kicad-build/kicad-rotgrid`, `kicad-rotgrid.desktop.in` and `~/.local/share/applications/kicad-rotgrid.desktop` as they are. Build only in the worktree.
- The flatpak (`org.kicad.KiCad*.desktop`) stays the default handler for every KiCad MIME type whose default is not already something else Gabriel chose (today `.kicad_pro` → `kicad-rotgrid.desktop`: leave it).
- Commits end with:
  `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>` and
  `Claude-Session: https://claude.ai/code/session_01TnYqLYATbjcuKJAeUEfADd`

## Review Focus

1. A user who sets `KICAD_CONFIG_HOME` (or `KICAD_DOCUMENTS_HOME` / `KICAD_CACHE_HOME`) gets exactly that folder, as upstream — pinned in Task 2.
2. Titles never get the product name twice (manager title already says "KiCad Custom 10.0"; empty titles; titles from translations) — pinned in Task 3.
3. Second and later starts never overwrite `~/.config/kicad-custom/10.0` (first-run copy happens only when it doesn't exist) — pinned in Task 5.
4. Installing while a kicad-custom instance is running is refused (the running binaries would be replaced under it) — pinned in Task 5.
5. After install, `.kicad_pcb` and `.kicad_sch` still open in the flatpak and `.kicad_pro` still opens wherever it did before — pinned in Task 5.

---

### Task 1: Build script in the fork, baseline test results

**Files:**
- Create: `kicad-custom/scripts/build.sh`, `kicad-custom/scripts/link-fixups.cmake` (start from KiCAD-Plugins `kicad-build/build.sh` and `link-fixups.cmake`)
- Create: `/home/gabe/Documents/Project/KiCAD-Mods/worktrees/baseline-rotgrid.txt` (test summary, not committed)

**Interfaces:**
- Produces: branch `feature/kicad-custom` (from `rotgrid/10.0` @ a3f8adf); baseline pass/fail list used by Task 6.
- Produces: `kicad-custom/scripts/build.sh` building the checkout it lives in (`SRC=$(git -C "$HERE" rev-parse --show-toplevel)`, `BUILD=$SRC/build`; `KICAD_SRC`/`KICAD_BUILD` still override; no cloning), `KICAD_PREFIX=~/opt/kicad-custom`; same options as the old script (`--no-install`, `--target`, `--tests`, `--reconfigure`); no `-DKICAD_VERSION_EXTRA` flag (the source default from Task 2 applies); exports `CCACHE_BASEDIR=/home/gabe/Documents/Project/KiCAD-Mods`, `CCACHE_NOHASHDIR=1`, `CCACHE_MAXSIZE=80G` so worktrees share the cache. These must land before the worktree is first configured, or the cache keeps `-rotgrid`.

- [ ] **Step 1: Worktree** — already created (`git worktree list` shows `worktrees/kicad-custom` on `feature/kicad-custom`).

- [ ] **Step 2: Record the baseline on the existing rotgrid build (no rebuild)**

Run both full suites from `kicad-source-mirror/build`:
`KICAD_RUN_FROM_BUILD_DIR=1 build/qa/tests/pcbnew/qa_pcbnew --report_level=short --color_output=no`
and the same for `build/qa/tests/common/qa_common`; save the summaries plus the list of failing test names (`--log_level=error`) to `baseline-rotgrid.txt`.
Expected: a summary line per binary. Upstream-failing tests are fine; they are the baseline Task 6 compares against.

- [ ] **Step 3: Write `kicad-custom/scripts/build.sh` + `link-fixups.cmake`** as listed under Interfaces; `bash -n` passes and `build.sh --help` prints the options. Commit in the worktree: `"kicad-custom: build script in the fork; shared ccache across worktrees"`.

### Task 2: Names in CMake and the user folders

**Files:**
- Modify: `CMakeLists.txt:344-346` (KICAD_CONFIG_DIR default; add `KICAD_PRODUCT_NAME`, `KICAD_USER_DIR_NAME`)
- Modify: `common/CMakeLists.txt:38` (`KICAD_VERSION_EXTRA` default `custom`)
- Modify: `include/paths.h:35-39` (`KICAD_PATH_STR` on Linux)
- Create: `qa/tests/common/test_custom_build_identity.cpp`; Modify: `qa/tests/common/CMakeLists.txt` (add it)

**Interfaces:**
- Produces: compile definitions `KICAD_PRODUCT_NAME` (C string literal `"KiCad Custom"`) and `KICAD_USER_DIR_NAME` (`"kicad-custom"`), visible to every target (same mechanism as `KICAD_CONFIG_DIR`).

- [ ] **Step 1: Write the failing tests** (suite `CustomBuildIdentity`; unset the three env overrides in a fixture and restore them after)

```cpp
BOOST_AUTO_TEST_CASE( ConfigFolderIsKicadCustom )
{   // ends with "/kicad-custom/10.0"
    BOOST_CHECK( PATHS::CalculateUserSettingsPath( true, false ).EndsWith( wxS( "/kicad-custom/10.0" ) ) );
}
BOOST_AUTO_TEST_CASE( DataAndCacheFoldersAreKicadCustom )
{
    BOOST_CHECK( PATHS::GetUserPluginsPath().Contains( wxS( "/kicad-custom/10.0/" ) ) );
    BOOST_CHECK( PATHS::GetUserCachePath().Contains( wxS( "/kicad-custom/10.0" ) ) );
}
BOOST_AUTO_TEST_CASE( EnvOverrideStillWins )
{   // KICAD_CONFIG_HOME=/tmp/kc-test -> CalculateUserSettingsPath(true,true) == "/tmp/kc-test/10.0"
}
BOOST_AUTO_TEST_CASE( VersionKeepsUpstreamNumberWithCustomSuffix )
{
    BOOST_CHECK( GetBuildVersion().StartsWith( wxS( "10.0.8" ) ) );
    BOOST_CHECK( GetBuildVersion().EndsWith( wxS( "-custom" ) ) );
}
BOOST_AUTO_TEST_CASE( InstanceCheckerStaysShared )
{
    BOOST_CHECK( PATHS::GetInstanceCheckerPath().Contains( wxS( "org.kicad.kicad" ) ) );
}
```

- [ ] **Step 2: No red run for this task.** The implementation changes global compile definitions, so a red run would cost a second full cold build (~25 min). The folder/version cases would fail on the unmodified tree by construction ("kicad/10.0", "-rotgrid"); `InstanceCheckerStaysShared` and `EnvOverrideStillWins` are characterization tests that must pass before and after.

- [ ] **Step 3: Implement**
  - `CMakeLists.txt`: `KICAD_CONFIG_DIR` default `"kicad-custom"`; new cache STRINGs `KICAD_PRODUCT_NAME "KiCad Custom"` and `KICAD_USER_DIR_NAME "kicad-custom"`, each added with `add_compile_definitions( NAME="${VALUE}" )` next to `KICAD_CONFIG_DIR`.
  - `common/CMakeLists.txt`: `KICAD_VERSION_EXTRA` default `"custom"`.
  - `include/paths.h`: non-Mac/Windows `KICAD_PATH_STR` becomes `wxT( KICAD_USER_DIR_NAME )`.
- [ ] **Step 4: First (cold) build of `qa_common` in the worktree, then run the suite; expect PASS**

```bash
/home/gabe/Documents/Project/KiCAD-Mods/worktrees/kicad-custom/kicad-custom/scripts/build.sh --target qa_common
KICAD_RUN_FROM_BUILD_DIR=1 /home/gabe/Documents/Project/KiCAD-Mods/worktrees/kicad-custom/build/qa/tests/common/qa_common -t CustomBuildIdentity
```

- [ ] **Step 5: Commit** — `git commit -m "kicad-custom 1/n: own config, data and cache folders; version suffix"` (files above).

### Task 3: Product name in About, window titles, app display name

**Files:**
- Modify: `include/build_version.h`, `common/build_version.cpp` (three helpers)
- Modify: `include/eda_base_frame.h:544-546` (`GetAboutTitle`, `GetUntranslatedAboutTitle`), `common/eda_base_frame.cpp` (`SetTitle` override)
- Modify: `kicad/kicad_manager_frame.cpp:288,1301,1303`, `kicad/kicad.cpp:97`
- Test: `qa/tests/common/test_custom_build_identity.cpp`

**Interfaces:**
- Produces (in `build_version.h`, `KICOMMON_API`):
  - `wxString GetProductName();` → `"KiCad Custom"` (from `KICAD_PRODUCT_NAME`)
  - `wxString BrandAboutTitle( const wxString& aTitle );` — a title starting with `"KiCad"` but not with the product name gets that leading `"KiCad"` replaced (`"KiCad PCB Editor"` → `"KiCad Custom PCB Editor"`); anything else unchanged.
  - `wxString BrandWindowTitle( const wxString& aTitle );` — appends `" — KiCad Custom"` unless `aTitle` already contains the product name or is empty.

- [ ] **Step 1: Write the failing tests**

```cpp
BOOST_AUTO_TEST_CASE( ProductName ) { BOOST_CHECK_EQUAL( GetProductName(), wxS( "KiCad Custom" ) ); }
BOOST_AUTO_TEST_CASE( AboutTitles )
{
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "KiCad PCB Editor" ) ), wxS( "KiCad Custom PCB Editor" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "KiCad" ) ), wxS( "KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "KiCad Custom" ) ), wxS( "KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "Éditeur de PCB" ) ), wxS( "Éditeur de PCB" ) );
}
BOOST_AUTO_TEST_CASE( WindowTitles )
{
    BOOST_CHECK_EQUAL( BrandWindowTitle( wxS( "board — PCB Editor" ) ),
                       wxS( "board — PCB Editor — KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandWindowTitle( wxS( "proj — KiCad Custom 10.0" ) ),
                       wxS( "proj — KiCad Custom 10.0" ) );
    BOOST_CHECK_EQUAL( BrandWindowTitle( wxEmptyString ), wxEmptyString );
}
```

- [ ] **Step 2: Build `qa_common`, run `-t CustomBuildIdentity`; expect FAIL** (helpers undefined → compile error).

- [ ] **Step 3: Implement**
  - The three helpers in `common/build_version.cpp`.
  - `EDA_BASE_FRAME::GetAboutTitle()` returns `BrandAboutTitle( wxGetTranslation( m_aboutTitle ) )`; `GetUntranslatedAboutTitle()` returns `wxString` (by value) `BrandAboutTitle( m_aboutTitle )` — this feeds the About box and `GetVersionInfoData` ("Application: KiCad Custom PCB Editor").
  - `EDA_BASE_FRAME` overrides `void SetTitle( const wxString& aTitle ) override` → `wxFrame::SetTitle( BrandWindowTitle( aTitle ) )`.
  - `kicad_manager_frame.cpp`: the three `"KiCad"` title literals use `GetProductName()`; `kicad.cpp:97` `SetAppDisplayName( GetProductName() )`.

- [ ] **Step 4: Build `qa_common` + `kicad` + `pcbnew_kiface`; run `-t CustomBuildIdentity`; expect PASS.**

- [ ] **Step 5: Commit** — `"kicad-custom 2/n: product name in About, window titles and app name"`.

### Task 4: App id, desktop entries, icons, MIME/metainfo file names

**Files:**
- Modify: `cmake/KiCadAppNames.cmake` (a kicad-custom block after the flatpak one, active when not `KICAD_BUILD_FLATPAK`)
- Modify: `resources/CMakeLists.txt:107` (icon renaming runs when `KICAD_ICON_PREFIX` is set, not only for flatpak)
- Modify: `resources/linux/launchers/*.desktop.in` (6 files: `Name=` uses `@KICAD_PRODUCT_NAME@` in place of `KiCad`), `resources/linux/metainfo/org.kicad.kicad.metainfo.xml.in:7` (`<name>KiCad</name>` → `@KICAD_PRODUCT_NAME@`)
- Create: `kicad-custom/scripts/tests/test_install_layout.sh`

**Interfaces:**
- Produces: installed `share/applications/org.kicad.kicad-custom.desktop` and `org.kicad.kicad-custom.{pcbnew,eeschema,gerbview,pcbcalculator,bitmap2component}.desktop`; icons `share/icons/hicolor/*/apps/org.kicad.kicad-custom.{svg,png}` and `org.kicad.kicad-custom.<name>.*`; `KICAD_DESKTOP_APP_NAME="org.kicad.kicad-custom"`. Task 5 reads these from `$PREFIX/share`.
- Values: `KICAD_APP_NAME`/`KICAD_APP_PREFIX`/`KICAD_ICON_PREFIX`/`KICAD_DESKTOP_FILE_ICON_KICAD`/`KICAD_MIME_FILE_PREFIX` = `org.kicad.kicad-custom`; `KICAD_DESKTOP_FILE_ICON_PREFIX`/`KICAD_MIME_ICON_PREFIX` = `org.kicad.kicad-custom.`; `KICAD_PROVIDES_APP_ID` = `org.kicad.kicad-custom` (it isn't the same app as org.kicad.kicad, and the metainfo template always emits a `<provides>` id).

- [ ] **Step 1: Write the failing layout test** — `test_install_layout.sh <staged-root>` asserts, with clear messages:
  `usr/share/applications/org.kicad.kicad-custom.desktop` exists with `Name=KiCad Custom` and `Icon=org.kicad.kicad-custom`; `org.kicad.kicad-custom.pcbnew.desktop` has `Name=KiCad Custom PCB Editor (Standalone)`; `usr/share/icons/hicolor/scalable/apps/org.kicad.kicad-custom.svg` exists; **no** `org.kicad.kicad.desktop` and no icon named `kicad.svg` were installed.

- [ ] **Step 2: Stage an install and run it; expect FAIL**

```bash
B=/home/gabe/Documents/Project/KiCAD-Mods/worktrees/kicad-custom/build
S=/tmp/claude-1000/s/102016072968/scratchpad/stage
ninja -C "$B" metadata
rm -rf "$S"; DESTDIR="$S" cmake --install "$B" --component resources --prefix /usr
/home/gabe/Documents/Project/KiCAD-Mods/worktrees/kicad-custom/kicad-custom/scripts/tests/test_install_layout.sh "$S"
```
Expected: FAIL on the desktop file name.

- [ ] **Step 3: Implement** the CMake block, the icon-renaming condition and the `.in` name substitutions (configure_file already runs over these files with `@VAR@`). Reconfigure (`kicad-custom/scripts/build.sh --reconfigure --target metadata`).

- [ ] **Step 4: Re-stage and run the test; expect PASS.**

- [ ] **Step 5: Commit** (with the test script) — `"kicad-custom 3/n: own app id, desktop entries, icons, metainfo"`.

### Task 5: Packaging: launcher, build.sh, desktop registration, plugins

**Files:**
- Create (fork): `kicad-custom/scripts/kicad-custom` (launcher), `kicad-custom/scripts/tests/test_launcher.sh`, `kicad-custom/scripts/tests/test_desktop_install.sh`, `kicad-custom/README.md`
- Modify (fork): `kicad-custom/scripts/build.sh`
- Modify (KiCAD-Plugins): `install.sh`
- Untouched: KiCAD-Plugins `kicad-build/` (legacy kicad-rotgrid)

**Interfaces:**
- Consumes: Task 4's installed desktop/icon names under `$PREFIX/share`.
- Produces:
  - `kicad-custom [kicad|pcbnew|eeschema|gerbview|pcb_calculator|bitmap2component|pl_editor] [args…]` (default `kicad`); `--build-tree` as in `kicad-rotgrid`; `--dry-run` prints the env (`KICAD10_*_DIR`) and the command it would exec, then exits 0 (used by tests).
  - `build.sh --desktop-only`: redo only the desktop/PATH registration (for tests and repairs).

- [ ] **Step 1: Write the failing tests** (both run with a scratch `HOME`, `XDG_CONFIG_HOME`, `XDG_DATA_HOME`)
  - `test_launcher.sh`: (a) with `~/.config/kicad/10.0/{pcbnew.json,fp-lib-table}` present and no `kicad-custom` folder, `kicad-custom --dry-run` creates `~/.config/kicad-custom/10.0/` with both files; (b) a second run after changing the source file leaves the copy unchanged; (c) without `~/.config/kicad/10.0`, it copies only the flatpak lib tables (as `kicad-rotgrid` does); (d) `kicad-custom --dry-run pcbnew x.kicad_pcb` prints `…/bin/pcbnew x.kicad_pcb`.
  - `test_desktop_install.sh`: with a fake `$PREFIX/share/applications` + icons (copy from the Task 4 stage), `build.sh --desktop-only` writes `~/.local/share/applications/org.kicad.kicad-custom*.desktop` whose `Exec=` starts with the launcher path and whose `Icon=` is an absolute existing file; `xdg-mime query default application/x-kicad-pcb` → `org.kicad.KiCad.pcbnew.desktop` and `application/x-kicad-schematic` → `org.kicad.KiCad.eeschema.desktop` (pin set when the default was empty or a kicad-custom id); a pre-set `application/x-kicad-project` default (`kicad-rotgrid.desktop`) is unchanged; `~/.local/bin/kicad-custom` links to the launcher.

- [ ] **Step 2: Run both; expect FAIL** (launcher missing, option unknown).

- [ ] **Step 3: Implement**
  - Launcher: from `kicad-rotgrid` (library env, flatpak lib-table copy, symlink-safe `HERE`, sibling-source detection) plus the first-run config copy (`cp -a ~/.config/kicad/10.0 → ~/.config/kicad-custom/10.0` only when the target is absent), the app list and `--dry-run`.
  - `build.sh`: install refuses with a clear message if `pgrep -f "$PREFIX/bin/"` finds a running process; after `ninja install`, the desktop step: for each `$PREFIX/share/applications/org.kicad.kicad-custom*.desktop`, rewrite `Exec=<app> …` → `Exec=$HOME/.local/bin/kicad-custom <app> …` (`kicad` for the main entry) and `Icon=<name>` → absolute `$PREFIX/share/icons/hicolor/scalable/apps/<name>.svg`; `update-desktop-database ~/.local/share/applications`; pin MIME defaults as tested; `ln -sfn` the launcher into `~/.local/bin`.
  - KiCAD-Plugins `install.sh`: also link `~/.local/share/kicad-custom/10.0/plugins` (same handling as the existing native `~/.local/share/kicad/10.0/plugins` link).
  - `kicad-custom/README.md`: what kicad-custom is, names and folders, build/install/launch, branches and worktrees, that kicad-rotgrid is the legacy install.

- [ ] **Step 4: Run both tests; expect PASS. Also run the plugin repo's tests** (`python3 -m unittest discover -s trace-straightener/tests`; `install.sh` tests use `--dry-run` only).

- [ ] **Step 5: Commit** in the worktree — `"kicad-custom 4/n: launcher, desktop entries, MIME pins"`; and on KiCAD-Plugins `main` — `"install.sh: link plugins for kicad-custom too"`. Don't push yet.

### Task 6: Full verification, review, merge

**Files:**
- Modify: `kicad-custom/AGENTS.md` (status + "places changed" list), `kicad-custom/docs/roadmap.md` (status column)

- [ ] **Step 1: Full build + all suites in the worktree** — `kicad-custom/scripts/build.sh --no-install --tests`, then the full `qa_pcbnew` and `qa_common` runs as in Task 1. Expected: same failures as `baseline-rotgrid.txt`, nothing new; `CustomBuildIdentity` passes.
- [ ] **Step 2: Folders written only under kicad-custom** — with a scratch `HOME` (unset `XDG_*`), run `<build>/kicad/kicad-cli version` and `kicad-cli pcb drc` on `qa/data/pcbnew/rotated_grid/rotated_pads.kicad_pcb` (`KICAD_RUN_FROM_BUILD_DIR=1`); `find $HOME -path '*kicad*' -prune -print` lists only `kicad-custom` dirs. `kicad-cli version` prints `10.0.8-…-custom`.
- [ ] **Step 3: Format stays upstream** — `kicad-cli pcb upgrade --force` a copy of that board with the custom build; its header still says `(generator "pcbnew")` and `(generator_version "10.0")`; the flatpak's `kicad-cli pcb drc` on that copy exits 0 with no parse warnings.
- [ ] **Step 4: Fresh review** of `git diff rotgrid/10.0..feature/kicad-custom` plus the KiCAD-Plugins commit (reviewer gets the spec, not my conclusions). Fix findings, rerun Step 1's `CustomBuildIdentity` + `PNS*` + `DRC*` cases.
- [ ] **Step 5: Merge + push** — update `kicad-custom/AGENTS.md` (list of every changed place) and the roadmap, commit; `git branch custom/10.0 feature/kicad-custom`; `git worktree add ../custom custom/10.0` (from the main checkout); push `feature/kicad-custom` and `custom/10.0` to the fork; push KiCAD-Plugins `main`.
- [ ] **Step 6: Install** from the integration checkout — `/home/gabe/Documents/Project/KiCAD-Mods/worktrees/custom/kicad-custom/scripts/build.sh` (its build dir reuses the cache; prefix `~/opt/kicad-custom`, desktop step, PATH link to that checkout's launcher). Confirm `kicad-custom --dry-run` and `~/opt/kicad-custom/bin/kicad-cli version`. Do **not** start the GUI; tell Gabriel it's ready to try.
