#!/usr/bin/env bash
# Commands run on the rooted BlackBerry (tools/bb10-ssh.sh) with what a test of Megler's apps needs in hand:
#
#   tools/bb10-run.sh '<commands>'
#
#   M      Megler's shared folder; L the library's package; P the player there (its --tool commands)
#   app_id <package's start>   the installed app's full id ("megler.com.android.vending" -> megler.com.android.vending.testDev_...)
#   launch <package's start>   started as the home screen starts it
#   closeall                   every Megler app ended: tests keep one open at a time
#   tap <x> <y>, swipe <x0> <y0> <x1> <y1> <ms>   on the screen, in its pixels
#   backlight                  how bright the screen is (0.000: off)
#   wake                       the power key, where the screen is off (a locked phone stays locked: its owner unlocks it; at night a lit
#                              screen may say 0.000 too, and the key would lock it)
#
# The phone over USB, 169.254.0.1, unless MEGLER_BB10_HOST says otherwise.
cd "$(dirname "$0")/.."
export MEGLER_BB10_HOST=${MEGLER_BB10_HOST:-169.254.0.1}
{ cat <<'H'
M=/accounts/1000/shared/misc/megler
L=$(ls -d /apps/megler.library.* | sed -n 1p); P=$L/native/megler-player
app_id() { cat /pps/system/installer/registeredapps/applications | grep "^$1\." | sed 's/::.*//' | sed -n 1p; }
launch() { A=$(app_id $1); print "msg::launchApp\ndat::$A\nid::kit" > /pps/system/navigator/control; echo "launch $A"; }
closeall() { slay -f megler-player >/dev/null 2>&1; }
tap() { $P --tool tap $1 $2 >/dev/null 2>&1; }
swipe() { $P --tool swipe $1 $2 $3 $4 $5 >/dev/null 2>&1; }
backlight() { grep Current /pps/services/backlight/display0/state | cut -d: -f3; }
wake() { cat /pps/services/navigator/state | grep -q "::notLocked" && return 0; [ "$(backlight)" = "0.000" ] && { print "bid_power::b_down" > /pps/system/buttons/status; sleep 0.2; print "bid_power::b_up" > /pps/system/buttons/status; sleep 2; }; }
H
echo "$1"; } | tools/bb10-ssh.sh "sh -s"
