#!/bin/sh
# post-image.sh - Buildroot runs this after building everything.
# It turns boot.cmd into boot.scr and packs the SD card image.
set -e

BOARD_DIR="$(dirname "$0")"

"$HOST_DIR/bin/mkimage" -A arm -O linux -T script -C none \
	-n "KSL boot script" -d "$BOARD_DIR/boot.cmd" "$BINARIES_DIR/boot.scr"

support/scripts/genimage.sh -c "$BOARD_DIR/genimage.cfg"

# genimage writes only up to the end of the last partition. QEMU refuses SD
# card images whose size is not a power of two, so pad the file to 128 MiB
# (the size in genimage.cfg). The extra space reads as zeros.
truncate -s 128M "$BINARIES_DIR/sdcard.img"
