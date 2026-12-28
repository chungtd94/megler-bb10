#!/usr/bin/env bash
# An Android app as an app of its own on the rooted BlackBerry: its icon and name on the home screen, its own sandbox for
# its private files, the player (build/player-qnx/megler-player) as its program.
#
#   tools/bb10-install-apk.sh <apk> [--uninstall]
#
#   1. aapt (the Android SDK's build-tools) reads the APK's package, label and launcher icon;
#   2. a BAR is made of the player, stripped, and a bar-descriptor.xml whose arguments are the APK's place in the shared
#      folder (/accounts/1000/shared/misc/megler/apks/<package>.apk), the Android root, the shared storage every Megler
#      app shares, and --data-home (the app's private files in its sandbox): blackberry-nativepackager -devMode,
#      unsigned, id megler.<package>;
#   3. the APK goes to the shared folder, the BAR to /var/rootdata, and the Application Installer PPS installs it, as
#      root (docs/ROOT-LEAP.md, probe/README.md: "Install on a rooted device").
#
# --uninstall takes the app away (its id from the APK), the APK in the shared folder with it.
#
#   MEGLER_ANDROID_SDK   an Android SDK with build-tools 29.0.3 (C:/Users/User/Documents)
#   BBNDK_ROOT           the BB10 NDK (C:/Users/User/bbndk-10.3.1)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
APK="${1:?an APK}"
MODE="${2:-}"
SDK="${MEGLER_ANDROID_SDK:-C:/Users/User/Documents}"
NDK="${BBNDK_ROOT:-C:/Users/User/bbndk-10.3.1}"
export QNX_HOST="$NDK/host_10_3_1_12/win32/x86"
export QNX_TARGET="$NDK/target_10_3_1_995/qnx6"
export QNX_CONFIGURATION="$NDK/bbndk-config"
AAPT="$SDK/build-tools/29.0.3/aapt.exe"
SHARED=/accounts/1000/shared/misc/megler
SSH="$ROOT/tools/bb10-ssh.sh"

badging="$("$AAPT" dump badging "$APK" 2>/dev/null | tr -d '\r')"
pkg="$(printf '%s\n' "$badging" | sed -n "s/^package: name='\([^']*\)'.*/\1/p" | head -1)"
label="$(printf '%s\n' "$badging" | sed -n "s/^application-label:'\(.*\)'$/\1/p" | head -1)"
version="$(printf '%s\n' "$badging" | sed -n "s/.* versionName='\([^']*\)'.*/\1/p" | head -1)"
[ -n "$pkg" ] || { echo "aapt could not read $APK" >&2; exit 1; }
[ -n "$label" ] || label="$pkg"
# BB10's ids and versions: letters, digits and dots; a version of up to four numbers.
id="megler.$(printf '%s' "$pkg" | tr -c 'A-Za-z0-9.\n' '_')"
barver="$(printf '%s' "${version:-1}" | tr -c '0-9.\n' '.' | sed 's/\.\.*/./g; s/^\.//; s/\.$//' | cut -d. -f1-3)"
[ -n "$barver" ] || barver=1.0.0

if [ "$MODE" = --uninstall ]; then
  # The installer takes the package's own id (testDev_... / testRel_...), which its registry lists after "<id>.<...>::".
  "$SSH" "for P in \$(cat /pps/system/installer/registeredapps/applications | grep '^$id\.' | sed 's/^[^:]*:://; s/,.*//'); do JF=/pps/system/installer/upd/current/job.un.\$P; echo 'action::uninstall' > \$JF; echo \"package_id::\$P\" >> \$JF; echo 'extras::' >> \$JF; chmod 666 \$JF; sleep 6; echo \$P; grep result \$JF; done; rm -f $SHARED/apks/$pkg.apk"
  exit 0
fi

STAGE="$ROOT/build/bars/$pkg"
rm -rf "$STAGE"
mkdir -p "$STAGE"
[ -f "$ROOT/build/player-qnx/megler-player" ] || { echo "no build/player-qnx/megler-player: run tools/build-player-qnx.sh" >&2; exit 1; }
"$QNX_HOST/usr/bin/ntoarm-strip.exe" -o "$STAGE/megler-player" "$ROOT/build/player-qnx/megler-player"

