# PvZ GOTY widescreen for Steam + Proton

A runtime widescreen mod (1066x600, 16:9) for **Plants vs. Zombies GOTY, Steam build
1.2.0.1096** (app 3590) running under Proton on Linux. You keep launching the game from Steam
as usual. No game file is changed: the Steam exe and its PopCap DRM wrapper, `main.pak`, saves
and Steam Cloud data stay as they are.

- The lawn view is 1066 px wide, so you see more of the lawn on the right. Zombie spawn,
  combat range and lawn mowers are adjusted to match.
- Menus and dialogs keep their original 800x600 layout, centred with black bars.

## Credit

The widescreen patches themselves come from
[NeViNez/pvz-widescreen-patcher](https://github.com/NeViNez/pvz-widescreen-patcher). That
project's `patch_widescreen.py` is **not** included here; you download it yourself (see below).
This repository only adds a way to apply those patches in memory under Proton instead of
writing a patched exe.

## Requirements

- Steam on Linux with PvZ GOTY installed (any Steam library folder) and run once with Proton,
  so its prefix exists.
- `python3`, `curl`, `sha256sum` and the 32-bit MinGW compiler `i686-w64-mingw32-gcc`
  (Arch: `mingw-w64-gcc`, Debian/Ubuntu: `gcc-mingw-w64-i686`, Fedora: `mingw32-gcc`).

## Setup

1. Download the upstream patcher at the pinned commit into `upstream/` and check it:

   ```bash
   mkdir -p upstream
   curl -fLo upstream/patch_widescreen.py \
     https://raw.githubusercontent.com/NeViNez/pvz-widescreen-patcher/1dceb53962a31b3c8b8958cb7c6cafb9ce8049e3/patch_widescreen.py
   echo "e5a02d0c390727acde2eb4e1f559523070e33eb4546059f2b18409e409dedc8a  upstream/patch_widescreen.py" | sha256sum -c
   ```

   The build checks the same SHA-256 again and refuses to run any other version of the file.

2. Quit the game, then install:

   ```bash
   ./pvz-widescreen.sh install
   ```

   This finds the game through Steam's `libraryfolders.vdf`, builds the DLL, backs up your
   saves and `user.reg`, and installs the mod into the game's Proton prefix.

3. Launch the game from Steam.

## Commands

The game must be closed. The scripts refuse to change anything while the game or its
wineserver is running, because Wine rewrites `user.reg` on exit.

```bash
./pvz-widescreen.sh install     # build, back up, install (safe to repeat; same as: reinstall)
./pvz-widescreen.sh status      # DLL state, override, result of the last launch
./pvz-widescreen.sh uninstall   # remove the DLL, log and override: back to stock 800x600
./pvz-widescreen.sh backup      # back up user.reg, the game's ProgramData saves and Steam Cloud saves
./pvz-widescreen.sh build       # only build build/winmm.dll
```

- **Disable for one session** without uninstalling: put `PVZ_WIDESCREEN=0 %command%` in the
  game's Steam launch options. Remove it to turn the mod back on.
- **Reinstall** after a Proton update, a prefix reset, or when `status` shows the DLL missing.
- **Uninstall** removes only this mod's DLL (it refuses to delete a `winmm.dll` that is not
  this mod's), the log, and the one `winmm` override value it added. Every other value and key
  in `user.reg` is left byte for byte.
- Steam's "Verify integrity of game files" does not affect the mod, because nothing in the game
  folder is changed.

Backups go to `~/.local/state/pvz-widescreen-proton/backups/<timestamp>/` (or
`$XDG_STATE_HOME/...`), outside this repository, each with a `SHA256SUMS` file.

### Paths

By default the scripts look for Steam in `~/.local/share/Steam`, `~/.steam/steam` and the
Flatpak location, then search every library listed in `libraryfolders.vdf` for app 3590. These
environment variables override that:

| Variable | Default |
|---|---|
| `STEAM_DIR` | first Steam install found |
| `PVZ_GAME_DIR` | `<library>/steamapps/common/Plants Vs Zombies` |
| `PVZ_PREFIX` | `<library>/steamapps/compatdata/3590/pfx` |
| `STEAM_USERDATA` | `<steam>/userdata` (only read, for the cloud save backup) |
| `PVZ_BACKUPS` | `~/.local/state/pvz-widescreen-proton/backups` |
| `PVZ_UPSTREAM` | `upstream/patch_widescreen.py` |

## How it works

Steam starts `PlantsVsZombies.exe`, a PopCap DRM wrapper. The wrapper extracts the real game to
`C:\ProgramData\PopCap Games\PlantsVsZombies\popcapgame1.exe` inside the Proton prefix, runs it,
and deletes it again when the game exits. The DRM wrapper is never modified or bypassed.

1. **Build.** `tools/gen_patches.py` reads your installed `PlantsVsZombies.exe` (read only) and
   checks that the game image inside it is exactly Steam GOTY 1.2.0.1096. It copies the exe
   into a temporary folder, runs the pinned upstream patcher there, and diffs the patched game
   against the original. The result is `build/patches.h`: 57 patch sites (495 bytes), each with
   its original and new bytes, plus a hash of the game's code section. This table is generated
   on your machine and is not part of the repository. The DLL is then built from
   `src/widescreen.c`.
2. **Install.** `winmm.dll` (a proxy for Wine's winmm) goes next to `popcapgame1.exe`, and one
   per-exe Wine DLL override is added:
   `HKCU\Software\Wine\AppDefaults\popcapgame1.exe\DllOverrides\winmm = native,builtin`. It
   applies only to the game process, not to the wrapper or anything else in the prefix. The
   wrapper only deletes `popcapgame1.exe`, so the DLL and override persist.
3. **Run.** When the game loads, the DLL checks that it is in `popcapgame1.exe` at the expected
   base address with the expected code section, hashes the code, compares every patch site with
   the expected original bytes, and checks that the code cave past the end of the code section
   is still zero padding. Only if everything matches does it apply all patches, in one
   protection change, so a failure leaves the game unpatched rather than half patched.
   Otherwise the game runs stock. Every winmm call is forwarded to Wine's own winmm.

Each launch writes one line to
`<prefix>/drive_c/ProgramData/PopCap Games/PlantsVsZombies/pvz_widescreen.log`, for example
`pvz-widescreen: applied 57 patches, width 1066`.

## Files

| Path | Purpose |
|---|---|
| `pvz-widescreen.sh` | install / uninstall / status / backup / build, Steam library detection |
| `build.sh` | builds `build/winmm.dll` from a given `PlantsVsZombies.exe` |
| `src/widescreen.c` | the proxy DLL: image checks, patching, export forwarding |
| `src/winmm_exports.txt` | export names and ordinals of Wine's 32-bit winmm |
| `tools/gen_patches.py` | checks the inputs, runs the upstream patcher, writes `patches.h` |
| `tools/gen_exports.py` | generates the export forwarding stubs |
| `tools/user_reg.py` | adds or removes only the one `winmm` override value |

## Limitations

- Only the widescreen layout is applied. Upstream's `--hd`, `--fast-sun` and `--fast-recharge`
  options are not included.
- Only Steam GOTY 1.2.0.1096 is supported. The build refuses any other exe, and the DLL leaves
  any other build unpatched.
- Wine's winmm imports msacm32, which imports driver functions back from winmm. Those can be
  called before the proxy has finished loading the real winmm (first run in a fresh prefix,
  when the ACM driver cache is empty). The forwarding stubs resolve such calls from the
  already mapped real winmm instead of jumping through an empty pointer.
