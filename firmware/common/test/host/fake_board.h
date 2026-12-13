// A pretend ADS1115 on a pretend I2C bus, and a pretend board, for running the firmware's own code on a
// computer. The fake follows the ADS1115 register map: a config write with the OS bit starts a conversion,
// the OS bit reads 0 until it is done, and the conversion register holds the result. Time is simulated.
// The input voltages are made up; they say nothing about any real equipment.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "../../acquisition_core.h"
#include "../../ads1115_driver.h"
#include "../../ads1256_driver.h"

namespace tt_test {

struct Clock { uint64_t now_us = 1000000; };

class FakeAds1115Bus : public tt::I2cBus {
 public:
  explicit FakeAds1115Bus(Clock& clock, uint8_t address = 0x48) : clock_(clock), address_(address) {}

  // Volts at each input (against GND), as a function of time in seconds. Index 0..3 = AIN0..AIN3.
  std::function<double(int input, double t_s)> volts = [](int input, double t_s) { return input == 0 ? 0.2 + 0.1 * t_s : input == 1 ? 0.05 * t_s : 0.0; };
  bool absent = false;       // nothing answers at the address
  bool stuck = false;        // a conversion never finishes
  int conversions = 0;
  std::vector<uint16_t> configWrites;

  bool write(uint8_t address, const uint8_t* data, std::size_t n) override {
    if (absent || address != address_ || n == 0) return false;
    pointer_ = data[0] & 0x03;
    if (n == 3 && pointer_ == 1) {
      uint16_t w = static_cast<uint16_t>((data[1] << 8) | data[2]);
      configWrites.push_back(w);
      config_ = w & 0x7FFF;
      if (w & 0x8000) start(w);
    }
    return n == 1 || n == 3;
  }
  bool read(uint8_t address, uint8_t* data, std::size_t n) override {
    if (absent || address != address_ || n != 2) return false;
    uint16_t v = pointer_ == 0 ? static_cast<uint16_t>(result_) : static_cast<uint16_t>(config_ | (busy() ? 0 : 0x8000));
    data[0] = static_cast<uint8_t>(v >> 8);
    data[1] = static_cast<uint8_t>(v & 0xFF);
    return true;
  }
  void delayMicros(uint32_t us) override { clock_.now_us += us; }
  uint64_t micros64() override { return clock_.now_us; }

 private:
  bool busy() const { return stuck || clock_.now_us < readyAt_; }
  void start(uint16_t w) {
    static const double kFs[] = {6.144, 4.096, 2.048, 1.024, 0.512, 0.256, 0.256, 0.256};
    static const int kRate[] = {8, 16, 32, 64, 128, 250, 475, 860};
    int mux = (w >> 12) & 7, pga = (w >> 9) & 7, dr = (w >> 5) & 7;
    double t = clock_.now_us / 1e6, v;
    if (mux >= 4) v = volts(mux - 4, t);
    else {
      static const int kPairs[4][2] = {{0, 1}, {0, 3}, {1, 3}, {2, 3}};
      v = volts(kPairs[mux][0], t) - volts(kPairs[mux][1], t);
    }
    double counts = std::round(v / kFs[pga] * 32768.0);
    result_ = static_cast<int16_t>(counts > 32767 ? 32767 : counts < -32768 ? -32768 : counts);
    readyAt_ = clock_.now_us + 1000000ULL / kRate[dr];
    conversions++;
  }
  Clock& clock_;
  uint8_t address_;
  uint8_t pointer_ = 0;
  uint16_t config_ = 0x0583;
  int16_t result_ = 0;
  uint64_t readyAt_ = 0;
};

// A pretend ADS1256 on a pretend SPI bus, following the datasheet's command set: RESET, WREG, RREG, SYNC, WAKEUP,
// RDATA. A WAKEUP starts one conversion of the selected inputs; DRDY (dataReady) turns true when it has settled.
// Writing ADCON or DRATE with ACAL set runs a self-calibration first. Time is simulated, and the input voltages
// are made up; they say nothing about any real equipment.
class FakeAds1256Bus : public tt::SpiBus {
 public:
  explicit FakeAds1256Bus(Clock& clock, double vref = 2.5) : clock_(clock), vref_(vref) { reset(); }

  // Volts at each input against AINCOM, as a function of time in seconds. Index 0..7 = AIN0..AIN7.
  std::function<double(int input, double t_s)> volts = [](int input, double t_s) { return input == 0 ? 0.2 + 0.1 * t_s : input == 1 ? 0.05 * t_s : 0.0; };
  bool absent = false;   // nothing answers: MISO reads 0xFF and DRDY never goes low
  bool stuck = false;    // a conversion never finishes
  int conversions = 0;
  int selfCals = 0;
  int resets = 0;
  uint8_t reg[4] = {};

