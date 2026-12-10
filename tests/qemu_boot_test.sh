#!/bin/bash
# qemu_boot_test.sh - boot the emulated board with fake_esp32 and run every
# in-board check. Each "group" is one boot with its own fake_esp32 options.
#
#   tests/qemu_boot_test.sh                 all groups
#   tests/qemu_boot_test.sh main retry      only these groups
#
# Groups: main nodht retry rehello killed autoload
# The tests boot a COPY of sdcard.img, so your own image is never changed.
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export BR_OUT="${BR_OUT:-$HOME/br-ksl}"
ALL_GROUPS="main nodht retry rehello killed autoload"
TMP="$(mktemp -d /tmp/ksl-test.XXXXXX)"
FAKE_PID=""

kill_fake() {
	if [ -n "$FAKE_PID" ]; then
		kill "$FAKE_PID" 2>/dev/null
		wait "$FAKE_PID" 2>/dev/null
		FAKE_PID=""
	fi
}
trap 'kill_fake; rm -rf "$TMP"' EXIT

fake_opts() {
	case "$1" in
	main)     echo "--interval-ms 500 --bad-every 3 --junk-every 5" ;;
	nodht)    echo "--no-dht" ;;
	retry)    echo "--drop-cmds 2" ;;
	rehello)  echo "--rehello-after 3" ;;
	killed)   echo "" ;;
	autoload) echo "" ;;
	*)        return 1 ;;
	esac
}

run_group() {
	local g="$1" sock="$TMP/ksl.sock" log="$TMP/fake-$1.log" opts rc i

	opts="$(fake_opts "$g")" || { echo "unknown group '$g'"; return 1; }
	cp "$BR_OUT/images/sdcard.img" "$TMP/sdcard.img"
	rm -f "$sock"
	# shellcheck disable=SC2086  # opts is a list of separate options
	"$ROOT/tools/bin/fake_esp32" --socket "$sock" $opts > "$log" 2>&1 &
	FAKE_PID=$!
	for i in $(seq 50); do
		[ -S "$sock" ] && break
		sleep 0.1
	done

	SDCARD="$TMP/sdcard.img" FAKE_LOG="$log" FAKE_PID="$FAKE_PID" SOCK="$sock" \
		expect "$ROOT/tests/qemu_boot_test.exp" "$g" "$ROOT"
	rc=$?
	kill_fake
	if [ $rc -ne 0 ]; then
		echo "--- last lines of the fake_esp32 log ($g):"
		tail -n 30 "$log"
	fi
	return $rc
}

command -v expect >/dev/null || { echo "expect not installed (sudo apt install expect)"; exit 1; }
[ -f "$BR_OUT/images/sdcard.img" ] || { echo "no $BR_OUT/images/sdcard.img - run 'make board' first"; exit 1; }
make -s -C "$ROOT" tools || exit 1

for g in ${*:-$ALL_GROUPS}; do
	echo
	echo "=================== group: $g ==================="
	if ! run_group "$g"; then
		echo "QEMU TESTS FAILED (group $g)"
		exit 1
	fi
done
echo
echo "ALL QEMU TESTS PASSED"
