# PvZ GOTY widescreen for Steam + Proton

A runtime widescreen mod (1066x600, 16:9) for **Plants vs. Zombies GOTY, Steam build
1.2.0.1096** (app 3590) running under Proton on Linux. You keep launching the game from Steam
as usual. No game file is changed: the Steam exe and its PopCap DRM wrapper, `main.pak`, saves
and Steam Cloud data stay as they are.

- The lawn view is 1066 px wide, so you see more of the lawn on the right. Zombie spawn,
  combat range and lawn mowers are adjusted to match.
- **Window Size** in the game's own Options dialog: 1066x600, 1280x720, 1600x900, 1920x1080,
  2560x1440 or 3840x2160. Left click picks the next size, right click the previous one. The
  window resizes at once and the choice is kept in `pvz_widescreen.ini`.
- **Full Screen** (the existing Options checkbox) becomes a borderless window covering the
  primary monitor at its current resolution, for example 3840x2160 on a 4K screen. There is
  no display mode change. The window is not always on top, so Alt+Tab switches to other
  windows normally, and losing focus does not minimise the game.
- **Full-width menus**: the 800x600 menus and the screens between levels are stretched to the
  full width instead of sitting between black bars. `Menus=centered` brings the bars back.
- On a monitor that is not 16:9 (for example 16:10), menus and lawn share one centred 16:9
  picture with black bars above and below, or at the sides.

