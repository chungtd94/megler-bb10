#!/bin/sh
# Megler's library on BlackBerry 10: the steps of what the library app (src/Library.cpp) is asked to do, one at a time.
#
#   megler-lib.sh <what> [<package or file>]
#
# Each line it prints is one of
#   step: <text>        what it is doing now (the library shows it)
#   done: <what> <pkg>  it is done
#   error: <text>       it is not
# and anything else is for the log. The heavy parts are the player's tools (megler-player --tool, app/bb10/tool.c): the
# core reads an APK and unpacks a bundle, makes a BAR, and installs it as root.
#
# Megler's shared folder (the access_shared permission's) holds the library: apks/<package>.apk (and .apk.splits),
# library/<package>.json (the APK's report) and .png (its icon), .home when its own app is on the home screen;
# inbox/ (APKs put there over USB or by the test kit, taken in at the library's start); android/ (the Android root);
# storage/ (the apps' shared storage); aot/ (the apps' code compiled ahead of time, src/Compile.cpp); logs/; settings.ini.
#
#   MEGLER_PLAYER   the player (the library's own copy, app/native/megler-player)
#   MEGLER_DPI      the density a bundle's splits are chosen for; MEGLER_LANGS its languages ("ru,en")
M=/accounts/1000/shared/misc/megler
P=${MEGLER_PLAYER:-app/native/megler-player}
APKS=$M/apks
LIB=$M/library
INBOX=$M/inbox
BARS=$M/bars
STORAGE=$M/storage
LOGS=$M/logs
mkdir -p $APKS $LIB $INBOX $BARS $STORAGE $LOGS
# (Megler's own folders are none of the phone's pictures and music: its media library went through every file an app wrote there, the app's own work on the
# flash waiting for it. The apps' shared storage is, but for what is there for Megler's services and the apps' own Android folder.)
for d in android aot apks apps bars bundled inbox library logs services splash storage/services storage/sdcard/Android; do
  [ -d $M/$d ] && [ ! -f $M/$d/.nomedia ] && : > $M/$d/.nomedia
done

json_get() { sed -n "s/.*\"$1\":\"\([^\"]*\)\".*/\1/p" "$2" | sed -n 1p; }
# (A non-digit after the number: QNX's sed gave the group one digit and the rest to the ".*" after it -- Play Store's 8.)
json_num() { sed -n "s/.*\"$1\":\([0-9][0-9]*\)[^0-9].*/\1/p" "$2" | sed -n 1p; }
fail() { echo "error: $*"; exit 1; }

# The phone's apps as the Java apps see them (megler_run_config.apps_dir; the player's --apps, apps/ by default): apps.txt,
# a line for each app on the home screen -- package, launcher activity, label, version name, version code, by tabs -- and
# its icon as <package>.png. An app store's install is done when its app is here at the APK's version (megler.Installs).
# And <package>/: its activities and the services other apps may bind (activities.json, services.json: megler.PhoneApps --
# another app's activity started, the Play Store's licensing service bound), written again when the APK is another
# (source.txt: its path, size and version), as the W10M library's PhoneAppsList does. The player's tool does it, in a second for 25
# apps: this script took 9 to 45, some twenty programs started for each.
APPS=$M/apps
apps_list() { "$P" --tool apps $M; }

