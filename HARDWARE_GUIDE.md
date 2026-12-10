# Hardware Guide - Kernel Sensor Lab

This file covers the real-world side of the project: the parts, the wires,
how each part works, how the ESP32 talks to the emulated Linux board, and how
to flash code onto the ESP32. You can do the whole Linux side of the project
without any of this (`fake_esp32` stands in for the ESP32). Come back here
when you're ready to plug in real hardware.

> Pin numbers in this guide match `firmware/components/sensors/sensors.h`.
> If you change a pin there, change it here too.

---

## 1. Parts list

| # | Part | Notes |
|---|---|---|
| 1 | ESP32 DevKit V1 (30 pins, ESP32-WROOM-32) | Has a USB-serial chip (CP2102 or CH340) and a blue LED on GPIO2 |
| 1 | Micro-USB **data** cable | Charge-only cables are a very common trap (section 7) |
| 1 | DHT22 / AM2302 temperature + humidity sensor | 3-pin module (pull-up built in) or 4-pin bare sensor |
| 1 | HC-SR501 PIR motion sensor | Two orange pots and a jumper on the back |
| 1 | LDR (light-dependent resistor, e.g. GL5528) | Any 5 mm LDR works |
| 1 | 10 kΩ resistor | For the LDR divider (brown-black-orange) |
| 1 | 10 kΩ resistor (only for a bare 4-pin DHT22) | Pull-up on the data line |
| 1 | Breadboard + jumper wires | Male-male, and female-male for the PIR |
| 1 | The Dell laptop running Ubuntu | Where QEMU and the Linux board run |

These are the same parts as project1 (smart-room-monitor), so you can reuse
them.

---

## 2. The ESP32 DevKit V1 pin map

Board seen from the top, antenna at the top, USB socket at the bottom:

```
                 +-----------------------+
                 |   [ ESP32-WROOM-32 ]  |
                 |      (antenna)        |
            EN  -| o                   o |-  GPIO23
   GPIO36 (VP)  -| o                   o |-  GPIO22
   GPIO39 (VN)  -| o                   o |-  GPIO1  (TX0)  <- USB serial
        GPIO34  -| o  <- LDR           o |-  GPIO3  (RX0)  <- USB serial
        GPIO35  -| o                   o |-  GPIO21
        GPIO32  -| o                   o |-  GPIO19
        GPIO33  -| o                   o |-  GPIO18
        GPIO25  -| o                   o |-  GPIO5   (strapping)
        GPIO26  -| o                   o |-  GPIO17 (TX2)
        GPIO27  -| o  <- PIR OUT       o |-  GPIO16 (RX2)
        GPIO14  -| o                   o |-  GPIO4   <- DHT22 data
        GPIO12  -| o  (strapping!)     o |-  GPIO2   (onboard LED, strapping)
        GPIO13  -| o                   o |-  GPIO15  (strapping)
           GND  -| o                   o |-  GND
           VIN  -| o  (5 V from USB)   o |-  3V3
                 |   [EN]  [USB]  [BOOT] |
                 +-----------------------+
```

(Some boards print `D4` instead of `GPIO4`, and so on. The number is the same.)

### Pins to know about

| Kind | Pins | What it means for you |
|---|---|---|
| **Strapping pins** | 0, 2, 5, 12, 15 | The chip reads them at the moment it resets to decide how to boot. Something that pulls them the wrong way can stop the board from booting or flashing. **GPIO12 is the worst one**: pulled high at reset, it selects the wrong flash voltage. GPIO0 has no header pin on this board; it's wired to the BOOT button. |
| **Input-only** | 34, 35, 36 (VP), 39 (VN) | They can read but never drive a signal, and have no internal pull-up/down. That makes them great for analog inputs like our LDR. |
| **ADC1** | 32-39 | Analog inputs that always work. |
| **ADC2** | 0, 2, 4, 12-15, 25-27 | Also analog, but unusable while Wi-Fi is on. We use ADC1 so you never hit that. |
| **USB serial** | 1 (TX0), 3 (RX0) | Wired to the USB chip. In the final firmware this is the link to Linux, so don't connect anything else to them. |
| **Flash** | 6-11 | Used for the chip's own flash memory. They have no header pins on this board, and you should never use them. |