Larger sizes are a scaled-up picture, not native high resolution. See
[Scaling](#scaling-not-native-4k).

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

## Scaling, not native 4K

The game still renders every frame into its 1066x600 back buffer. The mod changes only how
that buffer reaches the window: the final DirectDraw `Blt` stretches it over the client area
(Wine's DirectDraw filters it bilinearly), and the game's own mouse remapping gets the same
rectangle, so clicks land where you aim at every size, in the Options dialog too. No art is
redrawn at a higher resolution: a 3840x2160 window is a smooth 3.6x upscale of a 600-line
image, not native 4K detail. Full-width menus stretch the 4:3 menu art horizontally by a
third. The lawn keeps its aspect ratio; the 16:9 presets are filled exactly (1066x600 is
0.06% off 16:9).

## Settings

`pvz_widescreen.ini` sits next to the DLL in
`<prefix>/drive_c/ProgramData/PopCap Games/PlantsVsZombies/` and is written with the defaults
on the first launch:

```ini
[Display]
WindowSize=1066x600
Menus=full
```

- `WindowSize` is one of the six presets. Options > Window Size changes it while the game runs.
  A value that is not a valid `WIDTHxHEIGHT` is replaced with the default `1066x600`.
- `Menus=full` stretches menus to the full width; `Menus=centered` keeps the original 800x600
  layout between black bars. Edit the file with the game closed.
- Keep comments on their own lines; Windows INI files have no end-of-line comments.

A window size that does not fit the desktop work area (with its frame) is shrunk to the
largest size of the same shape that fits; the log shows the result, for example
`window 3840x2160 (fitted to work area: 3826x2152)`. Full Screen ignores `WindowSize` and
always covers the primary monitor.

## Commands

The game must be closed. The scripts refuse to change anything while the game or its
wineserver is running, because Wine rewrites `user.reg` on exit.

```bash
./pvz-widescreen.sh install     # build, back up, install (safe to repeat; same as: reinstall)
./pvz-widescreen.sh status      # DLL state, override, settings, result of the last launch
./pvz-widescreen.sh uninstall   # remove the DLL, log, settings and override: back to stock 800x600
./pvz-widescreen.sh backup      # back up user.reg, saves, Steam Cloud saves and the installed mod
./pvz-widescreen.sh build       # only build build/winmm.dll
```

- **Disable for one session** without uninstalling: put `PVZ_WIDESCREEN=0 %command%` in the
  game's Steam launch options. Remove it to turn the mod back on.
- **Reinstall** after a Proton update, a prefix reset, or when `status` shows the DLL missing.
- **Uninstall** removes only this mod's DLL (it refuses to delete a `winmm.dll` that is not
  this mod's), the log, `pvz_widescreen.ini`, and the one `winmm` override value it added. Every other value and key
  in `user.reg` is left byte for byte.
- Steam's "Verify integrity of game files" does not affect the mod, because nothing in the game
  folder is changed.

Backups go to `~/.local/state/pvz-widescreen-proton/backups/<timestamp>/` (or
`$XDG_STATE_HOME/...`), outside this repository, each with a `SHA256SUMS` file. Every `install`
makes one first. Besides `user.reg` and the saves, a backup holds the previously installed
`winmm.dll` and `pvz_widescreen.ini` when present; to roll back to that mod version, copy its
`winmm.dll` over the installed one with the game closed.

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
   `src/widescreen.c` and `src/display.c`.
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
4. **Display stage.** `src/display.c` (original to this repository) then checks 15 more code
   sites and 3 entries of the Options dialog's vtable against their expected bytes, and only
   if all match applies them together, after making both the code and the vtable writable:
   - `MakeWindow` takes the windowed client size from the preset. For Full Screen it makes a
     popup the size of the primary monitor, without `WS_EX_TOPMOST`, and keeps DirectDraw in
     windowed mode.
   - A wrapper around `DDInterface::Redraw` sets the presentation rectangle every frame from
     the real client size, and sets `WidgetManager`'s mouse source rectangle to match. In
     menus it also narrows the `Blt` source to the middle 800 columns (full-width menus).
     When the window is not 16:9, it clears the bars around the picture to black for a few
     frames after every change of layout, size, position or focus.
   - The cursor-inside-window test uses the real client size.
   - The Options dialog gets the Window Size row: its Draw, Resize and MouseDown are wrapped,
     the two checkbox rows move up a few pixels and the buttons below move down. The Full
     Screen checkbox's lower 14 px overlap the row, so they are taken out of its mouse area
     (it is drawn as before) and clicks anywhere on the row's text reach the row.

   If any of it does not match, the widescreen layout still applies and the log says
   `display not applied: ...`.

Each launch writes one line to
`<prefix>/drive_c/ProgramData/PopCap Games/PlantsVsZombies/pvz_widescreen.log`, for example
`pvz-widescreen: applied 57 patches, width 1066; window 1920x1080, menus full width`.

## Files

| Path | Purpose |
|---|---|
| `pvz-widescreen.sh` | install / uninstall / status / backup / build, Steam library detection |
| `build.sh` | builds `build/winmm.dll` from a given `PlantsVsZombies.exe` |
| `src/widescreen.c` | the proxy DLL: image checks, layout patching, export forwarding |
| `src/display.c`, `src/display.h` | window sizes, scaled presentation, full-width menus, Options row |
| `src/winmm_exports.txt` | export names and ordinals of Wine's 32-bit winmm |
| `tools/gen_patches.py` | checks the inputs, runs the upstream patcher, writes `patches.h` |
| `tools/gen_exports.py` | generates the export forwarding stubs |
| `tools/user_reg.py` | adds or removes only the one `winmm` override value |

## Limitations

- Only the widescreen layout is applied. Upstream's `--hd`, `--fast-sun` and `--fast-recharge`
  options are not included.
- Sizes above 1066x600 are an upscale of the 1066x600 frame; there is no high-resolution art.
- Full Screen always uses the primary monitor, at its current mode.
- A dialog that opens while the lawn is up and stays after the lawn closes (the one-time
  "Steam Cloud Saving Active" prompt after the first level) is positioned for the lawn, so it
  appears shifted to the right on the next screen. It still works and clicks line up.
- The camera pan at the start of a level shows the right edge of the lawn picture smeared,
  because the 1066 px view looks past the end of the 1400 px background art. This comes from
  the widescreen layout, not from the display stage.
- Only Steam GOTY 1.2.0.1096 is supported. The build refuses any other exe, and the DLL leaves
  any other build unpatched.
- Wine's winmm imports msacm32, which imports driver functions back from winmm. Those can be
  called before the proxy has finished loading the real winmm (first run in a fresh prefix,
  when the ACM driver cache is empty). The forwarding stubs resolve such calls from the
  already mapped real winmm instead of jumping through an empty pointer.
