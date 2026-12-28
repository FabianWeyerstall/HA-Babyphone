#!/bin/sh
# Baut "Babyphone-Erneuerer.app" in den Ordner build. Braucht nur Xcode.
set -e
cd "$(dirname "$0")"
[ -n "$DEVELOPER_DIR" ] || case "$(xcode-select -p 2>/dev/null)" in *.app/*) ;; *) export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer ;; esac
APP="${ZIEL:-build}/Babyphone-Erneuerer.app"
TMP=$(mktemp -d)
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
for A in arm64 x86_64; do
  xcrun swiftc -O -swift-version 5 -parse-as-library -target $A-apple-macos15.0 $EXTRA Quellen/*.swift -o "$TMP/$A" &
done
wait
xcrun lipo -create "$TMP/arm64" "$TMP/x86_64" -output "$APP/Contents/MacOS/Babyphone-Erneuerer"
cp Info.plist "$APP/Contents/Info.plist"
mkdir "$TMP/AppIcon.iconset"
for G in 128 256 512; do
  sips -z $G $G icon.png --out "$TMP/AppIcon.iconset/icon_${G}x$G.png" >/dev/null
done
iconutil -c icns "$TMP/AppIcon.iconset" -o "$APP/Contents/Resources/AppIcon.icns"
codesign --force --sign - "$APP"
codesign --verify --strict "$APP"
echo "Fertig: $APP"