**Safe general-purpose pins** for your own experiments: 4, 13, 14, 16-19,
21-23, 25-27, 32, 33.

Why we chose these pins:

- **GPIO4 (DHT22):** an ordinary bidirectional pin, not strapping.
- **GPIO27 (PIR):** an ordinary input.
- **GPIO34 (LDR):** input-only, on ADC1 (channel 6).
- **GPIO2 (LED):** already has the onboard LED. It is a strapping pin, but the
  LED keeps it low at reset, which is exactly what booting wants.

---

## 3. Wiring

| Part pin | Goes to | Notes |
|---|---|---|
| DHT22 `+` / VCC | ESP32 **3V3** | 3.3 V keeps the data line at a safe level for the ESP32 |
| DHT22 `out` / DATA | ESP32 **GPIO4** | Bare 4-pin sensor: add a 10 kΩ resistor from DATA to 3V3 |
| DHT22 `-` / GND | ESP32 **GND** | Bare 4-pin sensor: pin 3 stays unconnected |
| PIR VCC | ESP32 **VIN** (5 V) | The HC-SR501 wants 4.5-20 V. Its output is 3.3 V, safe for the ESP32 |
| PIR OUT | ESP32 **GPIO27** | |
| PIR GND | ESP32 **GND** | |
| LDR leg 1 | ESP32 **3V3** | An LDR has no polarity |
| LDR leg 2 | ESP32 **GPIO34** **and** one end of the 10 kΩ resistor | This joint is the "middle" of the divider |
| 10 kΩ other end | ESP32 **GND** | |
| Onboard LED | GPIO2 (already on the board) | Nothing to wire |

### Breadboard picture

```
   ESP32 3V3 ──┬───────────────┬─────────────────────┐
               │               │                     │
           DHT22 VCC          LDR                (bare DHT22 only:
               │               │                  10k from DATA to 3V3)
   GPIO4  ── DHT22 DATA        ├──── GPIO34
               │               │
   GND ──── DHT22 GND        10 kΩ
               │               │
   GND ────────┴───────────────┴──────────┐
                                          │
   VIN (5 V) ──── PIR VCC                 │
   GPIO27   ──── PIR OUT                  │
   GND      ──── PIR GND ─────────────────┘
```

**Before you plug in the USB cable:** check that no wire joins 3V3 or VIN
straight to GND. A short there can damage the board or the laptop's USB port.

---

## 4. How each part works

### 4.1 DHT22: temperature and humidity on one wire

The DHT22 uses a single data wire for both directions. The line idles **high**
because a pull-up resistor holds it there. Either side can pull it **low**, but
neither side ever drives it high. This is called *open drain*, and the firmware
sets the pin that way with `GPIO_MODE_INPUT_OUTPUT_OD`.

One measurement, from `firmware/components/dht22/dht22.c`:

```
ESP32:   ‾‾‾‾\______________/‾‾‾‾  (pull low 1.2 ms = "measure now", then let go)
DHT22:                       \____/‾‾‾‾\__/‾‾\__/‾‾‾‾‾‾\ ...
                            80us  80us  bit0   bit1
                            "I'm here"
Each bit: 50 us low, then high for ~27 us (a 0) or ~70 us (a 1).
```

- There are 40 bits = 5 bytes: humidity (2 bytes), temperature (2 bytes),
  checksum (1 byte).
- The values come in tenths, so `0x028C` = 652 means 65.2 %. The top bit of
  the temperature means "below zero".
- The checksum is the low 8 bits of the sum of the first 4 bytes. A wrong
  checksum means a bit got lost, so the reading is thrown away.
  (`dht22_decode.c` does this maths. It is tested on the PC in
  `tests/test_sensor_math.c`.)
- The timing is in microseconds, so interrupts are switched off for the ~5 ms
  of one read.
- The sensor needs **2 seconds** between measurements. The driver tries up to
  3 times, then reports `NA`. Linux then shows "No data available" for
  temperature and humidity.

### 4.2 HC-SR501 PIR: motion

A PIR sensor sees changes in infrared (body heat) through its white dome lens.
When something warm moves, OUT goes high (3.3 V) for a while, then low again.

There are two adjustments on the back (orange pots, turned with a small
screwdriver):

- **Sx (sensitivity):** detection distance, about 3-7 m.
- **Tx (time):** how long OUT stays high, from about 3 s to 5 minutes. Turn it
  fully anticlockwise (shortest) while testing.

