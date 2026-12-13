// ADS1256 commands and registers (Texas Instruments ADS1255/ADS1256 datasheet, SBAS288). Everything specific to
// this ADC is here; the acquisition loop sees only AdcPort. The SPI bus, the DRDY pin, and the delay come from the
// board through SpiBus.
//
// What this driver assumes, to be confirmed on the first bench test (docs/app/SETUP.md):
// - the ADC runs from its own 7.68 MHz clock, the usual crystal on ADS1256 modules;
// - VREF is the module's reference voltage (2.5 V on common modules), set in the board's board_config.h;
// - "single-ended" inputs are measured against AINCOM, which the wiring ties to the signal ground.
#pragma once
#include <cstddef>
#include <cstdint>

#include "acquisition_core.h"

namespace tt {

class SpiBus {
 public:
  virtual ~SpiBus() = default;
  virtual void select(bool on) = 0;            // chip select (CS low while on)
  virtual uint8_t transfer(uint8_t out) = 0;   // one byte out and one byte in (SPI mode 1)
  virtual bool dataReady() = 0;                // true while the DRDY pin is low
  virtual void delayMicros(uint32_t us) = 0;
  virtual uint64_t micros64() = 0;
};

// Input multiplexer byte: "AIN0".."AIN7" (against AINCOM) or "AINp-AINn" for any two different inputs 0..7.
bool ads1256Mux(const char* input, uint8_t& mux);
// Full scale is 2 x VREF / gain. Only gains that give a whole number of millivolts are offered (the protocol
// sends full_scale_mv as a whole number); with VREF = 2500 mV that is 5000, 2500, 1250, and 625 mV.
bool ads1256Pga(long fullScale_mV, long vref_mV, uint8_t& pga);
// DRATE register code for a data rate in samples per second (whole numbers only, so 2.5 is not offered).
bool ads1256Rate(long dataRate_sps, uint8_t& drate);

class Ads1256 : public AdcPort {
 public:
  // vref_mV: the reference voltage on the module. buffer: the ADC's input buffer. With the buffer on, the inputs
  // must stay between AGND and AVDD - 2 V (0 to 3 V on a 5 V supply), so a 0 to 5 V signal needs it off.
  Ads1256(SpiBus& bus, long vref_mV, bool buffer) : bus_(bus), vref_mV_(vref_mV), buffer_(buffer) {}
  const char* model() const override { return "ads1256"; }
  int bits() const override { return 24; }
  int i2cAddress() const override { return -1; }
  bool supportsInput(const char* input) const override;
  bool supportsRange(long fullScale_mV) const override;
  bool supportsRate(long dataRate_sps) const override;
  bool present() override;
  bool convert(const char* input, long fullScale_mV, long dataRate_sps, int32_t& raw) override;
  // Sets the gain and data rate and waits for the self-calibration they start, so it happens before the stream.
  bool prepare(long fullScale_mV, long dataRate_sps) override;
  const char* filter() const override {
    return "ADS1256 digital filter at the set data rate, restarted (SYNC) for each conversion; channels converted one after another";
  }
  int selfCalibrations() const { return selfCals_; }

 private:
  bool setUp();
  void command(uint8_t cmd);
  void writeRegister(uint8_t reg, uint8_t value);
  uint8_t readRegister(uint8_t reg);
  bool waitReady(uint64_t deadline);

  SpiBus& bus_;
  long vref_mV_;
  bool buffer_;
  bool ready_ = false;     // reset and STATUS written since the last failure
  int pga_ = -1;           // what ADCON and DRATE hold now; -1 means unknown
  int drate_ = -1;
  int selfCals_ = 0;
};

}  // namespace tt
