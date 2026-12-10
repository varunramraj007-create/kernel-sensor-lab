# boot.cmd - the U-Boot script that starts Linux.
#
# post-image.sh turns this text into boot.scr with:
#   mkimage -T script -d boot.cmd boot.scr
# U-Boot runs it at power-on (see CONFIG_BOOTCOMMAND in uboot.fragment).
# These are exactly the commands you can also type by hand at the "=>" prompt.

echo "KSL: loading zImage and ksl-vexpress.dtb from mmc 0:1"
load mmc 0:1 ${kernel_addr_r} zImage
load mmc 0:1 ${fdt_addr_r} ksl-vexpress.dtb

# Kernel command line: console on UART0, root filesystem on partition 2.
setenv bootargs "console=ttyAMA0,115200 root=/dev/mmcblk0p2 rootwait"

# bootz <kernel> <initrd: none> <device tree>
bootz ${kernel_addr_r} - ${fdt_addr_r}