# A file into the import's folder: one that an app handed over (from-apps/) is Megler's already and is moved, which costs
# nothing on the same volume; one that Megler brings (its package's google/, or bundled/) gets a second name there, which
# costs nothing either, where a copy of Google Play services is 260 MB; any other is copied.
take() {
  case $1 in
    $M/from-apps/*) mv "$1" "$2" 2>/dev/null || cp "$1" "$2" ;;
    $M/bundled/*|*/app/native/google/*) named "$1" "$2" || { cp "$1" "$2" && chmod a+r "$2" 2>/dev/null; [ -s "$2" ]; } ;;
    *) cp "$1" "$2" ;;
  esac
}

# A second name for a file, where every app may read it by that: an app reads the APKs as itself, and a package's own files
# are the installer's to give or not to give to others.
named() {
  ln "$1" "$2" 2>/dev/null || return 1
  case $(ls -l "$2" 2>/dev/null) in
    -??????r*) return 0 ;;
  esac
  rm -f "$2"
  return 1
}

# An APK or a bundle (.apks .xapk .apkm) taken into the library; its package said at the end.
import_file() {
  f=$1
  name=${f##*/}
  ext=${name##*.}
  tmp=$M/.import
  rm -rf $tmp
  mkdir -p $tmp
  case $ext in
    apk|APK)
      if [ -d "$f" ]; then
        # A folder of one app's APKs, its base and its splits: what an app's PackageInstaller session committed (an app
        # store's install, handed over by the player's install_apk). The base is the one whose manifest names no split.
        echo "step: copy $name"
        mkdir -p $tmp/x.apk.splits
        for a in "$f"/*.apk "$f"/*.APK; do
          [ -f "$a" ] || continue
          "$P" --tool report "$a" > $tmp/one.json 2>/dev/null
          if grep -q 'its split' $tmp/one.json; then take "$a" $tmp/x.apk.splits/ || fail "copy $name"
          elif [ ! -f $tmp/x.apk ]; then take "$a" $tmp/x.apk || fail "copy $name"
          else fail "two bases in $name"; fi
        done
        [ -f $tmp/x.apk ] || fail "no base APK in $name"
        ls $tmp/x.apk.splits/*.apk > /dev/null 2>&1 || rm -rf $tmp/x.apk.splits
      else
        echo "step: copy $name"
        take "$f" $tmp/x.apk || fail "copy $name"
      fi
      ;;
    apks|APKS|xapk|XAPK|apkm|APKM|zip|ZIP)
      echo "step: unpack $name"
      "$P" --tool unpack "$f" $tmp/x.apk $tmp/x.apk.splits ${MEGLER_DPI:-320} "${MEGLER_LANGS:-en}" > $tmp/unpack.txt 2>&1
      cat $tmp/unpack.txt
      [ -f $tmp/x.apk ] || fail "unpack $name"
      ;;
    *) fail "not an APK: $name" ;;
  esac
  echo "step: read $name"
  if [ -d $tmp/x.apk.splits ]; then "$P" --tool report $tmp/x.apk $tmp/x.apk.splits > $tmp/report.json
  else "$P" --tool report $tmp/x.apk > $tmp/report.json; fi
  pkg=$(json_get package $tmp/report.json)
  [ -n "$pkg" ] || { cat $tmp/report.json; fail "unreadable $name"; }
  rm -rf $APKS/$pkg.apk $APKS/$pkg.apk.splits
  mv $tmp/x.apk $APKS/$pkg.apk || fail "keep $name"
  [ -d $tmp/x.apk.splits ] && mv $tmp/x.apk.splits $APKS/$pkg.apk.splits
  cp $tmp/report.json $LIB/$pkg.json
  if [ -d $APKS/$pkg.apk.splits ]; then "$P" --tool icon $APKS/$pkg.apk $LIB/$pkg.png $APKS/$pkg.apk.splits
  else "$P" --tool icon $APKS/$pkg.apk $LIB/$pkg.png; fi
  rm -rf $tmp
  echo "done: import $pkg"
}

# The report and icon of an APK in apks/ that has none yet (put there by tools/bb10-install-apk.sh, or kept from before).
describe() {
  pkg=$1
  [ -f $APKS/$pkg.apk ] || return
  if [ -d $APKS/$pkg.apk.splits ]; then "$P" --tool report $APKS/$pkg.apk $APKS/$pkg.apk.splits > $LIB/$pkg.json
  else "$P" --tool report $APKS/$pkg.apk > $LIB/$pkg.json; fi
  "$P" --tool icon $APKS/$pkg.apk $LIB/$pkg.png > /dev/null
}

op=$1
shift
case $op in
  import)
    import_file "$1"
    ;;
  inbox)
    # Every APK and bundle in inbox/, taken in and taken away from there.
    for f in $INBOX/*; do
      [ -f "$f" ] || continue
      ( import_file "$f" ) && rm -f "$f"
    done
    for a in $APKS/*.apk; do
      [ -f "$a" ] || continue
      pkg=${a##*/}
      pkg=${pkg%.apk}
      [ -s $LIB/$pkg.json ] || { echo "step: read $pkg"; describe $pkg; }
    done
    apps_list
    echo "done: inbox -"
    ;;
  home)
    # The app's own BAR, made here and installed: its icon on the home screen.
    pkg=$1
    [ -f $APKS/$pkg.apk ] || fail "no APK of $pkg"
    [ -s $LIB/$pkg.json ] || describe $pkg
    label=$(json_get label $LIB/$pkg.json)
    [ -n "$label" ] || label=$pkg
    ver=$(json_get versionName $LIB/$pkg.json)
    [ -n "$ver" ] || ver=1
    icon=$LIB/$pkg.png
    [ -f $icon ] || icon=app/native/assets/images/megler.png
    # (In the Background: the app's own setting, else Megler's; "rest" makes a BAR that asks no run_when_backgrounded.)
    bg=$(sed -n "s/^app\.$pkg\.background=//p" $M/settings.ini 2>/dev/null | sed -n 1p)
    [ -n "$bg" ] || bg=$(sed -n "s/^megler\.background=//p" $M/settings.ini 2>/dev/null | sed -n 1p)
    rests=
    [ "$bg" = rest ] && rests=--rests
    # (A game's first activity asks to be held on its side: BlackBerry 10 starts the app so.)
    sideways=
    [ "$(json_get orientation $LIB/$pkg.json)" = landscape ] && sideways=--sideways
    # (The phone's text messages and calls, for an app the user has given them to in its settings here: BlackBerry 10 asks once more at its next start. app/bb10/phonewatch.c.)
    asks=
    if [ "$(sed -n "s/^app\.$pkg\.phone=//p" $M/settings.ini 2>/dev/null | sed -n 1p)" = on ]; then
      grep -q -E '"android\.permission\.(RECEIVE|READ)_SMS"|"smsRetriever":true' $LIB/$pkg.json && asks=access_sms_mms
      grep -q '"android\.permission\.READ_CALL_LOG"' $LIB/$pkg.json && asks=$asks${asks:+,}access_phone,read_phonecall_details
      [ -n "$asks" ] && asks="--asks $asks"
    fi
    set -- megler.$pkg "$label" "$ver" $icon "$P" $rests $sideways $asks $APKS/$pkg.apk
    if [ -d $APKS/$pkg.apk.splits ]; then set -- "$@" --splits $APKS/$pkg.apk.splits; fi
    set -- "$@" --data-home --storage $STORAGE --root $M/android
    # (An app that is there from a package of the same form but for Megler's own player gets that alone: tool.c, player-put.)
    form=$("$P" --tool bar - "$@" | sed -n 's/^form: //p')
    if [ -n "$form" ] && [ -f $LIB/$pkg.home ] && [ "$(cat $LIB/$pkg.form 2>/dev/null)" = "$form" ]; then
      echo "step: install $label"
      if "$P" --tool player-put megler.$pkg "$P" > $BARS/$pkg.txt 2>&1; then
        cat $BARS/$pkg.txt
        echo "$ver $(cat app/native/version.txt 2>/dev/null)" > $LIB/$pkg.home
        echo "done: home $pkg"
        exit 0
      fi
      cat $BARS/$pkg.txt
    fi
    echo "step: make $label"
    "$P" --tool bar $BARS/$pkg.bar "$@" || fail "make $label"
    echo "step: install $label"
    "$P" --tool install $BARS/$pkg.bar > $BARS/$pkg.txt 2>&1
    cat $BARS/$pkg.txt
    rm -f $BARS/$pkg.bar $LIB/$pkg.form
    grep -q 'result::success' $BARS/$pkg.txt || fail "install $label: $(grep -E 'result|error|root' $BARS/$pkg.txt | sed -n 1p)"
    [ -n "$form" ] && echo "$form" > $LIB/$pkg.form
    # (The app's version, and the Megler that made its BAR: "Update All" makes again what an older Megler made.)
    echo "$ver $(cat app/native/version.txt 2>/dev/null)" > $LIB/$pkg.home
    # (How it was made to be in the background, for the library to make it again when the setting changes.)
    if [ -n "$rests" ]; then echo rest > $LIB/$pkg.background; else rm -f $LIB/$pkg.background; fi
    apps_list
    echo "done: home $pkg"
    ;;
  uninstall)
    pkg=$1
    echo "step: uninstall $pkg"
    "$P" --tool uninstall megler.$pkg
    rm -f $LIB/$pkg.home $LIB/$pkg.background
    # (Its code compiled ahead of time: src/Compile.cpp.)
    rm -rf $M/aot/$pkg $M/aot/$pkg.wanted $M/aot/$pkg.framework
    apps_list
    echo "done: uninstall $pkg"
    ;;
  remove)
    pkg=$1
    if [ -f $LIB/$pkg.home ]; then
      echo "step: uninstall $pkg"
      "$P" --tool uninstall megler.$pkg
    fi
    rm -rf $APKS/$pkg.apk $APKS/$pkg.apk.splits $LIB/$pkg.json $LIB/$pkg.png $LIB/$pkg.home $LIB/$pkg.form $LIB/$pkg.background $APPS/$pkg.png \
      $M/aot/$pkg $M/aot/$pkg.wanted $M/aot/$pkg.framework $STORAGE/put-data/$pkg
    apps_list
    echo "done: remove $pkg"
    ;;
  clear-data|clear-cache)
    "$P" --tool $op $STORAGE "$1" || fail "$op $1"
    echo "done: $op $1"
    ;;
  launch)
    # As root, by the launcher (when the app's invoke target does not answer).
    "$P" --tool launch megler.$1 || fail "launch $1"
    echo "done: launch $1"
    ;;
  root-check)
    "$P" --tool root-check
    echo "done: root-check -"
    ;;
  android-root)
    # The Android root out of the library's own package, when the one in the shared folder is not this library's.
    stamp=$(cat app/native/android-root.stamp 2>/dev/null)
    [ -n "$stamp" ] || fail "no android-root.stamp in the package"
    [ "$(cat $M/android/.megler-stamp 2>/dev/null)" = "$stamp" ] && { echo "done: android-root -"; exit 0; }
    echo "step: android"
    rm -rf $M/android.new
    mkdir -p $M/android.new
    tarfile=$(pwd)/app/native/android-root.tar
    (cd $M/android.new && tar -xf $tarfile) || fail "android root not unpacked"
    echo "$stamp" > $M/android.new/.megler-stamp
    rm -rf $M/android.old
    [ -d $M/android ] && mv $M/android $M/android.old
    # (The phone's file system may go on finding a renamed folder by its old name for as long as the folder is there: the new one would be put into it, and
    # go with it. Seen on the Leap, 2026-12-27, with the services' folder; what brings it about is not known, probe/renamedir.c.)
    [ -e $M/android ] && rm -rf $M/android.old
    mv $M/android.new $M/android || fail "android root not in place"
    [ "$(cat $M/android/.megler-stamp 2>/dev/null)" = "$stamp" ] || fail "android root not in place"
    rm -rf $M/android.old
    echo "done: android-root -"
    ;;
  bundled)
    # What Megler brings, as the W10M package's bitgapps and platform-apps: microG's Google Play services and the Google
    # Services Framework for the apps (services/), from this package (google/, tools/build-library-qnx.sh) or, for one made
    # without them, bundled/; Android's own Settings (in this package) put in the library once.
    # And the program that tells the apps' players of the phone's text messages and calls (bin/, app/bb10-phone).
    mkdir -p $M/services $M/bundled $M/bin
    if [ -f app/native/megler-phonewatch ] && [ "$(cat $M/bin/version.txt 2>/dev/null)" != "$(cat app/native/version.txt)" ]; then
      cp app/native/megler-phonewatch $M/bin/megler-phonewatch.new && chmod 755 $M/bin/megler-phonewatch.new &&
        mv -f $M/bin/megler-phonewatch.new $M/bin/megler-phonewatch && cat app/native/version.txt > $M/bin/version.txt
    fi
    # (The package this Megler updated itself from, 200 MB twice: the Megler that put it there was ended by the installer before it could take it away.)
    own=Megler_$(cat app/native/version.txt)_BB10.bar
    if [ -f /accounts/1000/shared/misc/megler/ota/$own ]; then
      echo "taken away: ota/$own"
      rm -f /accounts/1000/shared/misc/megler/ota/$own
      "$P" --tool root "rm -f /var/rootdata/$own"
    fi
    # (bundled/ is where the kits of 0.1.0.50 and 0.1.0.51 put the four of them: what this package has too is not kept twice.)
    for f in app/native/google/*.apk; do
      [ -f "$f" ] && [ -f $M/bundled/${f##*/} ] && rm -f $M/bundled/${f##*/}
    done
    for pair in MicroGGmsCore.apk:microg.apk GoogleServicesFramework.apk:gsf.apk; do
      from=$(pwd)/app/native/google/${pair%%:*}
      [ -f "$from" ] || from=$M/bundled/${pair%%:*}
      to=$M/services/${pair##*:}
      [ -f "$from" ] || continue
      if [ "$(ls -l "$from" | sed 's/  */ /g' | cut -d' ' -f5)" != "$(ls -l "$to" 2>/dev/null | sed 's/  */ /g' | cut -d' ' -f5)" ]; then
        echo "step: copy ${pair%%:*}"
        # (a second name of the file, as in take; the one of a try cut short is taken away first: a copy would be written through it)
        rm -f "$to.new"
        { named "$from" "$to.new" || cp "$from" "$to.new"; } && { chmod a+r "$to.new" 2>/dev/null; mv "$to.new" "$to"; }
      fi
    done
    if [ -f app/native/platform-apps/AndroidSettings.apk ] && [ ! -f $LIB/android-settings.offered ]; then
      import_file app/native/platform-apps/AndroidSettings.apk && echo "$(date)" > $LIB/android-settings.offered
    fi
    # (the phone's apps described for the others: a library of before wrote no activities.json and services.json)
    apps_list
    echo "done: bundled -"
    ;;
  self-install)
    # A newer Megler's BAR, downloaded from GitHub: installed over this one (the installer ends the library as it does).
    echo "step: install Megler"
    "$P" --tool install "$1" > $M/ota/install.txt 2>&1
    cat $M/ota/install.txt
    grep -q 'result::success' $M/ota/install.txt || fail "Megler not installed: $(grep -E 'result|error|root' $M/ota/install.txt | sed -n 1p)"
    echo "done: self-install -"
    ;;
  data-zip|sdcard-zip|sdcard-remove)
    # An app's data from a ZIP (a game's OBB, its Android/data), a ZIP into /sdcard, or what that put there taken away:
    # "<package>|<zip>|<folder in /sdcard>" (the player's tools; the core's answer as a JSON line after "result: ").
    OLDIFS=$IFS
    IFS='|'
    set -- $1
    IFS=$OLDIFS
    pkg=$1
    echo "step: zip $2"
    case $op in
      data-zip) "$P" --tool data-zip "$2" $STORAGE $pkg || fail "the ZIP was not installed" ;;
      sdcard-zip) "$P" --tool sdcard-zip "$2" $STORAGE $pkg "$3" || fail "the ZIP was not installed" ;;
      sdcard-remove) "$P" --tool sdcard-installed $STORAGE $pkg remove || fail "not removed" ;;
    esac
    echo "done: $op $pkg"
    ;;
  probe)
    # Settings' Probe: how Android code can run on this phone, measured, into logs/megler-probe.log.
    echo "step: probe -"
    mkdir -p $M/logs
    "$P" --tool probe $STORAGE 2>/dev/null > $M/logs/megler-probe.log
    echo "probe ended: $?" >> $M/logs/megler-probe.log
    echo "done: probe -"
    ;;
  save-logs)
    # Every log of Megler's into one archive in Downloads, for a report.
    out=/accounts/1000/shared/downloads/megler-logs-$(date +%Y%m%d-%H%M%S).tar
    (cd $M && tar -cf $out logs library settings.ini 2>/dev/null)
    [ -f $out ] || fail "logs not saved"
    echo "saved: $out"
    echo "done: save-logs -"
    ;;
  *)
    fail "what is $op?"
    ;;
esac