The jumper (some boards have none, and are fixed at H):

- **H (repeat):** OUT stays high as long as there is movement. This is what you
  want.
- **L (single):** OUT pulses once, then goes low even if movement continues.

After power-up, the sensor needs **30-60 seconds** to settle. Motion readings
during that time are meaningless.

### 4.3 LDR + 10 kΩ: light level through the ADC

An LDR's resistance drops when light hits it: roughly 1 kΩ in bright light and
100 kΩ or more in the dark. With the fixed 10 kΩ resistor it forms a *voltage
divider*:

```
Vout (GPIO34) = 3.3 V × 10k / (R_LDR + 10k)

bright (R_LDR ≈ 1k):    3.3 × 10/11  ≈ 3.0 V   -> raw ≈ 3900 -> ~95 %
room   (R_LDR ≈ 10k):   3.3 × 10/20  ≈ 1.65 V  -> raw ≈ 1900 -> ~46 %
dark   (R_LDR ≈ 100k):  3.3 × 10/110 ≈ 0.3 V   -> raw ≈ 200  -> ~5 %
```

The ESP32's ADC turns the voltage into a 12-bit number, 0-4095. With 12 dB
attenuation (`ADC_ATTEN_DB_12` in `sensors.c`), it can measure up to about
3.1 V. It is most accurate between about 0.15 V and 2.45 V, and less linear
near the top. `light_percent_from_raw()` in `sensor_math.c` maps 0..4095 to
0..100 % (rounded):

```
percent = (raw × 100 + 2047) / 4095      (clamped to 0..100)
```

The result is a *relative* light level, not lux. It's good for "is the room
lit?", not for measuring.

### 4.4 Onboard LED (GPIO2)

The blue LED is wired from GPIO2 through a resistor to GND, so level 1 means
on. In the final firmware Linux owns it: writing to
`/sys/class/leds/esp32:blue/brightness` on the board sends `$LED,1` down the
serial line, and the firmware sets GPIO2.

### 4.5 3.3 V vs 5 V

The ESP32 is a **3.3 V chip**. Its pins must never see more than 3.3 V.

- **VIN** is 5 V straight from USB. Use it only to power parts that need 5 V
  (the PIR).
- The PIR's OUT pin is 3.3 V even when the PIR runs on 5 V, so it's safe.
- The DHT22 runs on 3.3 V here, so its data line never goes above 3.3 V.
- Never feed a 5 V *signal* into a GPIO.

---

## 5. How the ESP32 reaches the emulated Linux board

```
DHT22 / PIR / LDR
      │  wires
      ▼
ESP32 firmware (03_sensor_link)   builds  $KSL,12,2460,5830,72,1*41
      │  UART0, 115200 baud (GPIO1/GPIO3)
      ▼
USB-serial chip on the DevKit (CP2102 or CH340)
      │  USB cable
      ▼
Dell: Linux sees /dev/ttyUSB0
      │  board/start-qemu.sh --esp32 /dev/ttyUSB0  ->  qemu ... -serial /dev/ttyUSB0
      ▼
QEMU: emulated ARM board, its UART1 (a PL011 chip)
      │  the device tree says "esp32-sensor lives on UART1"
      ▼
serdev bus -> esp32_sensor driver -> /sys/bus/serial/devices/serial0-0/temperature ...
```

Things that surprise people:

- **Baud rate:** QEMU's emulated PL011 ignores the baud rate the guest kernel
  sets. Only the Dell side matters: QEMU opens `/dev/ttyUSB0` at 115200, the
  same as the ESP32.
- **No `/dev/ttyAMA1` on the board:** once the driver owns UART1, there is no
  terminal device for it. That's how serdev works. To look at the raw lines,
  stop QEMU and run `picocom` on the Dell (section 6.5).
- **The ESP32 resets when the port is opened.** The USB chip's DTR/RTS lines
  are wired to EN/BOOT for automatic flashing. The firmware sends `$HELLO` on
  every start, and the driver answers by re-sending its settings, so a reset
  heals itself.

---

## 6. Flashing the ESP32 (on the Dell)

### 6.1 Is the board seen?

Plug in the ESP32, then:

```bash
lsusb
```

Look for one of these lines:

