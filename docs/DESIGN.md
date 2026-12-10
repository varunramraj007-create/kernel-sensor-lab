# Kernel Sensor Lab - Design

Status: draft for approval (2026-12-10)

## 1. Intent and why

The learner finished project1 (`D:\Linux\project1\smart-room-monitor`):
bare-metal Blue Pill -> serial cable -> a C program on Ubuntu -> systemd ->
the same program inside a Buildroot image in QEMU. In that project Linux was
only *a place to run a program*.

They now want to learn **how embedded Linux itself works**, beginner friendly,
with every step written down. They rejected a second "sensor -> daemon"
project because it felt too similar to project1.

This project builds an **emulated ARM board** and follows its whole life:
**bootloader (U-Boot) -> Linux kernel -> device tree -> the learner's own
kernel driver**. A real **ESP32** plugged into the Dell plays the part of a
"sensor chip" wired to the board's serial port. The driver makes the ESP32's
readings appear as normal Linux files, and makes the ESP32's LED a normal
Linux LED, the way real hardware is supported in embedded Linux.

```
 Dell (Ubuntu, CLI only)
 +--------------------------------------------------------------------+
 |  QEMU: emulated ARM board (vexpress-a9)                            |
 |  +--------------------------------------------------------------+  |
 |  | U-Boot -> Linux kernel -> device tree says:                  |  |
 |  |   "UART1 has an esp32-sensor attached"                       |  |
 |  |   -> kernel loads YOUR driver (esp32_sensor.ko)              |  |
 |  |   -> /sys/.../temperature, humidity, light, motion           |  |
 |  |   -> /sys/class/leds/esp32:blue/brightness                   |  |
 |  |  UART0 = console (your terminal)   UART1 = ESP32 link        |  |
 |  +---------------------------------------------|----------------+  |
 |                         QEMU -serial /dev/ttyUSB0                  |
 +-----------------------------------------------|--------------------+
                                     USB cable   |
                              [ESP32 DevKit V1] <- DHT22, PIR, LDR
                               sends readings, obeys LED commands
```

## 2. Goals

1. Understand and *see* each layer of an embedded Linux system:
   bootloader, kernel, device tree, root filesystem, init, kernel modules,
   sysfs, `/dev`, `/proc`.
2. Write kernel code step by step: hello-world module -> module parameters ->
   character device -> a real device-tree-bound driver for the ESP32.
3. Two-way: reading sensors through the kernel, and controlling the ESP32's
   LED through the standard Linux LED subsystem (including kernel LED
   triggers such as `heartbeat`).
4. ESP32 firmware in C with ESP-IDF and FreeRTOS (new board, new toolchain).
5. Everything works from the **Dell's terminal only**.
6. Everything kernel-side can be developed and tested **without the ESP32**
   (a fake ESP32 program on the Dell connected to QEMU's serial port).
7. Kernel crashes can never harm the Dell: all kernel code runs in QEMU.
8. Two documents a beginner can follow start to finish:
   - `README.md`: every step and command in order, with what you should see,
     what just happened and why, and fixes for common problems.
   - `HARDWARE_GUIDE.md`: components, wiring, how each part works, flashing.

## 3. Non-goals

- Wi-Fi, MQTT, databases, web or GUI (that was the dropped design).
- Running on a real Linux board (Raspberry Pi etc.). The README ends with a
  "how this maps to a real board" section only.
- Loading modules into the Dell's own Ubuntu kernel (Secure Boot signing
  issues, and a crash would take down the Dell).
- Upstream-quality driver submission (but code follows kernel style).
- Yocto (mentioned as a next step).

## 4. Anti-goals (failure even if it technically works)

- Any step needing a GUI, Windows-only tool, or Arduino IDE.
- A step that can hang or damage the Dell.
- Magic commands with no explanation of what they do and why.
- A step that fails and leaves a beginner with no troubleshooting entry.
- Feeling like project1 again: the learning focus is the kernel and boot,
  not another user-space daemon.

## 5. Constraints

- **Two machines.** Code is written on a Windows laptop (Lenovo). It is built,
  flashed and run on a Dell with **Ubuntu (target 24.04 x86_64), CLI only**.
  Files move via **GitHub** (push from Lenovo, `git pull` on Dell); `scp` / USB
  stick as fallback in the README. Repo assumed public: no secrets anywhere.
- **Hardware:** ESP32 DevKit V1 (30-pin DOIT style; CP2102 or CH340 USB chip,
  both supported by Ubuntu), plus project1 parts: DHT22, PIR (HC-SR501),
  LDR + 10 kΩ, breadboard, jumpers, micro-USB **data** cable. Nothing to buy.
