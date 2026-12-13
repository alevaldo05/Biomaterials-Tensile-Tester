# Setup: from the acquisition board to a recorded test

Status: draft. The reference firmware's code has been compiled and tested on a computer with a pretend ADS1115 and a pretend ADS1256. It has **not** been run on an ESP32, neither ADC's wiring has been tried, and nothing has been connected to the tensile tester.

The measurement path this project plans is:

verified machine analog outputs → reviewed conditioning and protection circuit → ADC (ADS1256, 24-bit, SPI; or ADS1115, 16-bit, I²C) → ESP32 → USB serial → Windows computer → the app in Chrome.

There is one board folder for each ADC: `firmware/esp32-ads1256/` and `firmware/esp32-ads1115/`. The ADS1256 is the planned choice for the analog route: it measures a 0–5 V signal on a 5 V supply without a divider, has 24-bit resolution, and switches between channels quickly. The ADS1115 folder stays for bench practice and as a fallback. See [The ADS1256 board](#the-ads1256-board) below.

The tester's own controller moves the crosshead. The app and the firmware only read.

## What is not known, and must be verified before connecting the tester

- Which connector and pins on the tester carry an analog output, and what each one means.
- The signal range and scaling of each output (a nominal 0–5 V is mentioned in the project documents; that does not say which pins carry it or whether a given circuit is compatible).
- How the tester's signal ground relates to the computer's ground and the board's ground.
- Any computer-control protocol. The app has no machine control and sends nothing to the tester.
- Reported by the owner: the crosshead is driven by an 80 V DC motor (not yet verified). See [TESTER-INTERFACE.md](TESTER-INTERFACE.md).

Nothing in this repository assumes any of these. Do not connect the tester until the interface circuit and the pinout have been reviewed.

## Electrical restrictions

- **ADC input limits.** Each ADC's allowed input voltage on every analog pin is set by its supply voltage and its datasheet (the absolute maximum is a little beyond the supply rails). Exceeding it can damage the ADC and the board. For the ADS1256, see also its input buffer below.
- **A wider range is not permission for a higher voltage.** The programmable full-scale setting (for example ±6.144 V) only sets what the ADC can measure. It never allows a pin voltage above the supply limits. With a 3.3 V supply, the usable input is limited by the 3.3 V supply even on the ±6.144 V setting.
- **I²C logic levels and pull-ups.** The ESP32's pins are 3.3 V and are not 5 V tolerant. Power the ADS1115 so its I²C levels match, and check that SDA and SCL have pull-up resistors to 3.3 V (many breakout boards already have them; several boards in parallel can make the combined pull-up too strong).
- **Not isolation.** A voltage divider, a differential input, or a buffer does not isolate the computer from the tester. If the tester's outputs are not referenced to a safe, known ground, an isolation stage is needed. That belongs in the reviewed interface circuit.
- **Reviewed interface circuit.** Connection to the tester requires a circuit (protection, scaling, and isolation as needed) that has been designed against the verified pinout and reviewed in the laboratory. The circuit requirements and the review record are in [TESTER-INTERFACE.md](TESTER-INTERFACE.md).

## Where each thing is configured

| What | Where | Notes |
|---|---|---|
| I²C pins (SDA, SCL), I²C speed | `firmware/esp32-ads1115/include/board_config.h` | Example values for an ESP32 DevKit (GPIO 21 and 22). Check your board. |
| ADS1115 address | `board_config.h` | Set by the ADS1115's ADDR pin: 0x48 (GND), 0x49 (VDD), 0x4A (SDA), 0x4B (SCL). |
| Which input carries which signal; single-ended or differential | `board_config.h` (`TT_CHANNELS`) | The force/displacement assignment there is an example. Use `"voltage"` for an input that is not assigned. |
| Serial speed | `board_config.h` (`TT_SERIAL_BAUD`) and `apps/tester/src/real.ts` (`SERIAL_BAUD`) | Both 921600. They must match. |
| Starting range and conversion rate | `board_config.h` | The app can change both in its Device step, within what the board's ADC supports. |
| ADS1256: SPI pins, DRDY pin, reference voltage, input buffer | `firmware/esp32-ads1256/include/board_config.h` | Example values; see [The ADS1256 board](#the-ads1256-board). |
| USB driver | Windows | Many ESP32 boards use a CP210x or CH340 USB-to-serial chip. Windows usually installs its driver; if no COM port appears, install the chip maker's driver. Boards with native USB need none. |
| Conditioning circuit (gain and offset between the tester output and the ADC input) | The device profile in the app's setup file | Describes the reviewed circuit. A changed circuit needs a new profile. |
| Calibration (volts at the tester output → N or mm) | Calibration records in the app's setup file | Made on real equipment. Without one, the app shows volts only and calculates no force, stress, or strain. |

## Build and upload the reference firmware

On a computer with PlatformIO installed (`pip install platformio`, or the PlatformIO extension for VS Code):

```bash
cd firmware/esp32-ads1115
```

```bash
pio run -e esp32dev
```

```bash
pio run -e esp32dev -t upload
```

The first build downloads the ESP32 toolchain from the PlatformIO registry. (In the cloud session used to write this, that download was blocked. The `firmware-build` job in `.github/workflows/app.yml` compiled it on GitHub with `espressif32` 8.0.0, which is now pinned in `platformio.ini`; that shows only that it builds and links, not that it works on a board.)

For the ADS1256 board, use `cd firmware/esp32-ads1256` instead.

To build and test the firmware's portable code on a computer, with a pretend ADS1115 and a pretend ADS1256 (needs a C++ compiler):

```bash
bash firmware/common/test/host/build-and-test.sh
```

`npm test` also runs the app's connection and recorder against this host build (`packages/recording/test/firmware.test.ts`).

## Adding another board

The checks do not name a board. Every `firmware/<name>/platformio.ini` is built by the `firmware-build` job (all its environments, compile only), so a new board needs no change to the workflow.

The protocol, acquisition loop, and the ADS1115 and ADS1256 drivers are shared in `firmware/common/`; a board folder holds only its `platformio.ini`, `include/board_config.h`, and `src/main.cpp`. The steps are in [firmware/README.md](../../firmware/README.md): copy the ESP32 folder, rewrite the chip-specific block in `main.cpp`, edit `board_config.h` (examples until checked against the real wiring, including `TT_DEVICE_TYPE`), and pin the platform. The firmware must speak protocol v1 ([PROTOCOL.md](PROTOCOL.md)) and only read: it sends raw counts and no command to the tester. A green build proves only that it compiles and links. The Pico plan is in [GUIDE-pico.md](GUIDE-pico.md); nothing there has been built.

## Throughput

A sample line is about 110 characters. At the default 128 conversions per second that is about 14,000 characters per second, more than 115200 baud carries (about 11,500), which is why the reference uses 921600 baud. At the ADS1115's fastest setting (860 per second) even 921600 baud is close to its limit: the firmware then drops samples it cannot send, counts them, and keeps numbering them, so the app records exactly where the gap is. The real rate is also lower than the setting, because each single-shot conversion includes the time to start it and read it; the app shows the rate actually achieved.

With the ADS1256 the counts are 24-bit, so a sample line is about 113 characters and 921600 baud carries about 800 lines a second. The ADS1256 board starts at 500 conversions per second (at most about 250 per channel with two channels, less in practice because each channel change restarts the ADC's filter). Its faster settings (up to 30,000 per second) produce more lines than the link carries; the firmware then drops, counts, and numbers them in the same way.

## The ADS1256 board

Status: written and tested on a computer with a pretend ADS1256 only. Never run on a board. The driver follows the ADS1255/ADS1256 datasheet (Texas Instruments, SBAS288); confirm the points below on the first bench test.

- **Module.** The firmware assumes the common ADS1256 module layout: a 7.68 MHz crystal, a 2.5 V reference, a 5 V analog supply (AVDD), and 3.3 V logic (DVDD) so its SPI pins match the ESP32. Check your module's schematic; if its logic runs at 5 V, it needs level shifting before the ESP32.
- **Range.** Full scale is ±2 × VREF / gain: 5000, 2500, 1250, or 625 mV with a 2.5 V reference (`TT_ADS1256_VREF_MV`). Single-ended inputs (`"AIN0"`…`"AIN7"`) are measured against AINCOM, which the wiring ties to the signal ground.
- **Input buffer.** With the buffer on, the inputs must stay between 0 V and AVDD − 2 V (about 3 V). A 0–5 V signal therefore needs it off (`TT_ADS1256_BUFFER 0`, the default). With the buffer off the ADC loads the source more, so a source with a high or unknown output impedance needs a buffer amplifier in the reviewed interface circuit.
- **Pins.** SPI (SCLK, DOUT → MISO, DIN → MOSI, CS) and DRDY are set in `board_config.h` (examples for an ESP32 DevKit). The firmware does not drive RESET or PDWN; tie them high as the module's instructions say. The SPI clock is at most 1.92 MHz (a quarter of the ADC's 7.68 MHz clock); the example uses 1.8 MHz.
- **Self-calibration.** The ADC calibrates itself after each change of gain or data rate. The firmware does this when the stream starts, so the calibration time is not counted in the first sample's time.
- **Chip check.** The firmware resets the ADC and reads its STATUS register, expecting the chip ID 3 there. If a real ADS1256 reports something else, the app shows "The ADC is not responding"; record that on the bench record.

## Connecting in the app

1. Plug the board in. In Chrome, open the app and press **Connect** in the Connection part of the Test screen's quick settings panel (also on the Device screen).
2. **Connection:** press Connect and pick the port in the browser's own box. The app never opens a port by itself. When an ESP32 board opens, it may restart and print a few unreadable start-up lines; the app skips them and counts them.
3. **Device:** the app asks the board who it is (the `hello` reply) and checks the protocol version, the channels, and the settings. A USB name alone is not accepted.
4. **Calibration:** load the setup file (device profile and calibration records). A calibration is used only if the whole signal path matches the one it was made with (device type, ADC, range, input, conditioning circuit). After any change to the hardware or the signal path, the calibration has to be reviewed; it is never carried over because a new board uses the same channel names.
5. Without calibration you can still record voltages only (tick "Record voltages only"); such a session never shows force, stress, or strain.
6. Enter the specimen and dimensions, press **Start recording**, then start the test on the tester's own controller.

A step-by-step wiring sheet for a first bench test (ESP32, ADS1115, a potentiometer as the voltage source, the tester not connected) is in [BREADBOARD-TEST.md](BREADBOARD-TEST.md).

## First connection: bench record

Use this sheet the first time a board is connected to the app. **The tester stays disconnected.** Use a bench voltage source (a lab supply or a battery with a divider that someone has reviewed) kept inside the ADS1115's allowed input range for your supply, and read it with a reference meter. This sheet does not say what voltages, pins, or circuits are right; those come from the reviewed interface design. It records what happened, so nothing is assumed.

Fill in the top and each row; leave a row blank if it was not tried. The same sheet is in the app (Help → Records to fill in), where it can be downloaded as CSV or printed.

| Item | Entry |
|---|---|
| Date, person | |
| Board, ADC module (ADS1256 or ADS1115), firmware commit | |
| Windows and app versions (`Help` / installer name) | |
| Bench source and meter used (names, not settings from the tester) | |
| Who reviewed the wiring before power-up, and when | |

| # | Check | Result / notes |
|---|---|---|
| 1 | Board powers up; the app lists its USB serial port; Connect works | |
| 2 | The device identifies itself (`hello`): type, protocol version, boot id shown in the app | |
| 3 | Channels and settings shown match the firmware's `board_config.h` | |
| 4 | Status bar shows Device connected, Data arriving; sample rate seen vs. requested | |
| 5 | With the source at a fixed, metered value: the volts shown vs. the meter reading (write both numbers) | |
| 6 | Two or three other metered values inside the range (write each pair); note any difference that grows with the value | |
| 7 | Recording 1 minute: sample count, gaps or repeated numbers reported by the app | |
| 8 | Unplug the USB cable during a recording: what the app shows; what is saved on this computer; what Recover offers | |
| 9 | Plug back in and connect again: the app reconnects only after you press Connect; boot id changes | |
| 10 | Software baseline taken: the app says it is not a calibration or a tare | |
| 11 | Calibration check with known weights is **not** done here (no force sensor on the bench) | |
| 12 | Read force: with no calibration the app shows volts only | |

Afterwards: copy anything that failed into `docs/app/FEATURE-STATUS.md`, and keep this sheet with the lab's records. Connecting the tester is a separate step that needs the verified pinout and a reviewed circuit (see above); an advisor should review before that step.

## Problems and what they mean

| The app says | Usually means |
|---|---|
| The browser was not allowed to use the port | Choose the port again and allow access. |
| The port is already in use | Another program (a serial monitor, another tab) has it open. Close it. |
| The port could not be opened | Cable, power, or a missing USB driver for the board's USB chip. |
| The device did not identify itself | Wrong port, a board without this firmware, or a different serial speed. |
| Incompatible protocol | The firmware and the app speak different protocol versions. Update one of them. |
| The ADC is not responding | ADS1115: check its power, the SDA/SCL wiring and pull-ups, and the address in `board_config.h`. ADS1256: check its 5 V and 3.3 V supplies, the SPI and DRDY wiring against `board_config.h`, and that the module's RESET and PDWN pins are high. |
| A channel is missing | `TT_CHANNELS` in `board_config.h` does not include a force and a displacement channel. |

## Other boards

- Raspberry Pi Pico: [GUIDE-pico.md](GUIDE-pico.md).
- Raspberry Pi computer running a service: [GUIDE-raspberry-pi-service.md](GUIDE-raspberry-pi-service.md).

The protocol is described in [PROTOCOL.md](PROTOCOL.md).
