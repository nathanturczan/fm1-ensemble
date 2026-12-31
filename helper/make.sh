#!/bin/sh
# FM-1 Helper.app for Apple silicon and Intel, and FM-1-Helper.dmg, in helper/build (macOS; python.org's Python 3.10).
#   helper/make.sh VERSION [CHORDS.json]
# SIGN="Developer ID Application: ..." signs it; NOTARY=PROFILE (xcrun notarytool's keychain profile) has Apple notarize it.
# CHORDS.json: Ensemble Jammer's chords_no_supersets.json, which names the chords of ensembles that send only an id
# (public in nathanturczan/arranger, data/).
set -e
cd "$(dirname "$0")"
VERSION=${1:?version}
CHORDS=${2:-../../Ensemble-Jammer/src/data/chords_no_supersets.json}
PY=/Library/Frameworks/Python.framework/Versions/3.10/bin/python3
B=$PWD/build; mkdir -p "$B/data" "$B/fat"
[ -x "$B/venv/bin/pyinstaller" ] || { $PY -m venv "$B/venv"; "$B/venv/bin/pip" -q install -r requirements.txt; }
# python-rtmidi comes for one kind of processor at a time: both, joined
for p in macosx_11_0_arm64 macosx_10_9_x86_64; do
    "$B/venv/bin/pip" -q download "$(grep rtmidi requirements.txt)" --no-deps --only-binary :all: --platform $p --python-version 310 -d "$B/fat"
    mkdir -p "$B/fat/$p"; unzip -qo "$B"/fat/python_rtmidi-*"$p".whl -d "$B/fat/$p"
done
SO=$(cd "$B/fat/macosx_11_0_arm64" && ls rtmidi/_rtmidi*.so)
lipo -create "$B/fat/macosx_11_0_arm64/$SO" "$B/fat/macosx_10_9_x86_64/$SO" -output "$B"/venv/lib/python3.10/site-packages/"$SO"
cp "$CHORDS" "$B/data/chords_no_supersets.json"
cp "$(dirname "$CHORDS")/pressing_scale_dict.json" "$B/data/"
# the licences of what is inside
{ cat ../LICENSE; for d in "$B"/venv/lib/python3.10/site-packages/*.dist-info; do case "$d" in */pip-*|*/setuptools-*) continue;; esac
    find "$d" -type f \( -iname 'LICEN*' -o -iname 'COPYING*' \) | while read -r f; do printf '\n\n==== %s\n\n' "$(basename "$d" .dist-info)"; cat "$f"; done; done
  printf '\n\n==== Python\n\n'; cat "$(dirname $PY)/../lib/python3.10/LICENSE.txt"; } > "$B/data/LICENCES.txt"
cat > "$B/spec.py" <<S
a = Analysis(["$PWD/fm1_helper.py"], pathex=["$PWD/../tools"], datas=[("$B/data", "data")],
             hiddenimports=["mido.backends.rtmidi", "room_bridge", "snstate", "twelvekey"], excludes=["tkinter", "PIL", "numpy"])
exe = EXE(PYZ(a.pure), a.scripts, exclude_binaries=True, name="FM-1 Helper", console=False, target_arch="universal2",
          codesign_identity="${SIGN:-}" or None, entitlements_file="$PWD/entitlements.plist", upx=False)
app = BUNDLE(COLLECT(exe, a.binaries, a.datas, upx=False, name="FM-1 Helper"), name="FM-1 Helper.app", bundle_identifier="com.scalenavigator.fm1-helper",
             version="$VERSION", info_plist={"LSUIElement": True, "LSMinimumSystemVersion": "11.0",
             "NSBluetoothAlwaysUsageDescription": "To keep your FM-1 following the ensemble when it is off the cable.",
             "NSLocalNetworkUsageDescription": "To send the ensemble's harmony to an FM-1 on your Wi-Fi."})
S
mv "$B/spec.py" "$B/helper.spec"
"$B/venv/bin/pyinstaller" -y --log-level ERROR --distpath "$B/dist" --workpath "$B/work" "$B/helper.spec"
APP="$B/dist/FM-1 Helper.app"
[ -z "$SIGN" ] || codesign --verify --deep --strict "$APP"
rm -rf "$B/dmg"; mkdir "$B/dmg"; cp -R "$APP" "$B/dmg/"; ln -s /Applications "$B/dmg/Applications"
hdiutil create -quiet -ov -volname "FM-1 Helper" -srcfolder "$B/dmg" -format UDZO "$B/FM-1-Helper.dmg"
if [ -n "$SIGN" ]; then codesign --force --timestamp --sign "$SIGN" "$B/FM-1-Helper.dmg"; fi
if [ -n "$NOTARY" ]; then
    ditto -c -k "$B/FM-1-Helper.dmg" "$B/notary.zip"       # (in a zip: notarytool 1.1.2 hung on looking at the disk image itself)
    xcrun notarytool submit "$B/notary.zip" --keychain-profile "$NOTARY" --no-progress --wait
    rm -f "$B/notary.zip"
    xcrun stapler staple "$B/FM-1-Helper.dmg"
fi
ls -l "$B/FM-1-Helper.dmg"
