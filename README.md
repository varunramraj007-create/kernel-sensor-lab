# Kernel Sensor Lab

Build your own embedded Linux, from the bootloader up to a kernel driver, and
connect it to a real microcontroller.

```
  ┌──────────── your Dell (Ubuntu) ────────────────────────────────────────┐
  │                                                                        │
  │   QEMU: an emulated ARM board (Versatile Express, Cortex-A9)           │
  │   ┌────────────────────────────────────────────────────────────┐       │
  │   │ U-Boot -> Linux 6.18 -> your device tree -> YOUR driver      │       │
  │   │                                    esp32_sensor.ko           │       │
  │   │  /sys/.../temperature  humidity  light  motion               │       │
  │   │  /sys/class/leds/esp32:blue                                  │       │
  │   │              UART0 = console        UART1 = the ESP32 link   │       │
  │   └──────────────────┬────────────────────────┬─────────────────┘       │
  │              your terminal          /dev/ttyUSB0  or  fake_esp32        │
  └──────────────────────────────────────────────┬─────────────────────────┘
                                                 │ USB cable
                                ┌────────────────┴───────────────┐
                                │ ESP32 DevKit V1 (your firmware) │
                                │ DHT22 · PIR · LDR · blue LED    │
                                └────────────────────────────────┘
```

You will:

- flash C firmware onto an ESP32 with **ESP-IDF** and **FreeRTOS**;
- build a complete Linux system with **Buildroot**: cross-compiler, kernel,
  root filesystem and SD card image;
- boot it on an emulated ARM board in **QEMU**, first directly, then through
  **U-Boot**, by hand and by script;
- describe the hardware with a **device tree** and change it;
- write **kernel modules**: hello world, parameters, a character device;
- write a real **serdev driver** that reads the ESP32 over a serial port and
  shows the readings in **sysfs**, and drives the ESP32's LED through the
  **LED subsystem** (so kernel triggers like `heartbeat` work);
- load it at boot and read it from a user-space program.

No ESP32 yet? Everything from stage 2 onward works with `fake_esp32`, a
program that pretends to be the ESP32. Hardware details (wiring, how each
sensor works, flashing, fixing USB problems) are in
**[HARDWARE_GUIDE.md](HARDWARE_GUIDE.md)**.

---

## Contents

