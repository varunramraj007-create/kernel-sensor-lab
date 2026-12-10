# Kernel Sensor Lab Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** An emulated ARM board (QEMU vexpress-a9) that boots through U-Boot, a custom device tree and the learner's own kernel driver, which talks to an ESP32 (or a fake) over UART1 and exposes sensor readings in sysfs and the ESP32 LED as a Linux LED; plus beginner docs.

**Architecture:** One shared pure-C line protocol (`protocol/`) is compiled into three places: ESP32 firmware (ESP-IDF), the kernel serdev driver, and host tools/tests. A Buildroot external tree (`board/`) builds kernel + DTS + U-Boot + modules + an SD image; `start-qemu.sh` wires QEMU UART1 to `/dev/ttyUSB0` or to `fake_esp32`'s unix socket. All kernel code runs only inside QEMU.

**Tech Stack:** C (C99 host/firmware, kernel C), ESP-IDF + FreeRTOS, Linux kernel (serdev, LED class, sysfs, optional IIO), Buildroot 2026.02.x LTS, U-Boot, QEMU `qemu-system-arm`, genimage, expect, GNU make, GitHub Actions.

**Spec:** `docs/DESIGN.md` (read it first; this plan argues from it).

## Global Constraints

- Learner's target: Dell, Ubuntu 24.04 x86_64, **CLI only**. Every documented command must work in a plain terminal. No GUI, no Windows-only tool, no Arduino.
- Verification lab: a **separate** WSL distro `ksl-lab` installed at `D:\WSL\ksl-lab`. Never install into, modify or move the existing `Ubuntu-24.04` distro. Nothing large on `C:` (23 GB free).
- Kernel modules are loaded **only inside QEMU**, never into the WSL or Dell kernel.
- Buildroot: clone at `~/buildroot` (branch `2026.02.x`), output dir `O=~/br-ksl` (never project1's output).
- Board: QEMU `vexpress-a9`; UART0 = console, UART1 = ESP32 link; link 115200 8N1.
- Device tree node: under UART1, `compatible = "ksl,esp32-sensor"`, `poll-interval-ms = <2000>` (valid range 500..60000).
- LED class name `esp32:blue`, max brightness 1. ESP32 onboard LED = GPIO2.
- Wiring: DHT22 GPIO4, PIR GPIO27, LDR GPIO34 (ADC1_CH6), LED GPIO2.
- Protocol: lines `$BODY*XX\n`, `XX` = uppercase hex XOR of chars between `$` and `*`; max line 80 chars; `$KSL,12,2460,5830,72,1*41` is the reference vector.
- Commands retried up to **3** attempts, **500 ms** ACK timeout. ESP32 sends `$HELLO,<fw>` on every boot; driver resends full config on HELLO.
- QEMU: `-display none`, never `-nographic`. fake_esp32 is the socket **server**, started first; QEMU is the client.
- No secrets in the repo; `.gitattributes` forces LF (`* text=auto eol=lf`).
- Host C: `-std=c99 -Wall -Wextra -Werror`. Kernel C: kernel style, `checkpatch.pl` clean (no ERRORs), `-Werror` via `ccflags-y`.
- Coverage of `protocol/ksl_proto.c` from host tests ≥ 80% lines.
- Docs: every README step = goal, commands, expected output (captured from real runs in the lab, never invented), "what just happened", common problems.
- Commits: local only, Conventional Commits (`feat:`, `test:`, `docs:`, `chore:`), ending with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Never push.

## Review Focus

1. **ESP32 unplugged / fake killed while the driver is loaded** -> no oops; `last_update_ms` keeps growing; `rmmod` clean. (Test: Task 6 QEMU check `fake_killed`.)
2. **Junk bursts without newlines** (ESP32 ROM boot output, 300+ bytes) followed by a valid line -> driver drops the junk, counts one error, parses the next valid line. (Tests: Task 1 `test_line_overflow_then_valid`; Task 5 QEMU check with `fake_esp32 --junk-every`.)
3. **LED trigger flooding** (`timer` trigger, `delay_on=1 delay_off=1`) -> no blocking of the trigger path, latest state wins, no WARN in dmesg, shell stays responsive. (Test: Task 6 QEMU check `led_flood`.)
4. **Reading sysfs when the DHT22 failed** (`NA`) or before any reading -> `cat` fails with "No data available", never prints a stale or zero value. (Tests: Task 1 `test_parse_na`; Task 5 QEMU check with `fake_esp32 --no-dht`.)
5. **CRLF line endings from Windows** in scripts/DTS/Makefiles -> everything still runs on Linux. (Test: Task 13 `git ls-files --eol | grep -c 'w/crlf'` prints 0, and the clean-clone run passes.)

---

## File Structure

| Path | Responsibility |
|---|---|
| `protocol/ksl_proto.h/.c` | Message types, format, parse, checksum, byte-by-byte line assembler. No libc; `__KERNEL__` switches headers. |
| `tests/test_util.h` | CHECK/RUN/TEST_SUMMARY (copy of project1's). |
| `tests/test_proto.c` | Protocol unit tests. |
| `tests/test_sensor_math.c` | Firmware pure-maths unit tests (DHT22 decode, light %). |
| `tests/test_sensorview.sh` | sensorview against a fake sysfs dir. |
| `tests/qemu_boot_test.sh` + `tests/qemu_boot_test.exp` | Boot image with fake, run all in-board checks. |
| `tools/fake_esp32.c` | Host fake device (unix socket server). |
| `userspace/sensorview.c` | In-board reader of the driver's sysfs files. |
| `kernel/01_hello`, `02_params`, `03_chardev` | Learning modules (one `.c` + `Kbuild` each). |
| `kernel/esp32_sensor/esp32_sensor_main.c` | Driver: probe/remove, receive, sysfs, LED, command sync. |
| `kernel/esp32_sensor/ksl_proto_kernel.c` | `#include "../../protocol/ksl_proto.c"` so Kbuild compiles the shared file. |
| `board/` | Buildroot external tree: `external.desc`, `Config.in`, `external.mk`, `configs/ksl_defconfig`, `linux.fragment`, `uboot.fragment`, `dts/ksl-vexpress.dts`, `genimage.cfg`, `boot.cmd`, `post-image.sh`, `rootfs-overlay/`, `package/ksl-modules/`, `package/sensorview/`. |
| `board/start-qemu.sh` | Launch QEMU: `--fake|--esp32`, `--uboot|--direct`. |
| `firmware/components/ksl_proto/` | ESP-IDF wrapper component for `protocol/`. |
| `firmware/components/dht22/` | `dht22_decode.c` (pure) + `dht22.c` (GPIO timing). |
| `firmware/components/sensors/` | `sensor_math.c` (pure) + `sensors.c` (ADC, PIR, DHT22). |
| `firmware/apps/01_blink`, `02_sensors_print`, `03_sensor_link` | ESP-IDF projects. |
| `Makefile` | `test`, `coverage`, `tools`, `firmware`, `board`, `qemu-test`, `clean`. |
| `.github/workflows/ci.yml` | Host tests + firmware builds. |
| `README.md`, `HARDWARE_GUIDE.md` | Learner docs. |

---

### Task 0: Lab environment and repo skeleton

**Files:**
- Create: `.gitattributes`, `.gitignore`, `LICENSE` (MIT, "Kernel Sensor Lab authors"), `Makefile`, `tests/test_util.h`

**Interfaces:**
- Produces: WSL distro `ksl-lab` with tools; `make test` entry point; repo at `D:\Linux\project2\kernel-sensor-lab` (git), mirrored in WSL at `~/kernel-sensor-lab` via `git clone /mnt/d/Linux/project2/kernel-sensor-lab` and `git pull`.

- [ ] **Step 1: Create the lab distro on D:**
  Run (PowerShell): `wsl --install Ubuntu-24.04 --name ksl-lab --location D:\WSL\ksl-lab --no-launch`, then create the user non-interactively (`wsl -d ksl-lab -u root -- useradd -m -s /bin/bash -G sudo,dialout ksl`, passwordless sudo via `/etc/sudoers.d/ksl`, `/etc/wsl.conf` `[user] default=ksl`; `wsl --terminate ksl-lab`).
  Expected: `wsl -l -v` lists `ksl-lab` and the untouched `Ubuntu-24.04`; `D:\WSL\ksl-lab\ext4.vhdx` exists.
- [ ] **Step 2: Install packages in ksl-lab**
  `sudo apt-get update && sudo apt-get install -y build-essential git make gcc libncurses-dev rsync wget unzip bc cpio file python3 python3-venv python3-yaml patch perl qemu-system-arm expect picocom socat lcov flex bison libssl-dev u-boot-tools cmake ninja-build`.
  Expected: `qemu-system-arm --version` and `expect -v` print versions.
- [ ] **Step 3: Clone Buildroot and ESP-IDF in ksl-lab**
  `git clone --depth 1 -b 2026.02.x https://gitlab.com/buildroot.org/buildroot.git ~/buildroot`; ESP-IDF latest stable tag (check https://github.com/espressif/esp-idf/releases) into `~/esp/esp-idf` with `--recursive`, then `./install.sh esp32`. Record both versions for the README.
  Expected: `. ~/esp/esp-idf/export.sh && idf.py --version` prints the pinned version.
- [ ] **Step 4: Repo skeleton** - `.gitattributes` copied from project1; `.gitignore` covers `build/`, `sdkconfig`, `sdkconfig.old`, `*.o`, `*.ko`, `*.gcda`, `*.gcno`, `coverage/`, `/tests/bin/`, `/tools/bin/`; `tests/test_util.h` copied from project1; top `Makefile` with targets listed in File Structure (`test` initially builds nothing and prints `no tests yet`). Variables: `BUILDROOT_DIR ?= $(HOME)/buildroot`, `BR_OUT ?= $(HOME)/br-ksl`.
- [ ] **Step 5: Verify** - in ksl-lab: `git clone /mnt/d/Linux/project2/kernel-sensor-lab ~/kernel-sensor-lab && cd ~/kernel-sensor-lab && make test` -> exits 0.
- [ ] **Step 6: Commit** - `git init` on the D: side (if not yet), `git add -A && git commit -m "chore: project skeleton"`.

---

### Task 1: Shared line protocol

**Files:**
- Create: `protocol/ksl_proto.h`, `protocol/ksl_proto.c`
- Test: `tests/test_proto.c`
- Modify: `Makefile` (`test`, `coverage` targets)

**Interfaces (Produces):**
```c
#define KSL_MAX_LINE     80          /* chars, excluding '\n' */
#define KSL_VALUE_NA     INT32_MIN   /* (S32_MIN in kernel) */
#define KSL_INT_MIN_MS   500
#define KSL_INT_MAX_MS   60000

enum ksl_msg_type { KSL_MSG_READING, KSL_MSG_HELLO, KSL_MSG_LED, KSL_MSG_INT, KSL_MSG_ACK };
enum ksl_err { KSL_OK = 0, KSL_ERR_FORMAT = -1, KSL_ERR_CHECKSUM = -2,
               KSL_ERR_TOO_LONG = -3, KSL_ERR_RANGE = -4, KSL_ERR_NOSPACE = -5 };

struct ksl_reading { uint32_t seq; int32_t temp_centi_c; int32_t hum_centi_pct;
                     uint8_t light_pct; uint8_t motion; };
struct ksl_msg {
    enum ksl_msg_type type;
    union { struct ksl_reading reading; uint32_t fw_version; uint8_t led_on;
            uint32_t interval_ms; enum ksl_msg_type acked; } u;
};
struct ksl_line_buf { char buf[KSL_MAX_LINE + 1]; size_t len; int overflow; };

uint8_t ksl_checksum(const char *body, size_t len);
int ksl_format(char *out, size_t size, const struct ksl_msg *msg);   /* returns length incl '\n', or KSL_ERR_NOSPACE */
int ksl_parse(const char *line, size_t len, struct ksl_msg *out);   /* line without '\n'; trailing '\r' ignored */
void ksl_line_init(struct ksl_line_buf *lb);
int ksl_line_feed(struct ksl_line_buf *lb, char c);  /* 1 = complete line in lb->buf (NUL-terminated, lb->len), 0 = need more, KSL_ERR_TOO_LONG = an over-long line just ended (dropped) */
```
Wire formats: `$KSL,<seq>,<temp|NA>,<hum|NA>,<light>,<motion>*XX`, `$HELLO,<fw>*XX`, `$LED,<0|1>*XX`, `$INT,<ms>*XX`, `$ACK,<LED|INT>*XX`. Ranges: temp -4000..8000, hum 0..10000, light 0..100, motion 0..1, interval 500..60000. Bytes before `$` on a line are ignored (junk prefix). Headers: `#ifdef __KERNEL__` -> `<linux/types.h>`, `<linux/limits.h>`; else `<stdint.h>`, `<stddef.h>`. No libc calls (own decimal/hex conversion).

- [ ] **Step 1: Write failing tests** in `tests/test_proto.c`:
  - `test_checksum_reference`: `ksl_checksum("KSL,12,2460,5830,72,1", 21) == 0x41`.
  - `test_format_reading`: reading {12,2460,5830,72,1} formats to exactly `"$KSL,12,2460,5830,72,1*41\n"`.
  - `test_format_na_and_negative`: temp NA, hum NA -> body `KSL,3,NA,NA,0,0`; temp -50 -> field `-50`.
  - `test_roundtrip_all_types`: format then parse each of the 5 types gives an equal struct.
  - `test_parse_bad_checksum` -> `KSL_ERR_CHECKSUM`; `test_parse_format_errors`: missing `*`, unknown tag, wrong field count, non-digit -> `KSL_ERR_FORMAT`.
  - `test_parse_range`: light 101, motion 2, interval 499 and 60001, temp 8001 -> `KSL_ERR_RANGE`.
  - `test_parse_na`: `NA` fields parse to `KSL_VALUE_NA`.
  - `test_parse_crlf_and_junk_prefix`: `"\xff\x01garbage$KSL,12,2460,5830,72,1*41\r"` parses OK.
  - `test_line_feed_basic`: feeding a formatted `$LED,1` line byte by byte returns 0 until `'\n'`, then 1 with `lb->buf` = the line.
  - `test_line_overflow_then_valid`: 300 junk bytes with no newline, then `'\n'` returns `KSL_ERR_TOO_LONG`; the next valid line returns 1 and parses.
  - `test_format_nospace`: size 10 -> `KSL_ERR_NOSPACE`, no write past `size` (guard bytes unchanged).
- [ ] **Step 2: Run** `make test` -> FAIL (undefined references).
- [ ] **Step 3: Implement** `protocol/ksl_proto.c` per interfaces.
- [ ] **Step 4: Run** `make test` -> `test_proto: N checks, 0 failures`; `make coverage` -> `ksl_proto.c` lines ≥ 80%.
- [ ] **Step 5: Commit** `feat: shared KSL line protocol with host tests`.

---

### Task 2: fake_esp32 host tool

**Files:**
- Create: `tools/fake_esp32.c`
- Modify: `Makefile` (`tools` target -> `tools/bin/fake_esp32`)

**Interfaces:**
- Consumes: Task 1 protocol API.
- Produces CLI: `fake_esp32 --socket PATH [--interval-ms N=2000] [--bad-every N] [--junk-every N] [--no-dht] [--drop-cmds N] [--rehello-after N] [--fw N=1]`
  - Unix socket **server**; accepts one client; on connect sends `$HELLO,<fw>`, then readings every interval (seq increments; temp drifts within 2200..2800, hum 4000..7000, light 0..100, motion toggles every 3rd reading).
  - `--bad-every N`: every Nth line has a wrong checksum. `--junk-every N`: every Nth reading is preceded by 300 random non-newline bytes then `\n`. `--no-dht`: temp/hum `NA`. `--drop-cmds N`: ignore the first N commands (no ACK, prints `DROPPED <line>` instead of `LED`/`INT`). `--rehello-after N`: after N readings send `$HELLO` again (simulated reset).
  - On `$LED`: prints `LED ON` / `LED OFF` to stdout (line-buffered), replies `$ACK,LED`. On `$INT`: prints `INT <ms>`, changes interval, replies `$ACK,INT`. Bad lines printed as `RX ERROR <code>`.
  - When the client disconnects, waits for a new one (QEMU restart). Clean exit on SIGINT/SIGTERM, removes the socket file.

- [ ] **Step 1: Implement** with `poll()` over the listening socket, client socket and a timeout for the reading interval.
- [ ] **Step 2: Verify by hand** - `tools/bin/fake_esp32 --socket /tmp/t.sock --interval-ms 500 &` then `socat - UNIX-CONNECT:/tmp/t.sock` shows `$HELLO,1*..` then `$KSL` lines; sending a valid `$LED,1` line makes the fake print `LED ON` and reply `$ACK,LED`. Automated coverage comes from the Task 5/6 QEMU checks.
- [ ] **Step 3: Commit** `feat: fake_esp32 tool for hardware-free testing`.

---

### Task 3: Buildroot board, device tree, U-Boot, QEMU launcher

**Files:**
- Create: `board/external.desc` (`name: KSL`), `board/Config.in`, `board/external.mk`, `board/configs/ksl_defconfig`, `board/linux.fragment`, `board/uboot.fragment`, `board/dts/ksl-vexpress.dts`, `board/genimage.cfg`, `board/boot.cmd`, `board/post-image.sh`, `board/rootfs-overlay/etc/issue`, `board/start-qemu.sh`
- Modify: `Makefile` (`board` target: `$(MAKE) -C $(BUILDROOT_DIR) O=$(BR_OUT) BR2_EXTERNAL=$(CURDIR)/board ksl_defconfig && $(MAKE) -C $(BR_OUT)`)

**Interfaces:**
- Produces: `$(BR_OUT)/images/{zImage, ksl-vexpress.dtb, u-boot, boot.scr, sdcard.img}`. SD image: p1 FAT (zImage, dtb, boot.scr), p2 ext4 rootfs; kernel cmdline `console=ttyAMA0,115200 root=/dev/mmcblk0p2 rootwait`.
- `start-qemu.sh [--fake SOCKET | --esp32 DEV] [--uboot | --direct]` (defaults `--fake /tmp/ksl.sock --uboot`). Common args: `-M vexpress-a9 -m 256 -display none -sd sdcard.img -serial mon:stdio`; second serial `-serial unix:SOCKET` or `-serial DEV`; `--direct` adds `-kernel zImage -dtb ksl-vexpress.dtb -append ...`; `--uboot` uses `-kernel u-boot`. Refuses to start with a clear message if the socket/device does not exist. Images dir from `BR_OUT` (default `~/br-ksl`).

- [ ] **Step 1: Defconfig** = `qemu_arm_vexpress_defconfig` content + `BR2_LINUX_KERNEL_CUSTOM_DTS_PATH="$(BR2_EXTERNAL_KSL_PATH)/dts/ksl-vexpress.dts"`, `BR2_LINUX_KERNEL_CONFIG_FRAGMENT_FILES="$(BR2_EXTERNAL_KSL_PATH)/linux.fragment"`, U-Boot (`vexpress_ca9x4`, fragment `uboot.fragment`), host genimage/dosfstools/mtools/uboot-tools, `BR2_ROOTFS_OVERLAY`, `BR2_ROOTFS_POST_IMAGE_SCRIPT`. Save with `make savedefconfig` so it is minimal.
- [ ] **Step 2: `linux.fragment`** - exact list from DESIGN 7.5 (`=y`); IIO left out until Task 9.
- [ ] **Step 3: DTS** - `#include` the kernel's vexpress-v2p-ca9 DTS (verify the real path under `$(BR_OUT)/build/linux-*/arch/arm/boot/dts/`); add under UART1 (verify the label in `vexpress-v2m.dtsi`): `esp32-sensor { compatible = "ksl,esp32-sensor"; poll-interval-ms = <2000>; };`. Comments explain each line for the learner.
- [ ] **Step 4: U-Boot** - `uboot.fragment` sets `CONFIG_BOOTCOMMAND` to load and `source` `boot.scr` from mmc 0:1 (define `scriptaddr` if the board env lacks it) and `CONFIG_BOOTDELAY=3`; `boot.cmd` loads zImage + dtb from mmc 0:1, sets bootargs, `bootz`; `post-image.sh` runs `mkimage -T script` and genimage.
- [ ] **Step 5: Build** (background, ~30-90 min): `make board` -> exits 0; images listed above exist.
- [ ] **Step 6: Boot checks** (with `tools/bin/fake_esp32 --socket /tmp/ksl.sock` running):
  - `board/start-qemu.sh --direct` reaches `login:`; `root` login works.
  - `board/start-qemu.sh --uboot` shows the U-Boot banner, autoboots after 3 s, reaches `login:`; pressing a key during the countdown gives the `=>` prompt.
  - In board: `cat /proc/device-tree/<path to node>/compatible` prints `ksl,esp32-sensor`; `ls /dev/ttyAMA*` shows only `ttyAMA0` once the driver exists (before Task 5 it also shows `ttyAMA1`; note this for the README).
  Save outputs to `docs/captures/*.txt` for the README.
- [ ] **Step 7: Commit** `feat: Buildroot board with custom DTS, U-Boot and QEMU launcher`.

---

### Task 4: Learning modules + module package + QEMU test harness

**Files:**
- Create: `kernel/01_hello/{hello.c,Kbuild}`, `kernel/02_params/{params.c,Kbuild}`, `kernel/03_chardev/{ksl_chardev.c,Kbuild}`, `board/package/ksl-modules/{Config.in,ksl-modules.mk}`, `tests/qemu_boot_test.sh`, `tests/qemu_boot_test.exp`
- Modify: `board/Config.in`, `board/configs/ksl_defconfig` (`BR2_PACKAGE_KSL_MODULES=y`), `Makefile` (`qemu-test`)

**Interfaces:**
- `ksl-modules` package: `$(eval $(kernel-module))` + `$(eval $(generic-package))`, `KSL_MODULES_SITE = $(BR2_EXTERNAL_KSL_PATH)/..`, `KSL_MODULES_SITE_METHOD = local`, `KSL_MODULES_MODULE_SUBDIRS = kernel/01_hello kernel/02_params kernel/03_chardev` (+ `kernel/esp32_sensor` in Task 5). `modprobe` must find all modules.
- `hello.ko`: logs `ksl_hello: hello, kernel!` on load and `ksl_hello: goodbye` on unload.
- `params.ko`: params `name` (charp, default `"world"`, 0644) and `count` (int, default 1, 0644, valid 1..10); prints `ksl_params: hello <name>` `count` times.
- `ksl_chardev.ko`: misc device `/dev/ksl_hello`; write stores up to 256 bytes (excess -> `-ENOSPC`), read returns them; mutex-protected.
- `qemu_boot_test.sh [--only CHECK]`: builds `tools/bin/fake_esp32` if needed, starts it (options per check group, stdout to `$TMP/fake.log`), runs `qemu_boot_test.exp` (launches `start-qemu.sh --uboot`, logs in, runs checks, `poweroff`), kills fake, prints `ALL QEMU TESTS PASSED` or `FAILED: <check>`; exit 0/1. A check = expect sends a command and matches an expected string within a timeout; fake-log checks are done by the `.sh` after the matching marker.

- [ ] **Step 1: Write the QEMU checks first** (`modules_hello`, `modules_params`, `modules_chardev`, `no_oops`):
  - `modprobe hello; dmesg | tail -1` contains `hello, kernel!`; `rmmod hello` -> `goodbye`.
  - `modprobe params name=dell count=2` -> two lines `hello dell`; `cat /sys/module/params/parameters/name` -> `dell`.
  - `modprobe ksl_chardev; echo abc > /dev/ksl_hello; cat /dev/ksl_hello` -> `abc`.
  - `no_oops` (runs last in every pass): `dmesg | grep -cE 'Oops|BUG:|WARNING:'` -> `0`.
- [ ] **Step 2: Run** `make qemu-test` -> FAIL at `modules_hello`.
- [ ] **Step 3: Implement** the three modules and the package.
- [ ] **Step 4: Rebuild + run** `make -C ~/br-ksl ksl-modules-rebuild all && make qemu-test` -> these checks pass.
- [ ] **Step 5: Commit** `feat: learning kernel modules and QEMU test harness`.

---

### Task 5: esp32_sensor driver - receive path and sysfs

**Files:**
- Create: `kernel/esp32_sensor/{esp32_sensor_main.c, ksl_proto_kernel.c, Kbuild}`
- Modify: `board/package/ksl-modules/ksl-modules.mk` (add subdir), `tests/qemu_boot_test.exp`, `tests/qemu_boot_test.sh`

**Interfaces:**
- `Kbuild`: `obj-m := esp32_sensor.o`, `esp32_sensor-y := esp32_sensor_main.o ksl_proto_kernel.o`, `ccflags-y := -I$(src)/../../protocol -Werror`.
- Driver name `esp32_sensor`; `of_device_id` `{ .compatible = "ksl,esp32-sensor" }`; `MODULE_DEVICE_TABLE(of, ...)`.
- Private `struct esp32_sensor`: `serdev`, `struct mutex lock`, `struct ksl_line_buf lb`, `struct ksl_reading last`, `bool have_reading`, `unsigned long last_jiffies`, `u32 errors`, `u32 fw_version`, `u32 interval_ms`.
- sysfs via `.driver.dev_groups`, all 0444: `temperature` (milli-°C = centi*10), `humidity` (milli-% = centi*10), `light`, `motion`, `seq`, `last_update_ms`, `errors`, `fw_version`. No reading yet, or value NA -> `-ENODATA`.
- Probe: read `poll-interval-ms` (default 2000; out of range -> `dev_warn` + default), `serdev_device_open`, baud 115200, flow control off. Remove: close. `receive_buf` (use the signature of the built kernel; `size_t (*)(struct serdev_device *, const u8 *, size_t)` on ≥ 6.8) feeds bytes to `ksl_line_feed`, parses complete lines under the mutex; errors -> `errors++` + `dev_warn_ratelimited`; each good line -> `dev_dbg` (so the README can show `echo 'module esp32_sensor +p' > /sys/kernel/debug/dynamic_debug/control`); HELLO stores `fw_version` (Task 6 adds resync).

- [ ] **Step 1: Write QEMU checks first** (fake: `--interval-ms 500 --bad-every 7 --junk-every 11`):
  - `driver_bound`: `modprobe esp32_sensor; ls /sys/bus/serial/drivers/esp32_sensor/` lists a `serial*` device.
  - `values_update`: read `seq` twice 2 s apart -> second > first; `temperature` is an integer in 22000..28000.
  - `errors_count`: after 10 s, `errors` > 0 while `seq` keeps rising.
  - `fw_version`: prints `1`.
  - `rmmod_clean`: `rmmod esp32_sensor` succeeds; `no_oops` passes.
  - Second pass with fake `--no-dht`: `cat temperature` prints `No data available`.
- [ ] **Step 2: Run** `make qemu-test` -> FAIL at `driver_bound`.
- [ ] **Step 3: Implement** the receive path and sysfs.
- [ ] **Step 4: Run** rebuild + `make qemu-test` -> pass; `$(BR_OUT)/build/linux-*/scripts/checkpatch.pl --no-tree -f kernel/esp32_sensor/esp32_sensor_main.c` -> 0 errors.
- [ ] **Step 5: Commit** `feat: esp32_sensor serdev driver with sysfs readings`.

---

### Task 6: esp32_sensor driver - LED class, command sync, HELLO resync

**Files:**
- Modify: `kernel/esp32_sensor/esp32_sensor_main.c`, `tests/qemu_boot_test.exp`, `tests/qemu_boot_test.sh`

**Interfaces:**
- LED: `devm_led_classdev_register`, name `esp32:blue`, `max_brightness = 1`, `brightness_set_blocking` sets `desired_led` and kicks sync.
- Command sync, desired-vs-acked model (pinned here because the tests do not determine it):
  ```
  state: desired_led, acked_led (-1 = unknown), desired_interval, acked_interval (0 = unknown),
         inflight (NONE|LED|INT), inflight_value, attempts
  sync_work (delayed_work):
    if inflight and attempts < 3: resend same command, attempts++, re-arm 500 ms
    if inflight and attempts == 3: errors++, dev_warn_ratelimited, inflight = NONE (give up until next change or HELLO)
    if inflight == NONE: pick INT if desired_interval != acked_interval, else LED if desired_led != acked_led;
                         send it, attempts = 1, arm 500 ms
  on $ACK,X matching inflight: acked_X = inflight_value; inflight = NONE; mod_delayed_work(now)
  on $HELLO: acked_led = -1, acked_interval = 0, inflight = NONE; mod_delayed_work(now)
  probe: desired_interval = DT value, desired_led = 0; schedule sync_work
  remove: cancel_delayed_work_sync before serdev_device_close
  ```
  Writes use `serdev_device_write(serdev, buf, len, msecs_to_jiffies(100))` from the work item (process context). Latest desired value always wins, so trigger floods collapse.

- [ ] **Step 1: Write QEMU checks first:**
  - `int_sent_on_probe`: fake log contains `INT 2000` after modprobe.
  - `led_on_off`: `echo 1 > /sys/class/leds/esp32:blue/brightness` -> fake log `LED ON`; `echo 0` -> `LED OFF`.
  - `led_heartbeat`: `echo heartbeat > .../trigger; sleep 3` -> fake log gains ≥ 4 LED lines; `echo none > .../trigger`.
  - `led_flood`: `echo timer > trigger; echo 1 > delay_on; echo 1 > delay_off; sleep 2; echo none > trigger; echo ok` -> `ok` within 5 s; `no_oops` 0.
  - `retry`: fake `--drop-cmds 2` -> the first command is still applied (one `INT 2000` line in fake log) and `errors` stays 0.
  - `hello_resync`: fake `--rehello-after 5` -> fake log shows `INT 2000` twice.
  - `fake_killed`: the script kills fake mid-run; in board `cat last_update_ms` twice 2 s apart -> grows; `rmmod esp32_sensor` succeeds; `no_oops` 0.
- [ ] **Step 2: Run** -> FAIL at `int_sent_on_probe`.
- [ ] **Step 3: Implement** LED class + sync model.
- [ ] **Step 4: Run** rebuild + `make qemu-test` -> all pass; checkpatch 0 errors.
- [ ] **Step 5: Commit** `feat: control ESP32 LED via LED class with acked command sync`.

---

### Task 7: Auto-load at boot + sensorview

**Files:**
- Create: `userspace/sensorview.c`, `board/package/sensorview/{Config.in,sensorview.mk}`, `board/rootfs-overlay/etc/init.d/S40ksl`, `tests/test_sensorview.sh`
- Modify: `board/Config.in`, `board/configs/ksl_defconfig`, `Makefile` (`test` runs `test_sensorview.sh`), `tests/qemu_boot_test.exp`

**Interfaces:**
- `sensorview [--dev DIR] [--once] [--interval-ms N=1000]`. Default DIR: first match of `/sys/bus/serial/drivers/esp32_sensor/*/`. One line per sample: `seq=12 temp=24.60C hum=58.30% light=72% motion=1 age=350ms errors=0`; a file that is missing or returns ENODATA prints `--` for that field. Exit 1 with `sensorview: no esp32_sensor device found (is the driver loaded?)` if no DIR.
- `S40ksl start`: if `/etc/ksl-autoload` exists, `modprobe esp32_sensor` and print `ksl: esp32_sensor loaded`; otherwise print `ksl: autoload off (touch /etc/ksl-autoload to enable)`. `stop`: `rmmod esp32_sensor` if loaded.

- [ ] **Step 1: Write `tests/test_sensorview.sh`** - builds sensorview for the host, creates a temp dir with files `seq=12, temperature=24600, humidity=58300, light=72, motion=1, last_update_ms=350, errors=0`, runs `--dev DIR --once` and compares to the exact line above; dir with `temperature` missing -> `temp=--`; `--dev /nonexistent` -> exit 1 + message.
- [ ] **Step 2: Run** `make test` -> FAIL.
- [ ] **Step 3: Implement** sensorview, package, init script.
- [ ] **Step 4: QEMU check `autoload`**: `touch /etc/ksl-autoload; reboot` -> after login, `lsmod` shows `esp32_sensor`; `sensorview --once` prints a `seq=` line; then `rm /etc/ksl-autoload`.
- [ ] **Step 5: Run** `make test && make qemu-test` -> pass.
- [ ] **Step 6: Commit** `feat: sensorview app and boot-time driver autoload`.

---

### Task 8: ESP32 firmware

**Files:**
- Create: `firmware/components/ksl_proto/CMakeLists.txt` (SRCS `${CMAKE_CURRENT_LIST_DIR}/../../../protocol/ksl_proto.c`, INCLUDE_DIRS the protocol dir), `firmware/components/dht22/{CMakeLists.txt,dht22.h,dht22.c,dht22_decode.h,dht22_decode.c}`, `firmware/components/sensors/{CMakeLists.txt,sensors.h,sensors.c,sensor_math.h,sensor_math.c}`, `firmware/apps/{01_blink,02_sensors_print,03_sensor_link}/{CMakeLists.txt,main/CMakeLists.txt,main/main.c}` (apps set `EXTRA_COMPONENT_DIRS` to `../../components`), `firmware/apps/03_sensor_link/sdkconfig.defaults`, `tests/test_sensor_math.c`
- Modify: `Makefile` (`test` builds `test_sensor_math`; `firmware` target runs `idf.py build` in each app, failing with a clear message if `IDF_PATH` is unset)

**Interfaces:**
- `int dht22_decode(const uint8_t bytes[5], int32_t *temp_centi_c, int32_t *hum_centi_pct);` returns 0 or -1 (checksum). Raw values are tenths -> result = tenths*10; bit 0x8000 of temp = negative.
- `esp_err_t dht22_read(gpio_num_t pin, int32_t *temp_centi_c, int32_t *hum_centi_pct);` up to 3 tries; never physically reads more often than every 2 s (returns cached result instead).
- `uint8_t light_percent_from_raw(int raw);` 0..4095 -> 0..100 rounded, clamped (higher raw = brighter).
- `void sensors_init(void); void sensors_read(struct ksl_reading *out);` (caller sets `seq`; DHT22 failure -> `KSL_VALUE_NA`). ADC via `adc_oneshot`, ADC1 channel 6, 12 dB attenuation.
- `03_sensor_link`: `sdkconfig.defaults` sets console output none and bootloader + app log level none (verify exact Kconfig names for the pinned IDF). UART0 driver at 115200. `link_rx_task`: bytes -> `ksl_line_feed` -> handle `$LED`/`$INT`, reply `$ACK`. `sensor_task`: every interval read + send `$KSL`. On start send `$HELLO,1`. A mutex guards UART writes. LED GPIO2 output.
- `02_sensors_print`: one task prints readings with `ESP_LOGI` every 2 s while a second task blinks the LED (two FreeRTOS tasks).

- [ ] **Step 1: Write failing tests** `tests/test_sensor_math.c`:
  - `test_dht22_positive`: bytes `{0x02,0x8C,0x01,0x5F,0xEE}` -> hum 6520, temp 3510, returns 0.
  - `test_dht22_negative`: temp bytes `0x80,0x65` (valid checksum) -> temp -1010.
  - `test_dht22_bad_checksum` -> -1.
  - `test_light_bounds`: raw 0 -> 0, 4095 -> 100, 2048 -> 50, -5 -> 0, 5000 -> 100.
- [ ] **Step 2: Run** `make test` -> FAIL.
- [ ] **Step 3: Implement** the pure functions, then the IDF components and three apps.
- [ ] **Step 4: Verify** `make test` passes; in ksl-lab `. ~/esp/esp-idf/export.sh && make firmware` -> all three apps build.
- [ ] **Step 5: Commit** `feat: ESP32 firmware apps (blink, sensors, sensor link)`.
  (Flashing and real sensors can only be verified on the Dell; README marks those steps.)

---

### Task 9 (optional, DESIGN 7.6 step 5): IIO interface

**Files:** Modify `kernel/esp32_sensor/esp32_sensor_main.c`, `board/linux.fragment` (`CONFIG_IIO=y`), `tests/qemu_boot_test.exp`

**Interfaces:** When `IS_ENABLED(CONFIG_IIO)`: `devm_iio_device_alloc`; channels `IIO_TEMP` (`in_temp_input`, milli-°C), `IIO_HUMIDITYRELATIVE` (`in_humidityrelative_input`, milli-%), `IIO_INTENSITY` (`in_intensity_raw`, 0..100); `read_raw` returns `-ENODATA` like sysfs. Existing sysfs attributes stay.

- [ ] **Step 1: QEMU check `iio`** - `cat /sys/bus/iio/devices/iio:device0/in_temp_input` -> integer 22000..28000; `cat .../name` -> `esp32_sensor`.
- [ ] **Step 2: Run** -> FAIL. **Step 3: Implement.** **Step 4: Run** -> pass, checkpatch clean.
- [ ] **Step 5: Commit** `feat: optional IIO channels for esp32_sensor`.

---

### Task 10: CI

**Files:** Create `.github/workflows/ci.yml`

- Jobs: `host-tests` (ubuntu-24.04: `make test`, `make coverage`), `firmware` (container `espressif/idf:<pinned tag>`, matrix over the three apps, `idf.py build`). No Buildroot/QEMU in CI (README explains why).
- [ ] **Step 1: Write** the workflow. **Step 2: Verify** YAML parses (`python3 -c "import yaml,sys; yaml.safe_load(open(sys.argv[1]))" .github/workflows/ci.yml`) and the same commands pass in ksl-lab. **Step 3: Commit** `ci: host tests and firmware builds`.

---

### Task 11: HARDWARE_GUIDE.md

**Files:** Create `HARDWARE_GUIDE.md`

Content per DESIGN 7.12 + 7.14: parts list; DevKit V1 30-pin map with safe pins, strapping pins (0, 2, 5, 12, 15), input-only pins (34-39), ADC1 vs ADC2; wiring table (Global Constraints) + ASCII breadboard diagram; how each part works (DHT22 timing in text, PIR jumpers/pots, LDR divider maths matching `light_percent_from_raw`, onboard LED, 3.3 V vs 5 V); the link path (sensors -> ESP32 UART0 -> CP2102/CH340 -> `/dev/ttyUSB0` -> QEMU UART1 -> serdev driver); flashing (`lsusb`, `dmesg | tail`, `dialout`, `idf.py -p /dev/ttyUSB0 flash monitor`, BOOT/EN buttons, "Failed to connect", charge-only cable, `brltty` removal, port busy, download mode after port open -> press EN, `stty -F /dev/ttyUSB0 -hupcl`).
- [ ] **Step 1: Write.** **Step 2: Verify** every pin and command matches the code (`grep` pin numbers in `firmware/components/sensors/` and the guide). **Step 3: Commit** `docs: hardware guide`.

---

### Task 12: README.md

**Files:** Create `README.md`; captures under `docs/captures/`

Stages 0-10 exactly as DESIGN 7.12, each step = goal, commands, expected output (from `docs/captures/`, trimmed), "what just happened", common problems. Includes: repo onto the Dell (placeholder `https://github.com/<you>/kernel-sensor-lab`, `scp`/USB fallback), disk check (`df -h ~`), pinned ESP-IDF/Buildroot versions, why PL011 baud is ignored, why `/dev/ttyAMA1` disappears, U-Boot exploration commands, DTS exercises (change `poll-interval-ms`, `status = "disabled"`), module stages, driver with fake then real ESP32, LED triggers, autoload, optional IIO, "how this maps to a real board", what next, learning-log template, build log (links to `docs/DESIGN.md`, `docs/PLAN.md`). Hardware-only steps marked "(needs the ESP32 - not verified in the lab)".
- [ ] **Step 1: Write.** **Step 2: Verify** each command block in stages 0 and 2-8 was actually run in ksl-lab (tick list in the commit body). **Step 3: Commit** `docs: step-by-step README`.

---

### Task 13: Clean-clone verification (Dell simulation)

- [ ] **Step 1:** `git ls-files --eol | grep -c 'w/crlf'` -> `0`.
- [ ] **Step 2:** In ksl-lab, fresh clone to `~/ksl-verify`, follow README stages 0 and 2-8 literally (reuse `~/buildroot`, new `O=~/br-ksl-verify` to prove the defconfig builds from scratch), then `make test && make qemu-test` -> `ALL QEMU TESTS PASSED`.
- [ ] **Step 3:** Fix any README/code mismatch; re-run the failing part; commit `fix:`/`docs:` as needed.
- [ ] **Step 4:** Delete `~/br-ksl-verify`; report lab disk usage (`du -sh` of `D:\WSL\ksl-lab`).
