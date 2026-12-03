# Hardware reference — Waveshare ESP32-S3-Touch-AMOLED-1.75C

The board Pharos targets, the pin map it uses, and what has and has not been
confirmed on real hardware. An unverified constant that looks confident costs
somebody a bring-up session; one marked `VERIFY` costs nobody anything, so
this page is honest about the difference.

## The board

| | |
|--|--|
| MCU | ESP32-S3R8, dual Xtensa LX7 @ 240 MHz, 512 KB SRAM |
| PSRAM | 8 MB octal, stacked |
| Flash | 16 MB |
| Display | 1.75″ AMOLED, **466×466**, driver **CO5300**, QSPI |
| Touch | **CST9217** capacitive, I²C |
| IMU | **QMI8658** 6-axis (accel + gyro), I²C |
| Audio | **ES8311** codec + **ES7210** echo/ADC, dual-mic array, I²S |
| PMU | **AXP2101** |
| Battery | 3.7 V Li, MX1.25 header |
| USB | Type-C |
| Buttons | BOOT + PWR (PWR via AXP2101) |

Sources: Waveshare wiki & "Resources and Documents", the schematic PDF, the
managed component `waveshare/esp32_s3_touch_amoled_1_75c` (`^3.0.0`), and the
board's ESPHome definition (used to cross-check the buses).

## Pin map

> [!IMPORTANT]
> **The Waveshare managed component owns the pin map, and Pharos uses it.**
> `managed_components/waveshare__esp32_s3_touch_amoled_1_75c/include/bsp/esp32_s3_touch_amoled_1_75c.h`
> defines `BSP_I2C_SDA/SCL`, the QSPI display pins, the touch lines and the I2S
> pins for this exact board. Pharos must never define anything in the `BSP_*`
> namespace — an earlier version of `board_pins.h` did, and it collided the
> moment the real BSP was enabled (`error: 'BSP_I2C_SCL' redefined`). Two
> sources of truth for a pin number is one too many.
>
> [`components/pharos_bsp/include/board_pins.h`](../components/pharos_bsp/include/board_pins.h)
> now holds only the board facts the vendor header does not answer, in the
> `PHAROS_BOARD_*` namespace, plus this table for humans to read.

The table below is a **reference**, cross-checked against the ESPHome board
definition and the vendor header.

### Confirmed

| Signal | GPIO | Signal | GPIO |
|--------|-----:|--------|-----:|
| I²C SDA | 15 | I²C SCL | 14 |
| QSPI CS | 12 | QSPI CLK | 38 |
| QSPI D0 | 4 | QSPI D1 | 5 |
| QSPI D2 | 6 | QSPI D3 | 7 |
| LCD reset | 39 | Touch INT | 11 |
| Touch reset | 40 | I²S MCLK | 42 |
| I²S BCLK | 9 | I²S WS | 45 |
| I²S DOUT (codec) | 8 | I²S DIN (mic) | 10 |
| Speaker enable | 46 | AXP2101 addr | 0x34 |

### Settled on the board

| Item | How it was settled |
|------|--------------------|
| Display and touch | Running. Pharos brings the panel up itself from the vendor component's public pieces, in an order that never shows an undrawn panel; the vendor component owns the pins and the touch address. |
| PMU | AXP2101 answers at 0x34 and is identified by its chip ID. Battery level, charging and external power are live readings. |
| IMU | QMI8658 is found by its identity register at 0x6A or 0x6B; the driver tries both. |
| Speaker and microphones | Working through the vendor component, which owns the codec addresses. |

### Still open

| Item | Assumed | Why it is open |
|------|---------|----------------|
| Battery capacity | 500 mAh | The MX1.25 pack varies. `PHAROS_BOARD_BATTERY_MAH` is marked `VERIFY`, and nothing on the device turns it into a runtime figure. |
| LCD TE line, PMU IRQ line | unused | Neither is used by the firmware, so neither has been checked. |
| microSD slot | **absent** | The 1.75C is not documented with one and nothing in the firmware looks for one. |
| Discrete RTC | **absent** | None is named for this board and none is probed for. There is no wall clock: times on the glass are ages ("5m ago"), not dates. |

## Storage

Settings live in NVS. A separate 8.9 MB flash partition named `evidence` is
reserved in [`partitions.csv`](../partitions.csv), kept apart from the app and
NVS so that a settings reset could never touch evidence and an evidence wipe
could never risk the firmware. **Nothing mounts or writes it yet**: the device
keeps no record of what it hears. See [ROADMAP.md](ROADMAP.md).

## Radio reality

The ESP32-S3 radio is **2.4 GHz only**. It cannot hear 5 GHz or 6 GHz, where
most modern office and home traffic now lives. This is not a firmware limitation
Pharos can lift; it is the silicon. The Spectrum lens states it plainly, and
no verdict is allowed to imply coverage the antenna does not have.

One receiver, one antenna: the device hears one channel at a time and hops to
cover the band. That single fact is the origin of the entire confidence-ceiling
model in [DESIGN.md](DESIGN.md) §5.

## Checking a board

Bring-up is done for the board this page describes. For a new unit, or a board
revision:

1. `idf.py set-target esp32s3 && idf.py build flash monitor`.
2. The boot banner should list every lens with its declared powers, report
   `display=1 touch=1 pmu=1`, and say `transmit fence clean`.
3. `diag` on the serial console prints the board, display, radio and fence
   state. `imu` says whether the motion sensor answered, and `air` gives the
   radio's own measurements.
4. `tools/check_tx_fence.sh build/pharos.elf` audits the image you just built.

If something on a revision differs, record it in the tables above and in
`board_pins.h` in the same commit.