- **Disk on the Dell:** ESP-IDF ~3 GB, Buildroot build ~10-15 GB.
- **Buildroot** already cloned at `~/buildroot` from project1. This project
  uses a separate output dir (`O=~/br-ksl`) so project1's build is untouched.
- The learner is in the `dialout` group already (project1), so QEMU can open
  `/dev/ttyUSB0`.

## 6. Approaches considered

1. **Own embedded Linux in QEMU + kernel driver, ESP32 as the device**
   (chosen). Only option that shows how embedded Linux works inside, uses
   hardware the learner owns, and is crash-safe for the Dell.
2. **ESP32 Bluetooth LE sensor + Linux BlueZ/D-Bus.** Easier, new wireless
   tech, but Linux stays "a place to run a program". Rejected.
3. **CAN bus network with Blue Pills + SocketCAN.** Industry-relevant, but
   needs parts to buy and teaches less about Linux internals. Rejected.
4. (Earlier design) **ESP32 Wi-Fi + MQTT hub.** Dropped by the learner as too
   similar to project1.

The learner picked approach 1.

## 7. Decisions

### 7.1 Repository layout

`D:\Linux\project2\kernel-sensor-lab\` (its own git repo):

```
kernel-sensor-lab/
  README.md                  step-by-step journey (stages below)
  HARDWARE_GUIDE.md          components, wiring, how they work, flashing
  Makefile                   make test (host tests), helpers
  docs/DESIGN.md             this file
  protocol/                  ksl_proto.c/.h: shared, pure-C line protocol
  firmware/                  ESP-IDF projects
    components/              dht22, sensors, link (uses protocol/)
    apps/01_blink/
    apps/02_sensors_print/
    apps/03_sensor_link/     final firmware
  kernel/
    01_hello/                hello-world module
    02_params/               module parameters
    03_chardev/              /dev/ksl_hello misc character device
    esp32_sensor/            the real driver (serdev + sysfs + LED class)
  board/                     Buildroot external tree
    configs/ksl_defconfig
    linux.fragment           kernel config additions
    dts/ksl-vexpress.dts     device tree with the ESP32 node
    uboot/                   U-Boot boot script
    rootfs-overlay/          init script, helper scripts
    package/                 kernel module packages, sensorview app
    start-qemu.sh            launches QEMU with the right serial wiring
  userspace/sensorview.c     small app that reads the driver's sysfs files
  tools/fake_esp32.c         pretends to be the ESP32 (no hardware needed)
  tests/                     host unit tests, QEMU boot test script
  .github/workflows/ci.yml
```

### 7.2 The board

- QEMU machine **`vexpress-a9`** (same as project1's Buildroot default).
  It has four PL011 UARTs: **UART0 = console** (the learner's terminal),
  **UART1 = link to the ESP32** (or to `fake_esp32`).
- QEMU wiring: `-serial mon:stdio -serial /dev/ttyUSB0` for real hardware,
  `-serial mon:stdio -serial unix:/tmp/ksl.sock,server,nowait` (or a pty) for
  the fake. `start-qemu.sh` chooses with a flag (`--esp32` / `--fake`).
- Link speed **115200 8N1** on both sides (QEMU's host serial default).

### 7.3 Boot chain (each step visible to the learner)

- **Stage A, direct boot:** QEMU `-kernel zImage -dtb ...` like project1, to
  get a first working system quickly.
- **Stage B, U-Boot:** Buildroot also builds U-Boot (`vexpress_ca9x4`). QEMU
  starts U-Boot; the learner stops at the U-Boot prompt, explores (`help`,
  `mmc info`, `ls`), loads the kernel and device tree by hand and runs `bootz`.
  Then a `boot.scr` script automates it. The SD-card image gets a partition
  table so U-Boot can read the kernel and DTB from it (builder chooses the
  genimage layout).
- README explains each stage of boot output: U-Boot banner, kernel decompress,
  device tree, drivers probing, root mount, init, login.

### 7.4 Device tree

- `ksl-vexpress.dts` `#include`s the kernel's `vexpress-v2p-ca9.dts` and adds a
  child node under UART1:
  `esp32-sensor { compatible = "ksl,esp32-sensor"; poll-interval-ms = <2000>; };`
- Learner exercises: find the node in `/proc/device-tree`, change a property,
  rebuild, see the driver pick it up; disable the node (`status = "disabled"`)
  and see the driver not load.

### 7.5 Kernel config

`linux.fragment` adds: `SERIAL_DEV_BUS`, `SERIAL_DEV_CTRL_TTYPORT`,
`LEDS_CLASS`, `LEDS_TRIGGERS`, `LEDS_TRIGGER_HEARTBEAT`, `LEDS_TRIGGER_TIMER`,
`MODULE_UNLOAD`, `DYNAMIC_DEBUG`, `DEBUG_FS`. (`IIO` only if the optional
stage below is done.)