- [How this project is laid out](#how-this-project-is-laid-out)
- [Stage 0 - Get ready](#stage-0---get-ready)
- [Stage 1 - The ESP32](#stage-1---the-esp32-needs-the-esp32)
- [Stage 2 - Build your embedded Linux](#stage-2---build-your-embedded-linux)
- [Stage 3 - The bootloader (U-Boot)](#stage-3---the-bootloader-u-boot)
- [Stage 4 - The device tree](#stage-4---the-device-tree)
- [Stage 5 - Your first kernel modules](#stage-5---your-first-kernel-modules)
- [Stage 6 - The ESP32 driver](#stage-6---the-esp32-driver)
- [Stage 7 - Control the ESP32 LED from Linux](#stage-7---control-the-esp32-led-from-linux)
- [Stage 8 - Load at boot + sensorview](#stage-8---load-at-boot--sensorview)
- [Stage 9 - How this maps to a real board, and what next](#stage-9---how-this-maps-to-a-real-board-and-what-next)
- [Tests](#tests)
- [Troubleshooting](#troubleshooting)
- [Learning log](#learning-log)

Steps marked **(needs the ESP32)** need the real board. They were not run in
the build lab, which had no ESP32 attached.

---

## How this project is laid out

```
kernel-sensor-lab/
  README.md              you are here
  HARDWARE_GUIDE.md      parts, wiring, how each part works, flashing
  Makefile               make test | coverage | tools | firmware | board | qemu-test
  protocol/              the line protocol, ONE C file used by the ESP32, the kernel and the PC
  firmware/              ESP-IDF projects for the ESP32
    components/          dht22, sensors, ksl_proto (shared code)
    apps/01_blink  02_sensors_print  03_sensor_link
  board/                 Buildroot "external tree": everything that defines OUR board
    configs/ksl_defconfig     what Buildroot builds
    linux.fragment            kernel options we add
    uboot.fragment            U-Boot options we add
    dts/ksl-vexpress.dts      our device tree
    boot.cmd                  the U-Boot boot script (source)
    genimage.cfg              SD card layout
    post-image.sh             runs after the build: makes boot.scr and sdcard.img
    rootfs-overlay/           files copied into the board's root filesystem
    package/                  our two Buildroot packages: ksl-modules, sensorview
    start-qemu.sh             power on the emulated board
  kernel/                01_hello  02_params  03_chardev  esp32_sensor   (kernel modules)
  userspace/sensorview.c a normal Linux program that reads the driver
  tools/fake_esp32.c     pretend ESP32 for testing without hardware
  tests/                 unit tests + the QEMU boot test
  docs/                  DESIGN.md (why), PLAN.md (how it was built), captures/ (real output)
```

The protocol, one line per message, human-readable so you can watch it:

| Direction | Line | Meaning |
|---|---|---|
| ESP32 -> Linux | `$HELLO,1*5F` | "I just started, firmware version 1" |
| ESP32 -> Linux | `$KSL,12,2460,5830,72,1*41` | reading #12: 24.60 °C, 58.30 %, light 72 %, motion 1 |
| Linux -> ESP32 | `$LED,1*50` | turn the LED on |
| Linux -> ESP32 | `$INT,2000*7D` | report every 2000 ms |
| ESP32 -> Linux | `$ACK,LED*28` | "done" |

`*XX` is a checksum: the XOR of every character between `$` and `*`, in hex.
A damaged line fails the check and is dropped and counted. A missing DHT22
value is sent as `NA`.

---

## Stage 0 - Get ready

**Goal:** the Dell has the repository, the tools and enough disk space.

### 0.1 Disk space

```bash
df -h ~
```

The Buildroot build needs about **15 GB** free, and ESP-IDF needs about
**3 GB**.

### 0.2 Packages

```bash
sudo apt update
sudo apt install -y build-essential git make gcc g++ unzip bc cpio rsync wget \
  file patch perl gawk python3 python3-venv python3-pip libncurses-dev \
  flex bison gperf cmake ninja-build ccache libffi-dev libssl-dev dfu-util \
  libusb-1.0-0 qemu-system-arm expect picocom socat u-boot-tools lcov
```

What each group is for:

- **Building Buildroot:** `build-essential`, `bc`, `cpio`, `rsync`, `file`,
  `libncurses-dev` (for `menuconfig`) and friends.
- **ESP-IDF:** `flex`, `bison`, `gperf`, `cmake`, `ninja-build`, `ccache`,
  `dfu-util`, `libusb`.
- **Running the board:** `qemu-system-arm`.
- **Tests:** `expect`, `socat`, `lcov`.
- **Looking at the serial line:** `picocom`.

### 0.3 Get the repository

```bash
cd ~
git clone https://github.com/<you>/kernel-sensor-lab.git
cd kernel-sensor-lab
```

(Replace `<you>` with your GitHub name. No GitHub? Copy the folder from the
Windows laptop with a USB stick, or with
`scp -r kernel-sensor-lab <user>@<dell-ip>:~/`.)

### 0.4 First check: unit tests

These run on the PC and need no hardware:

```bash
make test
```

```
test_proto
  test_checksum_reference
  ...
test_proto: 128 checks, 0 failures
test_sensor_math: 16 checks, 0 failures
test_sensorview:
  ok   full reading
  ok   missing temperature prints --
  ok   negative temperature
  ok   temperature between -1 and 0
  ok   no device: exit code 1
  ok   no device: message
  ok   interval below 100 rejected
  ok   unknown option rejected
test_sensorview: all checks passed
ALL UNIT TESTS PASSED
```

**What just happened:** the protocol code in `protocol/ksl_proto.c` was
compiled for your PC and tested: the checksum, formatting, parsing, broken
lines and boot noise. The ESP32's sensor maths and the `sensorview` program
were tested too. The same protocol file later runs on the ESP32 and inside the
Linux kernel, so a bug found here is a bug you won't have to hunt on hardware.

---

## Stage 1 - The ESP32 (needs the ESP32)

**Goal:** program the ESP32 in C, read the sensors, and turn it into a
"sensor chip" that speaks the protocol.

Wire the sensors first: see [HARDWARE_GUIDE.md section 3](HARDWARE_GUIDE.md#3-wiring).

### 1.1 ESP-IDF (v5.4 or newer)

The firmware needs **ESP-IDF v5.4 or newer**. It was built and tested with
**v5.4.4**. Already have it? Check the version and skip the install:

```bash
idf.py --version          # after loading it (below); must say v5.4 or higher
```

Otherwise install v5.4.4 (once, about 3 GB):

```bash
mkdir -p ~/esp && cd ~/esp
git clone -b v5.4.4 --recursive --shallow-submodules --depth 1 \
  https://github.com/espressif/esp-idf.git
cd esp-idf
./install.sh esp32
```

Then, in **every new terminal** where you build firmware:

```bash
. ~/esp/esp-idf/export.sh        # or wherever your esp-idf folder is
```

Then build all three apps at once:

```bash
cd ~/kernel-sensor-lab
make firmware
```

(On Windows with the Espressif installer, open the "ESP-IDF PowerShell"
shortcut, `cd` into `firmware\apps\01_blink`, and run `idf.py build`.)

### 1.2 Let Linux use the USB port (once)

Follow [HARDWARE_GUIDE.md section 6.1-6.2](HARDWARE_GUIDE.md#6-flashing-the-esp32-on-the-dell):
`lsusb`, `dmesg`, the `dialout` group, and removing `brltty`.

### 1.3 First flash: blink

```bash
cd ~/kernel-sensor-lab/firmware/apps/01_blink
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

You should see the blue LED blink and:

```
I (...) blink: LED ON
I (...) blink: LED OFF
```

Quit the monitor with **Ctrl-]**.

**What just happened:** `idf.py build` cross-compiled your C code, FreeRTOS
and the ESP-IDF drivers for the ESP32's Xtensa CPU. `flash` wrote the
bootloader, partition table and app to the ESP32's flash chip over USB.
`app_main()` in `main/main.c` runs as a FreeRTOS task. `vTaskDelay()` gives
the CPU away while it waits, instead of spinning.

### 1.4 Read the sensors: two tasks at once

```bash
cd ../02_sensors_print
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

You should see this, while the LED blinks fast:

```
I (...) sensors_print: #1 temp=24.60 C hum=58.30 % light=72 % motion=0
```

Wave your hand at the PIR (`motion=1`), and cover the LDR (`light` drops).

**What just happened:** two FreeRTOS tasks run "at the same time": one reads
and prints, one blinks. The DHT22 driver (`components/dht22/dht22.c`) times
microsecond pulses on one wire. The LDR goes through the ADC
(`components/sensors/sensors.c`). [HARDWARE_GUIDE.md section 4](HARDWARE_GUIDE.md#4-how-each-part-works)
explains each sensor.

### 1.5 The link firmware

```bash
cd ../03_sensor_link
idf.py build
idf.py -p /dev/ttyUSB0 flash          # no monitor: this firmware prints no logs
picocom -b 115200 /dev/ttyUSB0        # quit: Ctrl-A then Ctrl-X
```

You should see this (the first line is the ESP32 ROM's reset banner):

```
ets Jun  8 2016 00:22:57
$HELLO,1*5F
$KSL,1,2460,5830,72,0*72
$KSL,2,...
```

Type `$LED,1*50` and press Enter. The blue LED turns on, and `$ACK,LED*28`
comes back.

**What just happened:** UART0, the USB serial port, now carries only protocol
lines. `sdkconfig.defaults` turns every log message off, because one stray log
line would look like a damaged line to Linux. The ESP32 is now a peripheral,
just like a real sensor chip.

---

## Stage 2 - Build your embedded Linux

**Goal:** build a cross-compiler, kernel, bootloader, root filesystem and SD
card image with one command, then boot it.

### 2.1 Get Buildroot (LTS branch 2026.02.x)

```bash
cd ~
git clone -b 2026.02.x --depth 1 https://gitlab.com/buildroot.org/buildroot.git
```

### 2.2 Build (30-90 minutes the first time)

```bash
cd ~/kernel-sensor-lab
make board
```

This runs Buildroot with `O=~/br-ksl`, so all build output goes to
`~/br-ksl`, outside the repository. The first run applies our
`board/configs/ksl_defconfig`. At the end:

```bash
ls ~/br-ksl/images
```

```
-rw-r--r-- 1 user  user        744 Dec 10 09:43 boot.scr
-rw-r--r-- 1 user  user   16777216 Dec 10 09:43 boot.vfat
-rwxr-xr-x 1 user  user      14462 Dec 10 09:16 ksl-vexpress.dtb
-rw-r--r-- 1 user  user   67108864 Dec 10 09:43 rootfs.ext2
lrwxrwxrwx 1 user  user         11 Dec 10 09:43 rootfs.ext4 -> rootfs.ext2
-rw-r--r-- 1 user  user  134217728 Dec 10 09:51 sdcard.img
-rwxr-xr-x 1 user  user    5309896 Dec 10 09:43 u-boot
-rwxr-xr-x 1 user  user     610528 Dec 10 09:43 u-boot.bin
-rw-r--r-- 1 user  user    6317912 Dec 10 09:16 zImage
```

**What just happened:** Buildroot read `ksl_defconfig` and, in order:

1. downloaded a ready-made **ARM cross-compiler** (Bootlin toolchain): a gcc
   that runs on your PC and makes ARM programs;
2. built **BusyBox** (`ls`, `sh`, `mount`... in one small binary) and the
   rest of the root filesystem, then packed it as `rootfs.ext4`;
3. built **Linux 6.18** for the `vexpress` board plus our options from
   `board/linux.fragment` (serdev, LED class, dynamic debug), giving `zImage`;
4. compiled our **device tree** `board/dts/ksl-vexpress.dts` into
   `ksl-vexpress.dtb`;
5. built **U-Boot** for `vexpress_ca9x4`, with our boot command from
   `board/uboot.fragment`;
6. built **our packages**: the kernel modules in `kernel/` and `sensorview`;
7. ran `board/post-image.sh`: it turned `board/boot.cmd` into `boot.scr`
   and laid out `sdcard.img` with `board/genimage.cfg` (partition 1: FAT
   with the kernel, DTB and script; partition 2: the root filesystem).

To change kernel options interactively: `make -C ~/br-ksl linux-menuconfig`.
For Buildroot options: `make -C ~/br-ksl menuconfig`.

### 2.3 First boot: straight into the kernel

Open **two terminals**. In terminal 1, start the pretend ESP32:

```bash
cd ~/kernel-sensor-lab
make tools
tools/bin/fake_esp32 --socket /tmp/ksl.sock
```

In terminal 2, start the board:

```bash
cd ~/kernel-sensor-lab
board/start-qemu.sh --direct
```

Selected lines (the full log is in `docs/captures/boot_direct.txt`):

```
Booting Linux on physical CPU 0x0
OF: fdt: Machine model: Kernel Sensor Lab (vexpress-a9 + ESP32 on UART1)
Kernel command line: console=ttyAMA0,115200 root=/dev/mmcblk0p2 rootwait
10009000.serial: ttyAMA0 at MMIO 0x10009000 (irq = 38, base_baud = 0) is a PL011 rev1
mmcblk0: mmc0:4567 QEMU! 128 MiB
1000a000.serial: ttyAMA1 at MMIO 0x1000a000 (irq = 39, base_baud = 0) is a PL011 rev1
serial serial0: tty port ttyAMA1 registered
 mmcblk0: p1 p2
VFS: Mounted root (ext4 filesystem) readonly on device 179:2.
Run /sbin/init as init process
Starting syslogd: OK
ksl: autoload off (touch /etc/ksl-autoload to enable)
Kernel Sensor Lab
ksl login: root
  Kernel Sensor Lab - you are on an emulated ARM board.
```

Log in as **root** (no password).

**Reading the boot log, top to bottom:**

| You see | What is happening |
|---|---|
| `Booting Linux on physical CPU 0x0` | The kernel starts. QEMU loaded it into RAM itself (`--direct`). |
| `OF: fdt: Machine model: Kernel Sensor Lab ...` | The kernel read **our device tree** (the `model` string from `ksl-vexpress.dts`). |
| `Kernel command line: console=ttyAMA0,115200 root=/dev/mmcblk0p2 rootwait` | Settings passed to the kernel: where to print, where the root filesystem is. |
| `Serial: AMBA PL011 UART driver` / `ttyAMA0 ... is a PL011` | Drivers find the hardware the device tree describes. |
| `mmc0: new SD card` / `mmcblk0: p1 p2` | The SD card and its two partitions. |
| `EXT4-fs (mmcblk0p2): mounted` / `VFS: Mounted root` | Partition 2 becomes `/`. |
| `Run /sbin/init as init process` | The kernel's job is done. User space begins. |
| `Starting syslogd ... ksl: autoload off ...` | BusyBox init runs `/etc/init.d/S*` scripts. |
| `login:` | A getty on ttyAMA0, which is your terminal. |

### 2.4 Tour the system

```bash
uname -a                 # ARM kernel, version, build date
cat /proc/cpuinfo        # an emulated Cortex-A9
cat /proc/meminfo | head -3
ls /dev                  # device files: ttyAMA0, mmcblk0, ...
ls /sys/bus              # buses the kernel knows: platform, amba, serial, ...
dmesg | less             # the whole boot log (q quits)
cat /proc/device-tree/model; echo
ls /dev/ttyAMA*          # ttyAMA0, 2, 3 - but no ttyAMA1! Stage 4 explains why
```

```
# uname -a
Linux ksl 6.18.7 #1 SMP Thu Dec 10 09:15:17 UTC 2026 armv7l GNU/Linux
# grep -m2 -E 'model name|Hardware' /proc/cpuinfo
model name	: ARMv7 Processor rev 0 (v7l)
Hardware	: ARM-Versatile Express
# head -3 /proc/meminfo
MemTotal:         245092 kB
MemFree:          229828 kB
MemAvailable:     228608 kB
# ls /sys/bus
ac97          dp-aux        mdio_bus      scsi          usb
amba          event_source  mmc           sdio          virtio
clockevents   faux          mmc_rpmb      serial        workqueue
clocksource   gpio          nvmem         serial-base
container     hid           nvmem-layout  serio
cpu           i2c           platform      soc
# cat /proc/device-tree/model; echo
Kernel Sensor Lab (vexpress-a9 + ESP32 on UART1)
# ls /dev/ttyAMA*
/dev/ttyAMA0  /dev/ttyAMA2  /dev/ttyAMA3
# ls --color=never /sys/bus/serial/devices/
serial0    serial0-0
```

Quit QEMU with **Ctrl-A then X** (or type `poweroff`).

---

## Stage 3 - The bootloader (U-Boot)

**Goal:** see what happens before Linux. Boot by hand, then by script.

On a real board, the bootloader lives in flash. It sets up the hardware just
enough to load Linux from storage, then jumps to it.

### 3.1 Stop at the U-Boot prompt

```bash
board/start-qemu.sh          # (fake_esp32 still running in terminal 1)
```

When you see `Hit any key to stop autoboot: 3`, press a key. You get the
`=>` prompt:

```
start-qemu.sh: booting (uboot), UART1 -> unix:/tmp/ksl.sock   [quit: Ctrl-A X]

U-Boot 2026.01 (Dec 10 2026 - 09:42:50 +0000)

DRAM:  256 MiB
Core:  23 devices, 11 uclasses, devicetree: embed
Flash: 128 MiB
MMC:   mmci@5000: 0
Loading Environment from Flash... *** Warning - bad CRC, using default environment

In:    uart@9000
Out:   uart@9000
Err:   uart@9000
Net:   smc911x: Invalid chip endian 0x00000000
No ethernet found.

Hit any key to stop autoboot:  3 Hit any key to stop autoboot: 0
```

### 3.2 Look around

```
=> help                     all commands
=> bdinfo                   RAM size and where things are
=> printenv                 the environment: variables U-Boot uses
=> mmc info                 the SD card
=> mmc part                 its partitions
=> ls mmc 0:1               files on partition 1 (FAT)
```

```
=> bdinfo
...
relocaddr   = 0x6ff5e000     (U-Boot copied itself to the top of RAM)
...
=> printenv kernel_addr_r fdt_addr_r scriptaddr bootcmd
kernel_addr_r=0x60100000
fdt_addr_r=0x60000000
## Error: "scriptaddr" not defined
bootcmd=echo KSL: running boot.scr from the SD card; setenv scriptaddr 0x62000000; load mmc 0:1 ${scriptaddr} boot.scr && source ${scriptaddr}
=> mmc info
Device: mmci@5000
Manufacturer ID: aa
OEM: 5859
Name: QEMU!
Bus Speed: 12000000
Mode: MMC legacy
Rd Block Len: 512
SD version 2.0
High Capacity: No
Capacity: 128 MiB
Bus Width: 1-bit
Erase Group Size: 512 Bytes
=> mmc part

Partition Map for mmc device 0  --   Partition Type: DOS

Part	Start Sector	Num Sectors	UUID		Type
  1	1         	32768     	00000000-01	0c Boot
  2	32769     	131072    	00000000-02	83
=> ls mmc 0:1
  6317912   zImage
    14462   ksl-vexpress.dtb
      744   boot.scr

3 file(s), 0 dir(s)

```

### 3.3 Boot Linux by hand

These are exactly the commands in `board/boot.cmd`:

```
=> load mmc 0:1 ${kernel_addr_r} zImage
=> load mmc 0:1 ${fdt_addr_r} ksl-vexpress.dtb
=> setenv bootargs "console=ttyAMA0,115200 root=/dev/mmcblk0p2 rootwait"
=> bootz ${kernel_addr_r} - ${fdt_addr_r}
```

```
=> load mmc 0:1 ${kernel_addr_r} zImage
6317912 bytes read in 4109 ms (1.5 MiB/s)
=> load mmc 0:1 ${fdt_addr_r} ksl-vexpress.dtb
14462 bytes read in 19 ms (743.2 KiB/s)
=> setenv bootargs "console=ttyAMA0,115200 root=/dev/mmcblk0p2 rootwait"
=> bootz ${kernel_addr_r} - ${fdt_addr_r}
Kernel image @ 0x60100000 [ 0x000000 - 0x606758 ]
## Flattened Device Tree blob at 60000000
   Booting using the fdt blob at 0x60000000
Working FDT set to 60000000
   Loading Device Tree to 6eb0d000, end 6eb1387d ... OK
Working FDT set to 6eb0d000

Starting kernel ...

Booting Linux on physical CPU 0x0
...
```

**What just happened:** `load` copied files from the SD card into RAM at the
addresses held in the variables. `bootargs` becomes the kernel command line.
`bootz` jumps to the kernel and gives it the address of the device tree. The
`-` means "no initial RAM disk".

### 3.4 The boot script

Restart QEMU and don't press a key. U-Boot runs its built-in `bootcmd`
(from `board/uboot.fragment`):

```
setenv scriptaddr 0x62000000; load mmc 0:1 ${scriptaddr} boot.scr && source ${scriptaddr}
```

Notice `## Error: "scriptaddr" not defined` in the `printenv` output above:
this board's default environment has no address for scripts, so our
`bootcmd` picks one (0x62000000, far above the kernel and device tree).
You'll see:

```
KSL: running boot.scr from the SD card
744 bytes read in 10 ms (72.3 KiB/s)
## Executing script at 62000000
KSL: loading zImage and ksl-vexpress.dtb from mmc 0:1
6317912 bytes read in 5549 ms (1.1 MiB/s)
14462 bytes read in 22 ms (641.6 KiB/s)
Kernel image @ 0x60100000 [ 0x000000 - 0x606758 ]
## Flattened Device Tree blob at 60000000
   Booting using the fdt blob at 0x60000000
```

`boot.scr` is `board/boot.cmd` wrapped with a header by `mkimage` (in
`post-image.sh`). Edit `boot.cmd` (for example, add `echo Hello from my
script`), then run:

```bash
make board               # quick: only post-image.sh reruns
board/start-qemu.sh
```

You'll see your message before the kernel starts.

**Why built in?** A real board saves the U-Boot environment in flash. QEMU
forgets everything at power-off, so our `bootcmd` is compiled into U-Boot.

---

## Stage 4 - The device tree

**Goal:** understand how Linux learns what hardware exists, and change it.

ARM boards can't tell the kernel "I have a UART at address X". Something has
to describe it. That something is the **device tree**. Open
`board/dts/ksl-vexpress.dts`: it includes the kernel's description of the
real board and adds one node:

```dts
&v2m_serial1 {
	esp32-sensor {
		compatible = "ksl,esp32-sensor";
		poll-interval-ms = <2000>;
	};
};
```

This says: "on UART1 sits a device of type `ksl,esp32-sensor`". A driver
that declares this compatible string gets the device.

### 4.1 Find it on the running board

```bash
find /proc/device-tree/ -name 'esp32-sensor'     # the trailing / matters: it's a symlink
D=$(find /proc/device-tree/ -name esp32-sensor)
cat $D/compatible; echo
hexdump -C $D/poll-interval-ms                  # 0x000007d0 = 2000, stored big-endian
ls /sys/bus/serial/devices/
```

```
# find /proc/device-tree/ -name 'esp32-sensor'
/proc/device-tree/bus@40000000/motherboard-bus@40000000/iofpga@7,00000000/serial@a000/esp32-sensor
# D=$(find /proc/device-tree/ -name esp32-sensor); cat $D/compatible; echo
ksl,esp32-sensor
# hexdump -C $D/poll-interval-ms
00000000  00 00 07 d0                                       |....|
00000004
# ls /sys/bus/serial/devices/
serial0    serial0-0
```

### 4.2 Why `/dev/ttyAMA1` is missing

UART1 has a child node, so the kernel's **serdev** bus keeps the port for a
driver instead of creating a terminal (`/dev/ttyAMA1`) for programs. That is
exactly what you want for a sensor chip. To watch the raw serial lines,
use `picocom` on the Dell with QEMU stopped (stage 1.5), or the driver's debug
messages (stage 6.4).

### 4.3 Exercise: change a property

Edit `board/dts/ksl-vexpress.dts` and set `poll-interval-ms = <1000>;`, then:

```bash
make -C ~/br-ksl linux-rebuild all      # rebuilds the DTB and the SD image
```

Boot the board, load the driver (stage 6) and check `dmesg | grep esp32`. It
now says `every 1000 ms`, and `fake_esp32` prints `INT 1000`. Set it back to
2000 afterwards.

### 4.4 Exercise: disable the device

Add `status = "disabled";` to the node and rebuild. After boot,
`ls /sys/bus/serial/devices/` is empty, `modprobe esp32_sensor` binds to
nothing, and `/dev/ttyAMA1` is back, because the UART is an ordinary terminal
again. Remove the line and rebuild.

---

## Stage 5 - Your first kernel modules

**Goal:** write code that runs **inside** the kernel.

A module is kernel code you can load and unload while the system runs.
Buildroot compiled ours (`kernel/*`) against the board's kernel and installed
them in `/lib/modules/`. The kernel has no `printf`: `pr_info()` writes to
the kernel log, which you read with `dmesg`.

> Kernel code runs with full power. A bug can crash the whole system. That's
> why we only ever load our modules inside QEMU: a crash there costs one
> reboot of an emulated board.

### 5.1 Hello, kernel (`kernel/01_hello/hello.c`)

```bash
modinfo hello
modprobe hello
dmesg | tail -n 1
lsmod
rmmod hello
dmesg | tail -n 1
```

```
# modinfo hello
filename:       /lib/modules/6.18.7/updates/hello.ko
author:         Kernel Sensor Lab
description:    Hello world: the smallest possible kernel module
license:        GPL
depends:
vermagic:       6.18.7 SMP mod_unload ARMv7 p2v8
# modprobe hello
hello: loading out-of-tree module taints kernel.
ksl_hello: hello, kernel!
# dmesg | tail -n 1
ksl_hello: hello, kernel!
# lsmod
Module                  Size  Used by    Tainted: G
hello                  12288  0
# rmmod hello
ksl_hello: goodbye
# dmesg | tail -n 1
ksl_hello: goodbye
```

### 5.2 Module parameters (`kernel/02_params/params.c`)

```bash
modprobe params name=dell count=2
dmesg | tail -n 2
cat /sys/module/params/parameters/name
rmmod params
modprobe params count=99          # refused: the module checks its input
```

```
# modprobe params name=dell count=2
ksl_params: hello dell
ksl_params: hello dell
# cat /sys/module/params/parameters/name
dell
# rmmod params
ksl_params: bye dell
# modprobe params count=99
ksl_params: count=99 is out of range 1..10
modprobe: can't load module params (updates/params.ko): Invalid argument
```

### 5.3 A character device (`kernel/03_chardev/ksl_chardev.c`)

"Everything is a file". This module creates `/dev/ksl_hello`:

```bash
modprobe ksl_chardev
ls -l /dev/ksl_hello
echo "hi from user space" > /dev/ksl_hello
cat /dev/ksl_hello
rmmod ksl_chardev
```

```
# modprobe ksl_chardev
# ls -l /dev/ksl_hello
crw-rw-rw-    1 root     root       10, 258 Dec 10 09:50 /dev/ksl_hello
# echo 'hi from user space' > /dev/ksl_hello
# cat /dev/ksl_hello
hi from user space
# rmmod ksl_chardev
```

**What just happened:** `echo` called `write()`, which ran `ksl_write()` in the
kernel. That function copied your bytes with `copy_from_user()`; never touch a
user pointer directly. `cat` called `read()`, which ran `ksl_read()`. A mutex
keeps two programs from using the buffer at once.

---

## Stage 6 - The ESP32 driver

**Goal:** a real driver: serial device, sysfs files, error handling.

`kernel/esp32_sensor/esp32_sensor_main.c` is a **serdev driver**:

- **probe:** runs when the kernel finds a device-tree node with
  `compatible = "ksl,esp32-sensor"`. It opens UART1, sets 115200 baud,
  registers the LED, and sends the report interval from the device tree.
- **receive:** `esp32_receive_buf()` gets the raw bytes. The shared
  `ksl_line_feed()` / `ksl_parse()` turn them into readings. Damaged lines
  increase `errors`. Boot noise (no `$`) is ignored.
- **sysfs:** `temperature`, `humidity`, `light`, `motion`, `seq`,
  `last_update_ms`, `errors`, `fw_version`, read like files. (`fw_version`
  stays `0` until the ESP32 says `$HELLO` while the driver is loaded, e.g.
  after you press its EN button.)
- **commands:** `$LED` / `$INT` must be confirmed with `$ACK`, retried 3 times
  after 500 ms. If the ESP32 says `$HELLO` (it rebooted), every setting is
  sent again.
- **remove:** undoes everything in reverse order.

### 6.1 With the pretend ESP32

Terminal 1:

```bash
tools/bin/fake_esp32 --socket /tmp/ksl.sock
```

Terminal 2: run `board/start-qemu.sh`, log in, then:

```bash
modprobe esp32_sensor
dmesg | tail -n 3
cd /sys/bus/serial/devices/serial0-0
ls
cat temperature humidity light motion seq
```

```
# modprobe esp32_sensor
esp32_sensor serial0-0: ESP32 sensor ready, asking for a reading every 2000 ms
# cd /sys/bus/serial/devices/serial0-0
# ls
driver          last_update_ms  motion          subsystem
errors          leds            of_node         temperature
fw_version      light           power           uevent
humidity        modalias        seq
# cat temperature humidity light motion seq
23430
44070
77
0
10
```

Other kernel messages (for example `drm-clcd-pl111 ... initializing`) may
appear between your commands. The console shows every kernel message, and
the display driver retries its probe whenever any driver binds. They're
harmless.

Terminal 1 shows the driver's command arriving:

```
fake_esp32: waiting for the board on /tmp/ksl.sock (interval 2000 ms)
board connected
INT 2000
LED OFF
LED ON
...
```

Values are in **milli-units**: `24600` means 24.600 °C. That's the kernel
convention, because the kernel avoids floating point.

### 6.2 Watch it change, and see errors counted

```bash
watch -n 1 cat seq temperature light errors     # Ctrl-C to stop
```

Restart the fake so that it damages some lines on purpose:

```bash
tools/bin/fake_esp32 --socket /tmp/ksl.sock --bad-every 3 --junk-every 5
```

Restart QEMU, load the driver, and watch `errors` rise while readings keep
coming. The junk lines (no `$`) are not counted.

### 6.3 No DHT22?

```bash
tools/bin/fake_esp32 --socket /tmp/ksl.sock --no-dht
```

`cat temperature` now prints `cat: read error: No data available`. The driver
returns `-ENODATA`, the honest answer, instead of a made-up number.

### 6.4 Debug messages (dynamic debug)

The driver has `dev_dbg()` lines that are off by default. Switch them on:

```bash
echo 'module esp32_sensor +p' > /sys/kernel/debug/dynamic_debug/control
dmesg -w            # every reading and ACK appears; Ctrl-C to stop
echo 'module esp32_sensor -p' > /sys/kernel/debug/dynamic_debug/control
```

(If `/sys/kernel/debug` is empty: `mount -t debugfs none /sys/kernel/debug`.)

### 6.5 Unload

```bash
cd /
rmmod esp32_sensor
dmesg | tail -n 1
```

### 6.6 With the real ESP32 (needs the ESP32)

Flash `03_sensor_link` (stage 1.5), close picocom, then **instead of**
`fake_esp32`:

```bash
board/start-qemu.sh --esp32 /dev/ttyUSB0
```

Load the driver as in 6.1. Breathe on the DHT22 and watch `humidity` rise.
Wave at the PIR and watch `motion` go to 1. Cover the LDR and watch `light`
fall.

---

## Stage 7 - Control the ESP32 LED from Linux

**Goal:** use a kernel subsystem: the LED class.

The driver registered `esp32:blue` with the LED subsystem, so it behaves like
any LED on any Linux board:

```bash
cd /sys/class/leds/esp32:blue
echo 1 > brightness          # fake_esp32 prints: LED ON   (real: the blue LED lights)
echo 0 > brightness
cat trigger                  # [none] heartbeat timer ...
echo heartbeat > trigger     # blinks like a heartbeat, driven by the kernel
echo timer > trigger
echo 100 > delay_on; echo 900 > delay_off
echo none > trigger
```

```
# cd /sys/class/leds/esp32:blue
# echo 1 > brightness
# echo 0 > brightness
# cat trigger
[none] kbd-scrolllock kbd-numlock kbd-capslock kbd-kanalock kbd-shiftlock kbd-altgrlock kbd-ctrllock kbd-altlock kbd-shiftllock kbd-shiftrlock kbd-ctrlllock kbd-ctrlrlock timer heartbeat cpu cpu0 cpu1 cpu2 cpu3 mmc0
# echo heartbeat > trigger; sleep 3; echo none > trigger

(fake_esp32 meanwhile prints: LED ON, LED OFF, then LED ON / LED OFF
in a heartbeat rhythm)
```

**What just happened:** triggers are kernel code that sets an LED's
brightness, often from a timer. Our `brightness_set_blocking` callback only
records the wanted state and wakes the command worker, which sends `$LED`
and waits for `$ACK`. If a trigger changes the LED faster than the serial
line can follow, the driver simply sends the newest state.

---

## Stage 8 - Load at boot + sensorview

### 8.1 Autoload

`/etc/init.d/S40ksl` runs at every boot. It loads the driver only if a flag
file exists:

```bash
touch /etc/ksl-autoload
reboot
```

After logging in again:

```bash
lsmod | grep esp32
```

`rm /etc/ksl-autoload` turns it off again.

**How real systems do it:** the module carries a list of device-tree
compatibles it supports (`MODULE_DEVICE_TABLE(of, ...)`). When the kernel
sees a matching device it sends an event (`MODALIAS=of:N...Cksl,esp32-sensor`),
and udev/mdev runs `modprobe` for you. Our simple script makes the same step
visible.

### 8.2 sensorview

`userspace/sensorview.c` is an ordinary C program, cross-compiled by
Buildroot, that just reads the sysfs files:

```bash
sensorview --once
sensorview                  # one line per second, Ctrl-C to stop
```

```
# sensorview --once
seq=12 temp=23.69C hum=44.81% light=91% motion=0 age=490ms errors=0
# timeout 4 sensorview
seq=12 temp=23.69C hum=44.81% light=91% motion=0 age=600ms errors=0
seq=12 temp=23.69C hum=44.81% light=91% motion=0 age=1610ms errors=0
seq=13 temp=23.82C hum=45.18% light=98% motion=0 age=620ms errors=0
seq=13 temp=23.82C hum=45.18% light=98% motion=0 age=1620ms errors=0
Terminated
```

User space never talks to the UART. The driver owns the hardware, and programs
use files. That separation is the heart of how Linux handles devices.

---

## Stage 9 - How this maps to a real board, and what next

| Here (QEMU) | On a Raspberry Pi / BeagleBone |
|---|---|
| `start-qemu.sh` loads the SD image | You write `sdcard.img` to a real card: `sudo dd if=sdcard.img of=/dev/sdX bs=4M` |
| U-Boot `vexpress_ca9x4` | U-Boot for your board (BeagleBone), or the Pi's firmware + optional U-Boot |
| `ksl-vexpress.dts` includes `vexpress-v2p-ca9.dts` | Your DTS (or an overlay) includes the board's DTS and adds the ESP32 under a real UART |
| ESP32 via USB -> `/dev/ttyUSB0` -> QEMU UART1 | ESP32 TX/RX wired straight to the board's UART pins (3.3 V both sides, cross TX/RX, common GND) |
| `ksl_defconfig` | Start from Buildroot's `raspberrypi4_defconfig` / `beaglebone_defconfig` and add our packages |

The driver doesn't change at all. That's the point of the device tree.

**What next:**

- **Yocto:** the other big build system, which industry often uses for products.
- **I2C/SPI drivers:** write a driver for a sensor on an I2C bus (BME280,
  for example) using the same probe/sysfs ideas.
- **IIO:** expose the readings through the Industrial I/O subsystem
  (`/sys/bus/iio/devices/...`), so standard tools understand them.
- **Real hardware:** run this on a Raspberry Pi or BeagleBone with the ESP32 on
  real UART pins.

---

## Tests

| Command | What it checks | Needs |
|---|---|---|
| `make test` | protocol (128 checks), sensor maths, sensorview | gcc |
| `make coverage` | protocol line coverage ≥ 80 % | gcc, gcov |
| `make firmware` | all three ESP32 apps build | ESP-IDF loaded |
| `make qemu-test` | boots the board with `fake_esp32` and runs every in-board check | `make board` done, expect |

`make qemu-test` boots a **copy** of `sdcard.img` once per group:

| Group | fake_esp32 options | Checks |
|---|---|---|
| `main` | lines every 500 ms, some damaged, some junk | modules 01-03, driver binds, values change and are in range, errors counted, LED on/off/heartbeat, LED flood, rmmod/modprobe again, no kernel warnings |
| `nodht` | `--no-dht` | temperature/humidity give "No data available", light still works |
| `retry` | `--drop-cmds 2` | the first two commands are lost, the third arrives: applied exactly once, no error counted |
| `rehello` | `--rehello-after 3` | the "ESP32 reset" is noticed and the settings are sent again |
| `killed` | fake killed mid-run | age keeps growing, LED write doesn't hang, rmmod clean |
| `autoload` | (none) | `/etc/ksl-autoload` + reboot loads the driver, `sensorview --once` works |

Run a single group with `make qemu-test QEMU_GROUPS=retry`.

```
=================== group: main ===================
   ok   uboot_banner
   ok   boot_to_login
   ok   device_tree_node
   ok   no_ttyAMA1
   ok   modules_hello
   ...
   group main: all checks passed
   group nodht: all checks passed
   group retry: all checks passed
   group rehello: all checks passed
   group killed: all checks passed
   group autoload: all checks passed
ALL QEMU TESTS PASSED
```

CI (`.github/workflows/ci.yml`) runs `make test`, `make coverage`,
`make tools` and builds the three firmware apps in Espressif's Docker image.
It doesn't run the Buildroot build or the QEMU tests: one board build takes
30-90 minutes and several GB.

---

## Troubleshooting

| Problem | Fix |
|---|---|
| `make board`: `Your PATH contains spaces, TABs, and/or newline` | Typical in WSL, where Windows adds its PATH. Run `export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin` first. |
| `make board`: `You seem to have the current working directory in your LD_LIBRARY_PATH` | `unset LD_LIBRARY_PATH` |
| `make board` stops with a download error | Network hiccup. Just run `make board` again: it continues where it stopped. |
| `start-qemu.sh: no fake ESP32 listening on /tmp/ksl.sock` | Start `tools/bin/fake_esp32 --socket /tmp/ksl.sock` first, in another terminal. |
| QEMU starts but shows nothing | Wait. U-Boot counts down 3 s, then the kernel takes a few seconds. Quit with Ctrl-A X. |
| Can't quit QEMU | **Ctrl-A**, release, then **X**. Or type `poweroff` on the board. |
| `modprobe: module esp32_sensor not found` | The image is older than the module. Run `make board` again. |
| `cat temperature`: `No data available` | No reading yet (wait 2 s), or the ESP32 sends `NA` (DHT22 wiring, see HARDWARE_GUIDE). |
| `errors` rises with the real ESP32 | Something else is printing on UART0. Check that `03_sensor_link` is flashed (not `02_sensors_print`, which logs). |
| Anything about `/dev/ttyUSB0` | [HARDWARE_GUIDE.md section 7](HARDWARE_GUIDE.md#7-troubleshooting) |

---

## Learning log

Copy this into your notes and fill it in as you go. Writing it down is how it
sticks.

```
Stage __  Date ____
What I did:
What I saw (one line of output that surprised me):
What it means:
What broke and how I fixed it:
One question I still have:
```

---

## Where this came from

- `docs/DESIGN.md`: what was chosen and why.
- `docs/PLAN.md`: the task-by-task build plan with its tests.
- `docs/captures/`: real output from the build lab (Ubuntu 24.04), which this
  README's examples come from.

Versions used: Buildroot 2026.02.x, Linux 6.18.7, U-Boot 2026.01,
ESP-IDF v5.4.4, Bootlin ARMv7 glibc stable toolchain, QEMU from Ubuntu 24.04.

License: MIT (see `LICENSE`). Kernel modules are GPL-2.0, as the kernel requires.
