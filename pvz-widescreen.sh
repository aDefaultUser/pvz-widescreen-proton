#!/usr/bin/env bash
# PvZ GOTY widescreen (runtime, Proton): install / uninstall / status / backup / build.
# See README.md. Run with the game closed.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
APPID=3590
MARKER='pvz-widescreen: '

die() { echo "error: $*" >&2; exit 1; }

find_steam_root() {
    local root
    for root in "${STEAM_DIR:-}" "$HOME/.local/share/Steam" "$HOME/.steam/steam" \
                "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"; do
        if [ -n "$root" ] && [ -f "$root/steamapps/libraryfolders.vdf" ]; then
            echo "$root"
            return
        fi
    done
}

# Print the Steam library folder that has app $APPID installed (any library, not just the default).
find_library() {
    local lib
    { echo "$STEAM_ROOT"
      sed -n 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"[[:space:]]*$/\1/p' \
          "$STEAM_ROOT/steamapps/libraryfolders.vdf" | sed 's/\\\\/\\/g'
    } | while IFS= read -r lib; do
        if [ -f "$lib/steamapps/appmanifest_$APPID.acf" ]; then
            echo "$lib"
            break
        fi
    done
}

# PVZ_GAME_DIR, PVZ_PREFIX, STEAM_DIR, STEAM_USERDATA and PVZ_BACKUPS override detection.
resolve_paths() {
    STEAM_ROOT="$(find_steam_root)"
    [ -n "${STEAM_DIR:-}" ] && [ "$STEAM_ROOT" != "$STEAM_DIR" ] && die "no Steam install at STEAM_DIR=$STEAM_DIR"
    local lib=""
    if [ -z "${PVZ_GAME_DIR:-}" ] || [ -z "${PVZ_PREFIX:-}" ]; then
        [ -n "$STEAM_ROOT" ] || die "Steam not found; set STEAM_DIR, or PVZ_GAME_DIR and PVZ_PREFIX"
        lib="$(find_library)"
        [ -n "$lib" ] || die "Plants vs. Zombies (app $APPID) is not installed in any Steam library"
    fi
    local installdir="Plants Vs Zombies"
    if [ -n "$lib" ]; then
        installdir="$(sed -n 's/^[[:space:]]*"installdir"[[:space:]]*"\(.*\)"[[:space:]]*$/\1/p' \
            "$lib/steamapps/appmanifest_$APPID.acf")"
    fi
    GAME_DIR="${PVZ_GAME_DIR:-$lib/steamapps/common/$installdir}"
    PREFIX="${PVZ_PREFIX:-$lib/steamapps/compatdata/$APPID/pfx}"
    GAME_DATA="$PREFIX/drive_c/ProgramData/PopCap Games/PlantsVsZombies"
    DLL="$GAME_DATA/winmm.dll"
    LOG="$GAME_DATA/pvz_widescreen.log"
    INI="$GAME_DATA/pvz_widescreen.ini"
    USER_REG="$PREFIX/user.reg"
    STEAM_USERDATA="${STEAM_USERDATA:-${STEAM_ROOT:+$STEAM_ROOT/userdata}}"
    BACKUPS="${PVZ_BACKUPS:-${XDG_STATE_HOME:-$HOME/.local/state}/pvz-widescreen-proton/backups}"
}

is_our_dll() { grep -qF "$MARKER" "$1"; }

# user.reg is rewritten by wineserver, so the prefix must be idle while we edit it.
require_prefix_idle() {
    pgrep -x 'popcapgame1\.exe|PlantsVsZombies(\.exe)?' >/dev/null && die "Plants vs. Zombies is running; quit it first"
    local pid
    for pid in $(pgrep -x wineserver || true); do
        if tr '\0' '\n' < "/proc/$pid/environ" 2>/dev/null | grep -qx "WINEPREFIX=$PREFIX/\?"; then
            die "this game's wineserver (pid $pid) is still running; wait a few seconds and retry"
        fi
    done
    return 0
}

require_prefix() {
    [ -f "$USER_REG" ] || die "Proton prefix not found: $PREFIX (launch the game from Steam once first)"
}