### 7.6 Kernel code, step by step (all built as out-of-tree modules via Buildroot's `kernel-module` infrastructure)

1. `01_hello`: `insmod`, `dmesg`, `lsmod`, `modinfo`, `rmmod`.
2. `02_params`: module parameters, `/sys/module/.../parameters`.
3. `03_chardev`: misc device `/dev/ksl_hello`; `echo` into it and `cat` it back.
4. `esp32_sensor`: the real driver:
   - A **serdev** driver matched by `compatible = "ksl,esp32-sensor"`.
   - Receives lines from the ESP32, checks them with the shared protocol
     parser, keeps the latest reading.
   - **sysfs attributes** on the device: `temperature` (milli-°C),
     `humidity` (milli-%), `light` (0-100), `motion` (0/1), `seq`,
     `last_update_ms`, `errors` (bad lines count). A missing/failed DHT22
     reading reads as an error (`-ENODATA`).
   - A **LED class device** `esp32:blue` (ESP32 onboard LED). Writing
     `brightness` sends an LED command to the ESP32, so kernel LED triggers
     (`heartbeat`, `timer`) make the ESP32's LED blink.
   - Device-tree property `poll-interval-ms` is sent to the ESP32 at probe
     time to set how often it reports.
   - Clean remove (unload, unplug), no leaks, rate-limited error logs,
     `dev_dbg` messages switchable with dynamic debug.
5. **Optional advanced stage:** expose temperature/humidity/light through the
   **IIO** subsystem (`/sys/bus/iio/devices/iio:device0/in_temp_input`) so
   standard tools work. Documented as optional.
- Auto-load: the driver module loads at boot from the init script
  (`modprobe esp32_sensor`); README explains how real systems do this with
  modalias + udev/mdev.

### 7.7 Line protocol (shared)

Human-readable, checksummed lines, so the learner can watch the link with
`picocom` and the driver can skip junk (ESP32 boot messages share the UART):

- ESP32 -> board: `$KSL,<seq>,<temp_centi_c|NA>,<hum_centi_pct|NA>,<light_pct>,<motion>*<XX>\n`
  e.g. `$KSL,12,2460,5830,72,1*41` (test vectors and README output must be
  generated by the code, never typed by hand)
- board -> ESP32: `$LED,<0|1>*<XX>\n`, `$INT,<ms>*<XX>\n`
- ESP32 replies to commands with `$ACK,<cmd>*<XX>\n`.
- `XX` = XOR of all characters between `$` and `*`, in hex (NMEA-style).
- Lines longer than 80 characters or with a bad checksum are dropped and counted.
- `protocol/ksl_proto.c` is pure C (no libc calls, fixed-width ints only), so
  the same file is compiled into the ESP32 firmware, the kernel driver and the
  host unit tests.

### 7.8 ESP32 firmware

- **ESP-IDF in C**, latest stable at build time, version pinned in README,
  installed on the Dell with Espressif's CLI script.
- Apps: `01_blink` (first flash), `02_sensors_print` (DHT22/PIR/LDR printed,
  two FreeRTOS tasks), `03_sensor_link` (final: sends `$KSL` lines on UART0,
  obeys `$LED` / `$INT`).
- In `03_sensor_link`, ESP-IDF log output on UART0 is turned off so only
  protocol lines go to the board; ROM boot messages may still appear at reset,
  which the protocol tolerates.
- Own small DHT22 driver (same protocol the learner wrote for STM32, new chip).
  Failed reads are retried and reported as `NA`.
- No Wi-Fi, no menuconfig settings needed.

### 7.9 Without hardware: `fake_esp32`

A small C program on the Dell that speaks the same protocol over QEMU's second
serial (socket or pty): sends changing realistic readings, obeys LED commands
(prints "LED ON/OFF"), and can inject bad lines to show the `errors` counter.

### 7.10 Inside the board: `sensorview`

A tiny C program in the image that reads the driver's sysfs files every second
and prints one line, showing how user space uses a kernel driver (no special
library, just files).

### 7.11 Tests

- Host unit tests (plain C, project1 style): protocol format/parse/checksum,
  junk and edge cases; firmware sensor maths.
- `tests/qemu_boot_test.sh`: builds nothing, boots the image headless with
  `fake_esp32`, logs in over the console, checks the driver loaded, sysfs
  values change, the LED command reaches the fake, and `rmmod` is clean.
- CI: host unit tests + firmware build (Espressif Docker image). The Buildroot
  build and QEMU test are run by hand on the Dell (too slow for CI);
  builder may add them to CI if caching makes it practical.

### 7.12 Documents

