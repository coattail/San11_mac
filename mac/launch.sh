#!/bin/bash
set -eu

ROOT="$(cd "$(dirname "$0")" && pwd)"
SUPPORT="${1:?missing application support directory}"
mkdir -p "$SUPPORT" "$SUPPORT/Logs"
exec 9>>"$SUPPORT/game.lock"
/usr/bin/lockf -s -t 0 9 || {
 status=$?
 if [ "$status" -eq 75 ]; then exit 0; fi
 exit "$status"
}
exec >>"$SUPPORT/Logs/game.log" 2>&1
printf '\n--- %s ---\n' "$(date)"
printf 'preparing\n' > "$SUPPORT/run.state"

major="$(/usr/bin/sw_vers -productVersion | cut -d. -f1)"
if [ "$(/usr/bin/uname -m)" != arm64 ] || [ "$major" -lt 27 ]; then exit 10; fi
if [ ! -d "$SUPPORT/Imported/Game" ]; then exit 11; fi

RUNTIME="$SUPPORT/Runtime"
if [ ! -d "$RUNTIME/wine" ]; then
 archive="$ROOT/mach9-wine.tar.xz"
 printf '%s  %s\n' b161147e6e01605fc6245657f7b8875d249e3a03c0676191186a72c6a51a5fe9 "$archive" |
  /usr/bin/shasum -a 256 -c -
 stage="$(/usr/bin/mktemp -d "$SUPPORT/Runtime.installing.XXXXXX")"
 /usr/bin/bsdtar -xf "$archive" -C "$stage"
 /usr/bin/codesign --verify --strict "$stage/wine/lib/wine/aarch64-unix/wine.app"
 /bin/mv "$stage" "$RUNTIME"
fi

PREFIX="$SUPPORT/PrefixMetal"
WINE="$RUNTIME/wine/bin/wine"
export WINEPREFIX="$PREFIX" WINESERVER="$RUNTIME/wine/bin/wineserver"
export LANG=zh_TW.UTF-8 LC_ALL=zh_TW.UTF-8
export WINEDEBUG="${SAN11_DEBUG:--all,err+all}"
export WINEDLLOVERRIDES='s11d=n;d3d9=b;mtld3d=b;mscoree,mshtml=;winemenubuilder.exe='
export MTLD3D_CONFIG='color.hdr.enable=false;present.maxFps=60;present.maxFrameLatency=2'

stop_wine() {
 if [ ! -d "$WINEPREFIX" ]; then return; fi
 "$WINESERVER" -k >/dev/null 2>&1 || true
 "$WINESERVER" -w
}
trap 'stop_wine; exit 0' TERM INT HUP

saves="$SUPPORT/Saves"
save_root="$saves/Koei/San11 Tc"
mkdir -p "$save_root/SaveData"
if [ ! -e "$save_root/Expansion" ] && [ ! -L "$save_root/Expansion" ]; then
 /bin/ln -s "$SUPPORT/Imported/Expansion" "$save_root/Expansion"
fi
if [ ! -d "$PREFIX" ]; then
 export WINEPREFIX="$(/usr/bin/mktemp -d "$SUPPORT/PrefixMetal.installing.XXXXXX")"
 "$WINE" wineboot -u
 stop_wine
 /bin/ln -s "$SUPPORT/Imported/Game" "$WINEPREFIX/drive_c/San11PK"
 docs="$WINEPREFIX/drive_c/users/$USER/Documents"
 if [ -L "$docs" ]; then /bin/unlink "$docs"; fi
 if [ -e "$docs" ]; then
  printf 'Unexpected Wine Documents directory: %s\n' "$docs"
  exit 12
 fi
 /bin/ln -s "$saves" "$docs"
 font="$WINEPREFIX/drive_c/windows/Fonts/Arial Unicode.ttf"
 if [ ! -e "$font" ]; then /bin/ln -s '/System/Library/Fonts/Supplemental/Arial Unicode.ttf' "$font"; fi
 "$WINE" regedit /S "$ROOT/settings.reg"
 stop_wine
 /bin/mv "$WINEPREFIX" "$PREFIX"
fi
export WINEPREFIX="$PREFIX"

cd "$WINEPREFIX/drive_c/San11PK"
if ! /usr/bin/cmp -s "$ROOT/s11d.dll" s11d.dll; then
 /bin/cp -p "$ROOT/s11d.dll" s11d.dll.installing
 /bin/mv -f s11d.dll.installing s11d.dll
fi
/usr/bin/shasum -a 256 -c "$SUPPORT/Imported/runtime.sha256"

printf 'ready\n' > "$SUPPORT/run.state"
"$WINE" 'C:\San11PK\san11pk.exe' 9>&- &
pid=$!
set +e
wait "$pid"
status=$?
stop_wine
printf 'Game exit status: %d\n' "$status"
exit "$status"
