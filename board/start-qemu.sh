#!/bin/sh
# start-qemu.sh - power on the emulated Kernel Sensor Lab board.
#
#   board/start-qemu.sh                       fake ESP32 on /tmp/ksl.sock, boot via U-Boot
#   board/start-qemu.sh --fake /tmp/ksl.sock  same, socket named explicitly
#   board/start-qemu.sh --esp32 /dev/ttyUSB0  the REAL ESP32 on USB
#   board/start-qemu.sh --direct              skip U-Boot: QEMU loads the kernel itself
#
# Wiring inside QEMU:
#   UART0 (ttyAMA0) -> this terminal (the board's console, you log in here)
#   UART1           -> the fake's socket, or the real ESP32's USB serial port
#
# Quit: Ctrl-A then X.   QEMU monitor: Ctrl-A then C.
#
# Environment overrides:
#   BR_OUT=~/br-ksl        where Buildroot put the images
#   SDCARD=path/to/img     use another SD card image (the tests use a copy)
set -eu

BR_OUT="${BR_OUT:-$HOME/br-ksl}"
IMAGES="$BR_OUT/images"
SDCARD="${SDCARD:-$IMAGES/sdcard.img}"
LINK=fake
LINK_ARG=/tmp/ksl.sock
BOOT=uboot

usage() {
	sed -n '2,17p' "$0" | sed 's/^# \{0,1\}//'
}

# An option value is optional: "--fake" alone keeps the default path.
has_value() {
	[ -n "${1:-}" ] && [ "${1#--}" = "$1" ]
}

while [ $# -gt 0 ]; do
	case "$1" in
	--fake)
		LINK=fake
		if has_value "${2:-}"; then LINK_ARG="$2"; shift; fi
		;;
	--esp32)
		LINK=esp32
		LINK_ARG=/dev/ttyUSB0
		if has_value "${2:-}"; then LINK_ARG="$2"; shift; fi
		;;
	--uboot)  BOOT=uboot ;;
	--direct) BOOT=direct ;;
	-h|--help) usage; exit 0 ;;
	*) echo "start-qemu.sh: unknown option '$1'" >&2; usage >&2; exit 2 ;;
	esac
	shift
done

die() {
	echo "start-qemu.sh: $*" >&2
	exit 1
}

[ -f "$SDCARD" ] || die "no SD card image at $SDCARD (run 'make board' first)"
command -v qemu-system-arm >/dev/null 2>&1 ||
	die "qemu-system-arm not found (sudo apt install qemu-system-arm)"

if [ "$LINK" = fake ]; then
	[ -S "$LINK_ARG" ] ||
		die "no fake ESP32 listening on $LINK_ARG - start it first:
    tools/bin/fake_esp32 --socket $LINK_ARG"
	SERIAL1="unix:$LINK_ARG"
else
	[ -c "$LINK_ARG" ] ||
		die "$LINK_ARG does not exist - is the ESP32 plugged in? (ls /dev/ttyUSB*)"
	[ -r "$LINK_ARG" ] && [ -w "$LINK_ARG" ] ||
		die "no permission for $LINK_ARG - add yourself to dialout:
    sudo usermod -aG dialout \$USER   (then log out and back in)"
	# Don't drop DTR when the port closes (fewer surprise ESP32 resets).
	stty -F "$LINK_ARG" 115200 raw -echo -hupcl 2>/dev/null || true
	SERIAL1="$LINK_ARG"
fi

if [ "$BOOT" = uboot ]; then
	[ -f "$IMAGES/u-boot" ] || die "no $IMAGES/u-boot (run 'make board')"
	set -- -kernel "$IMAGES/u-boot"
else
	set -- -kernel "$IMAGES/zImage" -dtb "$IMAGES/ksl-vexpress.dtb" \
		-append "console=ttyAMA0,115200 root=/dev/mmcblk0p2 rootwait"
fi

echo "start-qemu.sh: booting ($BOOT), UART1 -> $SERIAL1   [quit: Ctrl-A X]"
exec qemu-system-arm -M vexpress-a9 -smp 1 -m 256 \
	-display none -nic none -audio none \
	-drive "file=$SDCARD,if=sd,format=raw" \
	-serial mon:stdio -serial "$SERIAL1" \
	"$@"