- **README.md**, stages, each step = goal, commands, expected output,
  "what just happened", common problems:
  0. Get the repo onto the Dell, install tools, check disk space.
  1. ESP32: install ESP-IDF, blink, read sensors, flash the link firmware,
     watch `$KSL` lines with `picocom`.
  2. Build your embedded Linux with Buildroot; boot it directly; tour
     `/proc`, `/sys`, `/dev`, `dmesg`, the boot log.
  3. The bootloader: U-Boot by hand, then a boot script.
  4. The device tree: read, change, rebuild, observe.
  5. First kernel modules: hello, params, character device.
  6. The ESP32 driver with `fake_esp32`, then with the real ESP32.
  7. Control the ESP32 LED from Linux, including LED triggers.
  8. Auto-load at boot + `sensorview`.
  9. Optional: IIO.
  10. How this maps to a real board (Raspberry Pi / BeagleBone), what next
      (Yocto, I2C/SPI drivers, real hardware), learning log to fill in.
- **HARDWARE_GUIDE.md**: parts list; DevKit V1 pin map (safe pins, boot
  strapping pins, input-only pins, ADC1 vs ADC2); wiring table + text diagram;
  how each part works (DHT22 timing, PIR, LDR divider + ADC, onboard LED,
  3.3 V vs 5 V); how the ESP32 links to the emulated board (USB-serial chip ->
  `/dev/ttyUSB0` -> QEMU UART1); flashing (`lsusb`, `dmesg`, `dialout`,
  BOOT/EN buttons, "Failed to connect" fixes, charge-only cables, closing
  QEMU/picocom before flashing because only one program can own the port).

### 7.13 Wiring

| Part | ESP32 pin | Notes |
|---|---|---|
| DHT22 data | GPIO4 | 3V3 power, 10 kΩ pull-up (often on the module) |
| PIR (HC-SR501) OUT | GPIO27 | powered from VIN (5 V); output is 3.3 V |
| LDR divider | GPIO34 (ADC1) | 3V3 - LDR - GPIO34 - 10 kΩ - GND |
| Onboard LED | GPIO2 | controlled from Linux through the driver |

### 7.14 Calls made after the builder check (author's calls, open to correction)

- **ESP32 resets when the port opens/closes** (DTR/RTS auto-reset circuit).
  The protocol must survive this:
  - On every boot the ESP32 sends `$HELLO,<fw_version>*XX`. When the driver
    sees `$HELLO` it re-sends its full config (`$INT`, current `$LED` state).
  - Commands are retried up to 3 times if no `$ACK` arrives within 500 ms;
    after that the driver logs a rate-limited warning and counts an error.
  - ESP-IDF second-stage bootloader log level is set to none in
    `03_sensor_link`, as well as the app log.
- **fake_esp32 connection:** `fake_esp32` is the socket *server* and is started
  first; QEMU connects as a client (`-serial unix:/tmp/ksl.sock`), so no early
  bytes are lost. The `$HELLO` resync covers any remaining race.
- **Baud rate:** QEMU's PL011 ignores the guest's baud setting; only the host
  tty (115200, set by QEMU) and the ESP32 matter. README says so.
- **No `/dev/ttyAMA1`** once the driver claims UART1. Link debugging is done on
  the Dell with `picocom` (QEMU stopped) or inside the board with dynamic
  debug (`dev_dbg`). README says so.
- **U-Boot automation:** QEMU has no persistent U-Boot environment, so the
  U-Boot build gets a compiled-in `bootcmd` (config fragment) that loads and
  runs `boot.scr` from the SD card. Stopping at the prompt and booting by hand
  remains the first U-Boot exercise.
- **LED class:** use `brightness_set_blocking` (or a workqueue) because
  triggers call into the driver from atomic/timer context. Comments explain
  why.
- **QEMU flags:** `-display none` (not `-nographic`, which conflicts with the
  explicit `-serial` options).
- **Troubleshooting entries to include:** `brltty` grabbing CH340/CP210x on
  Ubuntu 24.04 (remove it); ESP32 stuck in download mode after port open
  (press EN); `stty -F /dev/ttyUSB0 -hupcl`; port busy because QEMU or picocom
  still has it.
- **Repo remote:** README uses a placeholder `https://github.com/<you>/kernel-sensor-lab`.

## 8. Left to the builder

- Exact ESP-IDF, Buildroot branch and U-Boot versions (latest stable / LTS,
  pinned in README).
- DHT22 timing method on ESP32.
- genimage partition layout and U-Boot load addresses.
- Exact sysfs attribute group layout and driver-internal locking choices
  (must be correct; explain them in comments).
- Whether `fake_esp32` uses a unix socket or a pty.
- CI details.