# The launcher icon: the largest PNG the APK names for it (an adaptive icon's XML has none: the default icon then).
python - "$APK" "$STAGE/icon.png" <<'PY' || cp "$ROOT/app/bb10-library/icon.png" "$STAGE/icon.png" 2>/dev/null || true
import re, subprocess, sys, zipfile
apk, out = sys.argv[1], sys.argv[2]
z = zipfile.ZipFile(apk)
names = [n for n in z.namelist() if re.search(r'(mipmap|drawable)[^/]*/ic_launcher[^/]*\.png$', n)]
def rank(n):
    for i, d in enumerate(['xxxhdpi', 'xxhdpi', 'xhdpi', 'hdpi', 'mdpi']):
        if d in n: return i
    return 9
names.sort(key=lambda n: (rank(n), 'round' in n, 'foreground' in n))
if not names:
    names = sorted((n for n in z.namelist() if n.startswith('res/') and n.endswith('.png') and 'launcher' in n), key=rank)
if not names: sys.exit(1)
open(out, 'wb').write(z.read(names[0]))
PY

esc() { printf '%s' "$1" | sed 's/&/\&amp;/g; s/</\&lt;/g; s/>/\&gt;/g'; }
cat > "$STAGE/bar-descriptor.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<qnx xmlns="http://www.qnx.com/schemas/application/1.0">
  <id>$id</id>
  <name>$(esc "$label")</name>
  <versionNumber>$barver</versionNumber>
  <description>$(esc "$label"), an Android app run by Megler</description>
  <author>Megler</author>
  <initialWindow>
    <systemChrome>none</systemChrome>
    <transparent>false</transparent>
  </initialWindow>
  <asset path="megler-player" entry="true" type="Qnx/Elf">megler-player</asset>
  <asset path="icon.png">icon.png</asset>
  <icon><image>icon.png</image></icon>
  <arg>$SHARED/apks/$pkg.apk</arg>
  <arg>--data-home</arg>
  <arg>--storage</arg>
  <arg>$SHARED/storage</arg>
  <arg>--root</arg>
  <arg>$SHARED/android</arg>
  <permission system="true">run_native</permission>
  <permission>access_shared</permission>
  <permission>access_internet</permission>
  <permission>record_audio</permission>
  <permission>use_camera</permission>
  <permission>access_location_services</permission>
  <permission>read_device_identifying_information</permission>
  <configuration name="device">
    <platformArchitecture>armle-v7</platformArchitecture>
  </configuration>
</qnx>
EOF

# (MEGLER_BB10_DEVMODE=1: a development-mode BAR, id <id>.testDev_..., which the home screen lists only in Development Mode.)
DEVMODE=()
# Development Mode (dev_mode_enabled in /pps/system/development/devmode) lists development-mode BARs on the home screen;
# without it no unsigned app shows there. MEGLER_BB10_DEVMODE=0 makes a release-mode BAR all the same.
[ "${MEGLER_BB10_DEVMODE:-1}" = 1 ] && DEVMODE=(-devMode)
(cd "$STAGE" && "$QNX_HOST/usr/bin/blackberry-nativepackager.bat" -package "$pkg.bar" "${DEVMODE[@]}" bar-descriptor.xml) | grep -v "^$" || true
[ -f "$STAGE/$pkg.bar" ] || { echo "no BAR made" >&2; exit 1; }
echo "$label ($pkg $version): $(du -k "$STAGE/$pkg.bar" | cut -f1) KB BAR, id $id"

"$SSH" "mkdir -p $SHARED/apks $SHARED/storage"
"$SSH" scp "$APK" "$SHARED/apks/$pkg.apk"
"$SSH" scp "$STAGE/$pkg.bar" "/var/rootdata/$pkg.bar"
"$SSH" "JF=/pps/system/installer/upd/current/job.$pkg.bar; echo 'action::install' > \$JF; echo 'package_location::/var/rootdata/$pkg.bar' >> \$JF; echo 'extras::' >> \$JF; chmod 666 \$JF; i=0; while [ \$i -lt 30 ]; do sleep 1; i=\$((i+1)); grep -q 'result::' \$JF && break; done; grep -E 'result|progress|error' \$JF; ls -d /apps/$id.* 2>/dev/null"
