#include "ads1256_driver.h"

#include <cstring>

namespace tt {
namespace {
// Commands
constexpr uint8_t kWakeup = 0x00;
constexpr uint8_t kRdata = 0x01;
constexpr uint8_t kRreg = 0x10;
constexpr uint8_t kWreg = 0x50;
constexpr uint8_t kSync = 0xFC;
constexpr uint8_t kReset = 0xFE;
// Registers
constexpr uint8_t kStatus = 0x00;
constexpr uint8_t kMux = 0x01;
constexpr uint8_t kAdcon = 0x02;
constexpr uint8_t kDrate = 0x03;
constexpr uint8_t kAcal = 0x04;     // STATUS: self-calibrate after any change of gain, data rate, or buffer
constexpr uint8_t kBufen = 0x02;    // STATUS: input buffer on
constexpr uint8_t kAincom = 0x08;   // MUX code for AINCOM
constexpr uint8_t kChipId = 3;      // STATUS bits 7..4 on the ADS1256 (to be confirmed on the first bench test)
// Waits from the datasheet's timing table, in microseconds at the 7.68 MHz clock, rounded up:
// t6 (50 clock periods, command to data out) and t11 (24 clock periods, SYNC to WAKEUP).
constexpr uint32_t kT6 = 7;
constexpr uint32_t kT11 = 4;

int inputNumber(const char* s, std::size_t n) {
  if (n != 4 || std::strncmp(s, "AIN", 3) != 0 || s[3] < '0' || s[3] > '7') return -1;
  return s[3] - '0';
}
}  // namespace

bool ads1256Mux(const char* input, uint8_t& mux) {
  const char* dash = std::strchr(input, '-');
  if (!dash) {
    int p = inputNumber(input, std::strlen(input));
    if (p < 0) return false;
    mux = static_cast<uint8_t>((p << 4) | kAincom);
    return true;
  }
  int p = inputNumber(input, static_cast<std::size_t>(dash - input)), n = inputNumber(dash + 1, std::strlen(dash + 1));
  if (p < 0 || n < 0 || p == n) return false;
  mux = static_cast<uint8_t>((p << 4) | n);
  return true;
}

bool ads1256Pga(long fullScale_mV, long vref_mV, uint8_t& pga) {
  for (uint8_t code = 0; code <= 6; code++) {   // gains 1, 2, 4, ..., 64
    long gain = 1L << code;
    if ((2 * vref_mV) % gain == 0 && 2 * vref_mV / gain == fullScale_mV) { pga = code; return true; }
  }
  return false;
}

bool ads1256Rate(long dataRate_sps, uint8_t& drate) {
  static const struct { long sps; uint8_t code; } kRates[] = {
    {30000, 0xF0}, {15000, 0xE0}, {7500, 0xD0}, {3750, 0xC0}, {2000, 0xB0}, {1000, 0xA1}, {500, 0x92}, {100, 0x82},
    {60, 0x72},    {50, 0x63},    {30, 0x53},   {25, 0x43},   {15, 0x33},   {10, 0x23},   {5, 0x13},
  };
  for (const auto& r : kRates)
    if (r.sps == dataRate_sps) { drate = r.code; return true; }
  return false;
}

bool Ads1256::supportsInput(const char* input) const { uint8_t m; return ads1256Mux(input, m); }
bool Ads1256::supportsRange(long fullScale_mV) const { uint8_t p; return ads1256Pga(fullScale_mV, vref_mV_, p); }
bool Ads1256::supportsRate(long dataRate_sps) const { uint8_t d; return ads1256Rate(dataRate_sps, d); }

void Ads1256::command(uint8_t cmd) {
  bus_.select(true);
  bus_.transfer(cmd);
  bus_.select(false);
}

void Ads1256::writeRegister(uint8_t reg, uint8_t value) {
  bus_.select(true);
  bus_.transfer(static_cast<uint8_t>(kWreg | reg));
  bus_.transfer(0x00);   // one register
  bus_.transfer(value);
  bus_.select(false);
}

uint8_t Ads1256::readRegister(uint8_t reg) {
  bus_.select(true);
  bus_.transfer(static_cast<uint8_t>(kRreg | reg));
  bus_.transfer(0x00);   // one register
  bus_.delayMicros(kT6);
  uint8_t v = bus_.transfer(0x00);
  bus_.select(false);
  return v;
}

bool Ads1256::waitReady(uint64_t deadline) {
  while (!bus_.dataReady()) {
    if (bus_.micros64() > deadline) return false;
    bus_.delayMicros(20);
  }
  return true;
}

// Reset, then the input buffer and self-calibration in STATUS. Checked by reading STATUS back.
bool Ads1256::setUp() {
  command(kReset);
  bus_.delayMicros(1000);
  if (!waitReady(bus_.micros64() + 50000)) return false;   // the first conversion after reset
  const uint8_t status = static_cast<uint8_t>(kAcal | (buffer_ ? kBufen : 0));
  writeRegister(kStatus, status);
  uint8_t back = readRegister(kStatus);
  if ((back >> 4) != kChipId || (back & 0x0E) != status) return false;
  pga_ = -1;
  drate_ = -1;
  return true;
}

bool Ads1256::present() {
  if (!ready_) ready_ = setUp();
  else if ((readRegister(kStatus) >> 4) != kChipId) ready_ = false;
  return ready_;
}

bool Ads1256::prepare(long fullScale_mV, long dataRate_sps) {
  uint8_t pga, drate;
  if (!ads1256Pga(fullScale_mV, vref_mV_, pga) || !ads1256Rate(dataRate_sps, drate)) return false;
  if (!ready_ && !present()) return false;
  if (pga == pga_ && drate == drate_) return true;
  // With ACAL set the ADC calibrates itself after these writes, and DRDY stays high until it is done. The
  // calibration takes several conversion periods, longest at the slowest rates; the limit here is generous.
  const uint32_t nominal = static_cast<uint32_t>(1000000L / dataRate_sps);
  writeRegister(kAdcon, pga);   // clock output off, sensor detect off, gain
  writeRegister(kDrate, drate);
  selfCals_++;
  bus_.delayMicros(kT6);
  if (!waitReady(bus_.micros64() + 20ULL * nominal + 50000)) { ready_ = false; return false; }
  pga_ = pga;
  drate_ = drate;
  return true;
}

bool Ads1256::convert(const char* input, long fullScale_mV, long dataRate_sps, int32_t& raw) {
  uint8_t mux, pga, drate;
  if (!ads1256Mux(input, mux) || !ads1256Pga(fullScale_mV, vref_mV_, pga) || !ads1256Rate(dataRate_sps, drate)) return false;
  if (!prepare(fullScale_mV, dataRate_sps)) return false;   // normally already done when the stream started
  const uint32_t nominal = static_cast<uint32_t>(1000000L / dataRate_sps);
  // One settled conversion of this input: choose it, restart the filter, and wait for DRDY.
  writeRegister(kMux, mux);
  command(kSync);
  bus_.delayMicros(kT11);
  command(kWakeup);
  // DRDY needs a moment to go high after the restart, so do not look at it straight away. The settled result
  // arrives within a few conversion periods (the datasheet's settling-time table); the limit here is generous.
  bus_.delayMicros(nominal / 4 + 5);
  if (!waitReady(bus_.micros64() + 5ULL * nominal + 2000)) { ready_ = false; return false; }
  bus_.select(true);
  bus_.transfer(kRdata);
  bus_.delayMicros(kT6);
  uint32_t v = 0;
  for (int i = 0; i < 3; i++) v = (v << 8) | bus_.transfer(0x00);
  bus_.select(false);
  raw = static_cast<int32_t>(v & 0x800000 ? v | 0xFF000000u : v);   // 24-bit two's complement
  return true;
}

}  // namespace tt
