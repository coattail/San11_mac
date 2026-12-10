#!/bin/bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUTPUT="$(cd "${1:?provide an existing output directory}" && pwd)"
PYTHON="${PYTHON:-python3}"
MINGW_COMPILER="${MINGW_COMPILER:-i686-w64-mingw32-clang++}"
VERSION=1.2.3
ARCHIVE_SHA=b161147e6e01605fc6245657f7b8875d249e3a03c0676191186a72c6a51a5fe9
ARCHIVE_URL=https://github.com/athei/mach9/releases/download/v0.7.0/wine-v0.7.0-macos-arm64.tar.xz

build="$(mktemp -d "$OUTPUT/build.XXXXXX")"
volume="$build/volume"
app="$volume/三國志11 Mac.app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
resources="$app/Contents/Resources"

if [ -n "${MACH9_ARCHIVE:-}" ]; then
 /bin/cp "$MACH9_ARCHIVE" "$resources/mach9-wine.tar.xz"
else
 /usr/bin/curl -fLsS --retry 2 "$ARCHIVE_URL" -o "$resources/mach9-wine.tar.xz"
fi
printf '%s  %s\n' "$ARCHIVE_SHA" "$resources/mach9-wine.tar.xz" | /usr/bin/shasum -a 256 -c -

/usr/bin/xcrun swiftc -target arm64-apple-macos11 -O "$ROOT/mac/Launcher.swift" -o "$app/Contents/MacOS/San11Mac"
"$MINGW_COMPILER" -DSAN11_METAL -std=c++17 -O2 -static -shared -Wall -Wextra \
 -Wno-microsoft-exception-spec -Wno-dll-attribute-on-redeclaration \
 "$ROOT/mac/d3d9-proxy.cpp" "$ROOT/mac/window-scale.cpp" \
 -Wl,--kill-at -ldxguid -luuid -luser32 -o "$resources/s11d.dll"
cp "$ROOT/mac/launch.sh" "$resources/launch.sh"
bash -n "$resources/launch.sh"

"$PYTHON" -m PyInstaller --noconfirm --onedir --target-arch arm64 --name san11-import \
 --distpath "$build/py-dist" --workpath "$build/py-build" --specpath "$build" \
 "$ROOT/importer/import_game.py"
mv "$build/py-dist/san11-import" "$resources/Importer"

"$PYTHON" - "$ROOT" "$app" "$VERSION" <<'PY'
from importlib.metadata import distribution
import os
from pathlib import Path
import plistlib
import shutil
import sys

root, app = map(Path, sys.argv[1:3])
version = sys.argv[3]
contents = app / "Contents"
resources = contents / "Resources"
(contents / "Info.plist").write_bytes(plistlib.dumps({
    "CFBundleDisplayName": "三國志11 Mac",
    "CFBundleName": "三國志11 Mac",
    "CFBundleIdentifier": "io.github.coattail.san11mac",
    "CFBundleExecutable": "San11Mac",
    "CFBundlePackageType": "APPL",
    "CFBundleShortVersionString": version,
    "CFBundleVersion": "6",
    "LSMinimumSystemVersion": "27.0",
    "LSApplicationCategoryType": "public.app-category.games",
    "NSHighResolutionCapable": True,
}))
settings = (root / "mac/settings.reg").read_text(encoding="utf-8")
(resources / "settings.reg").write_bytes(settings.replace("\n", "\r\n").encode("utf-16"))
licenses = resources / "Licenses"
licenses.mkdir()
pyinstaller = distribution("pyinstaller")
for file in pyinstaller.files:
    if file.name == "COPYING.txt":
        shutil.copy2(pyinstaller.locate_file(file), licenses / "PyInstaller.txt")
        break
paths = [Path(os.getenv("PYTHON_LICENSE", "/nonexistent")),
         Path(sys.base_prefix) / "LICENSE", Path(sys.base_prefix) / "LICENSE.txt",
         Path(sys.base_prefix).parents[2] / "LICENSE"]
for path in paths:
    if path.is_file():
        shutil.copy2(path, licenses / "Python.txt")
        break
else:
    raise SystemExit("Set PYTHON_LICENSE to the Python installation's license file.")
PY

sed "s|](docs/ps2-missions.md)|](https://github.com/coattail/San11_mac/blob/v$VERSION/docs/ps2-missions.md)|" \
 "$ROOT/README.md" > "$volume/安裝說明.md"
ln -s /Applications "$volume/Applications"
/usr/bin/codesign --force --sign - "$app"
/usr/bin/codesign --verify --deep --strict "$app"
"$resources/Importer/san11-import" --help >/dev/null
artifact="$OUTPUT/San11-Mac-$VERSION-arm64.dmg"
/usr/bin/hdiutil create -fs HFS+ -format UDZO -volname "三國志11 Mac" -srcfolder "$volume" "$artifact"
(cd "$OUTPUT"; /usr/bin/shasum -a 256 "${artifact##*/}" > "${artifact##*/}.sha256")
printf '%s\n' "$app" "$artifact"
