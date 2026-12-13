// Board facts for the reference ESP32 build with an ADS1256. This is the ONLY file with pin numbers, the
// reference voltage, and which ADC input carries which signal.
//
// EVERY VALUE HERE IS AN EXAMPLE. Check each one against your own board, your ADS1256 module, and your reviewed
// wiring before use. Nothing here describes the tensile tester: its analog output pins, signal scaling, and
// grounding are not verified, and connecting it needs a reviewed interface circuit (docs/app/SETUP.md).
#pragma once

// SPI to the ADS1256. GPIO 18, 19, and 23 are the usual VSPI pins on ESP32 DevKit boards; other boards differ.
#define TT_SPI_SCLK_PIN 18
#define TT_SPI_MISO_PIN 19   // the ADS1256's DOUT
#define TT_SPI_MOSI_PIN 23   // the ADS1256's DIN
#define TT_SPI_CS_PIN 5
#define TT_DRDY_PIN 17       // the ADS1256's DRDY output, low when a result is ready
// The ADS1256 allows an SPI clock of at most a quarter of its own clock (7.68 MHz / 4 = 1.92 MHz).
#define TT_SPI_CLOCK_HZ 1800000
// The module's RESET and PDWN pins are not driven by this firmware: tie them high as the module's
// instructions say (the firmware resets the ADC with the RESET command instead).

// The reference voltage on the ADS1256 module, in millivolts. Common modules use 2.5 V. The full scale is
// 2 x VREF / gain: 5000, 2500, 1250, or 625 mV with a 2.5 V reference.
#define TT_ADS1256_VREF_MV 2500
// The ADC's input buffer. With the buffer ON (1) the inputs must stay between 0 V and AVDD - 2 V (about 3 V
// on a 5 V supply). With it OFF (0) they may use 0 V to AVDD, but the ADC then loads the source more, so a
// source with a high output impedance needs its own buffer amplifier. Decide this in the interface review.
#define TT_ADS1256_BUFFER 0

// Serial speed. A board whose USB goes through a USB-to-serial chip uses this rate; native USB ignores it.
// It must match the app (apps/tester/src/real.ts). A sample line is about 113 characters with 24-bit counts,
// so 921600 baud carries about 800 lines a second; see docs/app/SETUP.md.
#define TT_SERIAL_BAUD 921600

// Starting acquisition settings (the app can change them within what the ADS1256 supports).
// The full-scale range is the ADC's measuring range only: it does NOT allow a higher voltage on any pin.
// 500 conversions a second shared by two channels gives at most about 250 a second each (less in practice: each
// channel change restarts the ADC's filter). The app shows the rate achieved. 921600 baud carries this with room.
#define TT_DEFAULT_FULL_SCALE_MV 5000
#define TT_DEFAULT_DATA_RATE_SPS 500

// Channels: id, what the input is wired to measure, the ADS1256 input, a label.
// Inputs: "AIN0".."AIN7" (against AINCOM, tied to the signal ground) or "AINp-AINn" (differential, any two).
// The assignment below is an example. Use "voltage" as the quantity for an input that is not assigned.
#define TT_CHANNELS                                                                 \
  {                                                                                 \
    {"force", "force", "AIN0", "Force signal (example assignment, verify wiring)"}, \
    {"displacement", "displacement", "AIN1", "Displacement signal (example assignment, verify wiring)"}, \
  }

#define TT_DEVICE_TYPE "esp32-ads1256"
#define TT_SOFTWARE_VERSION "0.1.0"