```
... ID 10c4:ea60 Silicon Labs CP210x UART Bridge        (CP2102)
... ID 1a86:7523 QinHeng Electronics CH340 serial converter
```

```bash
sudo dmesg | tail
```

You want to see:

```
usb 1-1: cp210x converter now attached to ttyUSB0
```

```bash
ls -l /dev/ttyUSB*
```

If nothing shows up, see section 7: try another cable, check for brltty.

### 6.2 Permission to use the port (once)

```bash
sudo usermod -aG dialout $USER
```

Then **log out and back in** (or reboot). Check that `groups` lists `dialout`.

### 6.3 Build, flash, watch

```bash
. ~/esp/esp-idf/export.sh            # once per terminal
cd firmware/apps/01_blink
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

`flash` writes three things: the bootloader, the partition table and your app.
`monitor` then shows the ESP32's output. Quit the monitor with **Ctrl-]**.

### 6.4 The two buttons

- **EN** = reset. It restarts the program that's already flashed.
- **BOOT** = GPIO0. Hold it while pressing EN (or while flashing starts) to put
  the chip in *download mode* ("waiting for download").

Normally `idf.py` toggles these by itself through DTR/RTS. You only press them
when it fails (section 7).

### 6.5 Watching the link firmware's lines

`03_sensor_link` prints protocol lines instead of logs. To read them, make
sure QEMU is **not** running, then:

```bash
picocom -b 115200 /dev/ttyUSB0       # quit: Ctrl-A then Ctrl-X
```

You should see something like this (the first line is the ROM's reset banner;
the driver ignores it because it has no `$`):

```
ets Jun  8 2016 00:22:57
$HELLO,1*5F
$KSL,1,2460,5830,72,0*72
```

---

## 7. Troubleshooting

| Problem | Fix |
|---|---|
| No `/dev/ttyUSB0`, `lsusb` shows nothing new | The cable is **charge-only** (no data wires). Use another cable, ideally one you've used for data before. |
| `lsusb` shows the chip, `dmesg` says `ch341-uart ... disconnected` right after attaching | **brltty** (a braille-display service) grabs the port on Ubuntu 24.04. Remove it: `sudo apt remove brltty`, then unplug and replug. |
| `Permission denied: '/dev/ttyUSB0'` | You're not in `dialout` yet (6.2). Remember to log out and in. |
| `Could not exclusively lock port` / `Device or resource busy` | Another program has the port. Only **one** program can own it at a time: close QEMU (Ctrl-A X), picocom (Ctrl-A Ctrl-X) or `idf.py monitor` (Ctrl-]). Find the culprit with `sudo fuser /dev/ttyUSB0`. |
| `Failed to connect to ESP32: Wrong boot mode detected` / `No serial data received` | Hold **BOOT**, start `idf.py flash`, and let go of BOOT when `Connecting....` changes to `Writing`. Still failing? Hold BOOT, tap EN, release BOOT, then flash. |
| After opening the port, the ESP32 only prints `waiting for download` | It is stuck in download mode from the DTR/RTS toggle. Press **EN** once. |
| The ESP32 resets every time QEMU starts or stops | That's normal (auto-reset circuit), and the driver resyncs on `$HELLO`. To stop the reset on close, run `stty -F /dev/ttyUSB0 -hupcl` (`start-qemu.sh --esp32` does this for you). |
| Temperature and humidity show `No data available` | The DHT22 isn't answering. Check 3V3, GND and DATA on GPIO4. A bare 4-pin sensor needs the 10 kΩ pull-up. Allow 2 s after power-up. |
| `motion` is always 1 | The PIR is still warming up (wait 60 s), or Tx is set very long. Turn Tx anticlockwise. |
| `light` barely changes | Check the divider: LDR to 3V3, 10 kΩ to GND, and the joint to GPIO34. If you swap the two parts, the meaning flips (dark = high). |
| The board won't boot after wiring something new | Check that you haven't used a strapping pin (0, 2, 5, 12, 15), especially GPIO12. Disconnect it and press EN. |

---

## 8. Safety checklist

- Wire everything **with the USB cable unplugged**.
- Double-check 3V3/VIN/GND before plugging in.
- Never put more than 3.3 V on a GPIO.
- If a part gets hot or smells, unplug the USB cable at once.