build() { "$ROOT/build.sh" "$GAME_DIR/PlantsVsZombies.exe"; }

backup() {
    require_prefix
    local dest="$BACKUPS/$(date +%Y%m%d-%H%M%S)"
    [ -e "$dest" ] && dest="$dest-$$"
    mkdir -p "$BACKUPS"
    mkdir "$dest"
    cp -a "$USER_REG" "$dest/user.reg"
    if [ -d "$PREFIX/drive_c/ProgramData/Steam/PlantsVsZombies" ]; then
        tar -C "$PREFIX/drive_c/ProgramData/Steam" --exclude='PlantsVsZombies/cached' \
            -cf "$dest/programdata-steam-pvz.tar" PlantsVsZombies
    fi
    local cloud
    for cloud in ${STEAM_USERDATA:+"$STEAM_USERDATA"/*/"$APPID"}; do
        [ -d "$cloud" ] && tar -C "$(dirname "$cloud")" -cf "$dest/steam-cloud-$(basename "$(dirname "$cloud")").tar" "$APPID"
    done
    # The mod as installed before this run, so an update can be rolled back.
    [ -f "$DLL" ] && cp -a "$DLL" "$dest/winmm.dll"
    [ -f "$INI" ] && cp -a "$INI" "$dest/pvz_widescreen.ini"
    (cd "$dest" && sha256sum -- * > SHA256SUMS)
    echo "backup: $dest"
}

install() {
    require_prefix_idle
    require_prefix
    if [ -e "$DLL" ] && ! is_our_dll "$DLL"; then
        die "$DLL exists and is not this mod's DLL; leaving it alone"
    fi
    build
    backup
    mkdir -p "$GAME_DATA"
    cp "$ROOT/build/winmm.dll" "$DLL.tmp.$$"
    mv -f "$DLL.tmp.$$" "$DLL"
    if ! python3 -I "$ROOT/tools/user_reg.py" "$USER_REG" set; then
        rm -f "$DLL"
        die "could not set the DLL override; the DLL was removed again"
    fi
    echo "installed. Launch Plants vs. Zombies from Steam as usual."
}

uninstall() {
    require_prefix_idle
    require_prefix
    if [ -f "$DLL" ]; then
        is_our_dll "$DLL" || die "$DLL is not this mod's DLL; leaving it alone"
        rm -f "$DLL"
    fi
    rm -f "$LOG" "$INI"
    python3 -I "$ROOT/tools/user_reg.py" "$USER_REG" unset
    echo "uninstalled. The game is back to stock 800x600."
}

status() {
    require_prefix
    echo "prefix:   $PREFIX"
    if [ ! -f "$DLL" ]; then
        echo "dll:      not installed"
    elif cmp -s "$DLL" "$ROOT/build/winmm.dll"; then
        echo "dll:      installed, matches build ($DLL)"
    elif is_our_dll "$DLL"; then
        echo "dll:      installed, differs from build/winmm.dll ($DLL)"
    else
        echo "dll:      foreign winmm.dll present, not this mod ($DLL)"
    fi
    echo "override: $(python3 -I "$ROOT/tools/user_reg.py" "$USER_REG" show)"
    if [ -f "$INI" ]; then
        local settings
        settings="$(tr -d '\r' < "$INI" | grep -Ev '^[[:space:]]*($|[[;])' | paste -sd ' ' || true)"
        echo "settings: ${settings:-defaults (pvz_widescreen.ini has no values)}"
    else
        echo "settings: defaults (no pvz_widescreen.ini yet)"
    fi
    if [ -f "$LOG" ]; then echo "last run: $(tr -d '\r' < "$LOG")"; else echo "last run: no log"; fi
}

case "${1:-}" in
    install|reinstall) resolve_paths; install ;;
    uninstall) resolve_paths; uninstall ;;
    status) resolve_paths; status ;;
    backup) resolve_paths; backup ;;
    build) resolve_paths; build ;;
    *) echo "usage: $0 install|uninstall|status|backup|build" >&2; exit 2 ;;
esac