  void select(bool on) override { selected_ = on; frame_.clear(); out_.clear(); }
  uint8_t transfer(uint8_t in) override {
    if (absent || !selected_) return 0xFF;
    if (!out_.empty()) { uint8_t b = out_.front(); out_.erase(out_.begin()); return b; }
    frame_.push_back(in);
    const uint8_t cmd = frame_[0];
    if (frame_.size() == 1) {
      if (cmd == 0xFE) { reset(); resets++; }
      else if (cmd == 0xFC) syncing_ = true;
      else if (cmd == 0x00 || cmd == 0xFF) { if (syncing_) start(); syncing_ = false; }
      else if (cmd == 0x01) {
        int32_t v = result_;
        out_ = {static_cast<uint8_t>((v >> 16) & 0xFF), static_cast<uint8_t>((v >> 8) & 0xFF), static_cast<uint8_t>(v & 0xFF)};
      }
    } else if ((cmd & 0xF0) == 0x50 && frame_.size() == 3) {
      uint8_t r = cmd & 0x0F;
      if (r == 0) reg[0] = static_cast<uint8_t>(0x30 | (frame_[2] & 0x0E));
      else if (r < 4) reg[r] = frame_[2];
      if ((r == 2 || r == 3) && (reg[0] & 0x04)) { selfCals++; readyAt_ = clock_.now_us + 4 * period(); }
    } else if ((cmd & 0xF0) == 0x10 && frame_.size() == 2) {
      uint8_t r = cmd & 0x0F;
      uint8_t v = r == 0 ? static_cast<uint8_t>((reg[0] & 0xFE) | (dataReady() ? 0 : 1)) : r < 4 ? reg[r] : 0;
      out_ = {v};
    }
    return 0;
  }
  bool dataReady() override { return !absent && !stuck && clock_.now_us >= readyAt_; }
  void delayMicros(uint32_t us) override { clock_.now_us += us; }
  uint64_t micros64() override { return clock_.now_us; }

  double gain() const { int c = reg[2] & 7; return c == 7 ? 64 : static_cast<double>(1 << c); }

 private:
  uint64_t period() const {
    static const struct { uint8_t code; double sps; } kRates[] = {
      {0xF0, 30000}, {0xE0, 15000}, {0xD0, 7500}, {0xC0, 3750}, {0xB0, 2000}, {0xA1, 1000}, {0x92, 500}, {0x82, 100},
      {0x72, 60}, {0x63, 50}, {0x53, 30}, {0x43, 25}, {0x33, 15}, {0x23, 10}, {0x13, 5}, {0x03, 2.5}};
    for (const auto& r : kRates) if (r.code == reg[3]) return static_cast<uint64_t>(1e6 / r.sps);
    return 33;
  }
  void reset() { reg[0] = 0x31; reg[1] = 0x01; reg[2] = 0x20; reg[3] = 0xF0; readyAt_ = clock_.now_us + 600; syncing_ = false; }
  void start() {
    double t = clock_.now_us / 1e6;
    int p = reg[1] >> 4, n = reg[1] & 0x0F;
    auto at = [&](int i) { return i == 8 ? 0.0 : volts(i, t); };
    double counts = std::round((at(p) - at(n)) / (2 * vref_ / gain()) * 8388608.0);
    result_ = static_cast<int32_t>(counts > 8388607 ? 8388607 : counts < -8388608 ? -8388608 : counts);
    readyAt_ = clock_.now_us + period() + 100;   // one conversion period plus a little, for the restarted filter
    conversions++;
  }
  Clock& clock_;
  double vref_;
  bool selected_ = false;
  bool syncing_ = false;
  std::vector<uint8_t> frame_, out_;
  int32_t result_ = 0;
  uint64_t readyAt_ = 0;
};

class FakePlatform : public tt::Platform {
 public:
  explicit FakePlatform(Clock& clock) : clock_(clock) {}
  std::size_t room = 1 << 20;   // set to 0 to make the line to the computer "full"
  std::function<void(const std::string&)> onWrite = [](const std::string&) {};
  std::vector<std::string> lines;
  bool keep = true;
  uint64_t micros64() override { return clock_.now_us; }
  std::size_t writeRoom() override { return room; }
  void write(const std::string& line) override {
    if (keep) lines.push_back(line);
    onWrite(line);
  }

 private:
  Clock& clock_;
};

inline tt::CoreConfig exampleConfig(const std::string& bootId = "b0000001") {
  tt::CoreConfig c;
  c.deviceId = "host-0001";
  c.deviceType = "esp32-host-test";
  c.swVersion = "0.1.0";
  c.bootId = bootId;
  c.channels = {{"force", "force", "AIN0", "Force signal (test)"}, {"displacement", "displacement", "AIN1", "Displacement signal (test)"}};
  c.fullScale_mV = 4096;
  c.dataRate_sps = 128;
  return c;
}

// The same two example channels for a board with the ADS1256: 2 x 2.5 V reference = 5000 mV full scale, 500 per second.
inline tt::CoreConfig exampleConfig1256(const std::string& bootId = "b0000001") {
  tt::CoreConfig c = exampleConfig(bootId);
  c.deviceType = "esp32-ads1256-host-test";
  c.fullScale_mV = 5000;
  c.dataRate_sps = 500;
  return c;
}

}  // namespace tt_test
