#!/bin/sh
# test_sensorview.sh - run sensorview against a fake sysfs folder on the PC.
# The driver's sysfs files are plain text files, so a normal folder with the
# same file names behaves exactly like /sys/bus/serial/devices/serial0-0/.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="$ROOT/userspace/bin/sensorview"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
FAILS=0

pass() { echo "  ok   $1"; }
fail() { echo "  FAIL $1"; FAILS=$((FAILS + 1)); }

expect_eq() {   # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else
		fail "$1"; echo "       expected: $2"; echo "       actual:   $3"; fi
}

make_dev() {    # dir: write a full set of driver files
	mkdir -p "$1"
	echo 12    > "$1/seq"
	echo 24600 > "$1/temperature"
	echo 58300 > "$1/humidity"
	echo 72    > "$1/light"
	echo 1     > "$1/motion"
	echo 350   > "$1/last_update_ms"
	echo 0     > "$1/errors"
}

echo "test_sensorview:"

make_dev "$TMP/full"
expect_eq "full reading" \
	"seq=12 temp=24.60C hum=58.30% light=72% motion=1 age=350ms errors=0" \
	"$("$BIN" --dev "$TMP/full" --once)"

make_dev "$TMP/notemp"
rm "$TMP/notemp/temperature"
expect_eq "missing temperature prints --" \
	"seq=12 temp=-- hum=58.30% light=72% motion=1 age=350ms errors=0" \
	"$("$BIN" --dev "$TMP/notemp" --once)"

make_dev "$TMP/neg"
echo -5250 > "$TMP/neg/temperature"
expect_eq "negative temperature" \
	"seq=12 temp=-5.25C hum=58.30% light=72% motion=1 age=350ms errors=0" \
	"$("$BIN" --dev "$TMP/neg" --once)"

make_dev "$TMP/small"
echo -50 > "$TMP/small/temperature"
expect_eq "temperature between -1 and 0" \
	"seq=12 temp=-0.05C hum=58.30% light=72% motion=1 age=350ms errors=0" \
	"$("$BIN" --dev "$TMP/small" --once)"

out="$("$BIN" --dev /nonexistent --once 2>&1)"
rc=$?
expect_eq "no device: exit code 1" "1" "$rc"
expect_eq "no device: message" \
	"sensorview: no esp32_sensor device found (is the driver loaded?)" "$out"

"$BIN" --interval-ms 5 --dev "$TMP/full" --once >/dev/null 2>&1
expect_eq "interval below 100 rejected" "2" "$?"

"$BIN" --bogus >/dev/null 2>&1
expect_eq "unknown option rejected" "2" "$?"

if [ "$FAILS" -eq 0 ]; then
	echo "test_sensorview: all checks passed"
	exit 0
fi
echo "test_sensorview: $FAILS failure(s)"
exit 1
