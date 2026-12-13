// Unit tests for the ADS1256 driver and the acquisition loop with a 24-bit ADC.
// No test framework: CHECK(cond) prints the failing line and counts it. Time is simulated (fake_board.h).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../acquisition_core.h"
#include "../../ads1256_driver.h"
#include "fake_board.h"

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond)                                                    \
  do {                                                                 \
    g_checks++;                                                        \
    if (!(cond)) {                                                     \
      g_failed++;                                                      \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
    }                                                                  \
  } while (0)

namespace {

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool isType(const std::string& line, const std::string& type) { return line.rfind("{\"v\":1,\"type\":\"" + type + "\"", 0) == 0; }
std::string req(const std::string& type, const std::string& id = "r1") { return "{\"v\":1,\"type\":\"" + type + "\",\"id\":\"" + id + "\"}"; }
long rawOf(const std::string& line) {
  std::size_t p = line.find("\"raw\":");
  return p == std::string::npos ? 0 : std::atol(line.c_str() + p + 6);
}

void testMux() {
  uint8_t m = 0;
  CHECK(tt::ads1256Mux("AIN0", m) && m == 0x08);   // AIN0 against AINCOM
  CHECK(tt::ads1256Mux("AIN7", m) && m == 0x78);
  CHECK(tt::ads1256Mux("AIN0-AIN1", m) && m == 0x01);
  CHECK(tt::ads1256Mux("AIN6-AIN7", m) && m == 0x67);
  CHECK(tt::ads1256Mux("AIN3-AIN0", m) && m == 0x30);
  m = 0x55;
  for (const char* bad : {"AIN8", "AIN0-AIN0", "AINCOM", "AIN1-", "-AIN1", "AIN10", "ain0", "", "AIN0-AIN8"}) CHECK(!tt::ads1256Mux(bad, m));
  CHECK(m == 0x55);
}

void testPgaAndRate() {
  uint8_t p = 0;
  CHECK(tt::ads1256Pga(5000, 2500, p) && p == 0);
  CHECK(tt::ads1256Pga(2500, 2500, p) && p == 1);
  CHECK(tt::ads1256Pga(1250, 2500, p) && p == 2);
  CHECK(tt::ads1256Pga(625, 2500, p) && p == 3);
  CHECK(!tt::ads1256Pga(312, 2500, p));    // 312.5 mV is not a whole number
  CHECK(!tt::ads1256Pga(4096, 2500, p));
  CHECK(tt::ads1256Pga(64, 2048, p) && p == 6);   // another reference: gain 64
  uint8_t d = 0;
  CHECK(tt::ads1256Rate(30000, d) && d == 0xF0);
  CHECK(tt::ads1256Rate(1000, d) && d == 0xA1);
  CHECK(tt::ads1256Rate(500, d) && d == 0x92);
  CHECK(tt::ads1256Rate(5, d) && d == 0x13);
  CHECK(!tt::ads1256Rate(2, d));
  CHECK(!tt::ads1256Rate(128, d));
}

void testDriver() {
  tt_test::Clock clock;
  tt_test::FakeAds1256Bus bus(clock);
  tt::Ads1256 adc(bus, 2500, false);
  int32_t raw = 0;

  CHECK(adc.present());
  CHECK(bus.resets == 1);
  CHECK((bus.reg[0] & 0x0E) == 0x04);   // self-calibration on, input buffer off
  bus.volts = [](int input, double) { return input == 0 ? 1.25 : 0.0; };
  CHECK(adc.convert("AIN0", 5000, 500, raw));
  CHECK(raw == 2097152);   // 1.25 V / 5 V * 2^23
  CHECK(bus.selfCals == 2 && adc.selfCalibrations() == 1);   // ADCON and DRATE written once, one calibration wait
  CHECK(bus.reg[1] == 0x08 && bus.reg[2] == 0x00 && bus.reg[3] == 0x92);

  CHECK(adc.convert("AIN0", 5000, 500, raw));
  CHECK(adc.selfCalibrations() == 1);   // same gain and rate: no new calibration

  bus.volts = [](int input, double) { return input == 0 ? 0.5 : input == 1 ? 1.5 : 0.0; };
  CHECK(adc.convert("AIN0-AIN1", 5000, 500, raw));
  CHECK(raw == -1677722);   // -1 V / 5 V * 2^23, rounded

  CHECK(adc.convert("AIN0-AIN1", 1250, 1000, raw));   // gain 4
  CHECK(raw == -6710886);
  CHECK(adc.selfCalibrations() == 2);

  bus.volts = [](int, double) { return 6.0; };
  CHECK(adc.convert("AIN0", 5000, 500, raw) && raw == 8388607);
  bus.volts = [](int input, double) { return input == 1 ? 6.0 : 0.0; };
  CHECK(adc.convert("AIN0-AIN1", 5000, 500, raw) && raw == -8388608);

  int32_t before = 77;
  raw = before;
  CHECK(!adc.convert("AIN9", 5000, 500, raw));
  CHECK(!adc.convert("AIN0", 4096, 500, raw));
  CHECK(!adc.convert("AIN0", 5000, 128, raw));
  CHECK(raw == before);

  // Stuck: gives up within the limit of 5 conversion periods plus 2 ms after the restart, and sets up again next time.
  bus.stuck = true;
  uint64_t t0 = clock.now_us;
  CHECK(!adc.convert("AIN0", 5000, 500, raw));
  CHECK(clock.now_us - t0 <= 5 * 2000 + 2000 + 2000 + 200);
  bus.stuck = false;
  CHECK(adc.convert("AIN0", 5000, 500, raw));
  CHECK(bus.resets == 2);

  tt::Ads1256 buffered(bus, 2500, true);
  CHECK(buffered.present());
  CHECK((bus.reg[0] & 0x0E) == 0x06);   // buffer on
}

void testAbsent() {
  tt_test::Clock clock;
  tt_test::FakeAds1256Bus bus(clock);
  bus.absent = true;
  tt::Ads1256 adc(bus, 2500, false);
  int32_t raw = 5;
  CHECK(!adc.present());
  CHECK(!adc.convert("AIN0", 5000, 500, raw));
  CHECK(raw == 5);
  bus.absent = false;
  CHECK(adc.present());
}

void testCore() {
  tt_test::Clock clock;
  tt_test::FakeAds1256Bus bus(clock);
  tt_test::FakePlatform io(clock);
  tt::Ads1256 adc(bus, 2500, false);
  tt::AcquisitionCore core(tt_test::exampleConfig1256(), adc, io);
  auto send = [&](const std::string& line) { std::string l = line + "\n"; core.receive(l.data(), l.size()); };

  send(req("get_channels"));
  CHECK(!io.lines.empty() && isType(io.lines.back(), "channels"));
  CHECK(has(io.lines.back(), "\"encoding\":\"int24\"") && !has(io.lines.back(), "int16"));
  send(req("get_settings"));
  const std::string s = io.lines.back();
  CHECK(isType(s, "settings") && has(s, "\"adc\":\"ads1256\"") && has(s, "\"bits\":24") && !has(s, "i2c_address"));
  CHECK(has(s, "\"full_scale_mv\":5000") && has(s, "\"data_rate_sps\":500") && has(s, "restarted (SYNC)"));

  send("{\"v\":1,\"type\":\"set_settings\",\"id\":\"s\",\"settings\":{\"full_scale_mv\":4096}}");
  CHECK(isType(io.lines.back(), "error"));
  send("{\"v\":1,\"type\":\"set_settings\",\"id\":\"s\",\"settings\":{\"data_rate_sps\":128}}");
  CHECK(isType(io.lines.back(), "error"));
  send("{\"v\":1,\"type\":\"set_settings\",\"id\":\"s\",\"settings\":{\"full_scale_mv\":2500,\"data_rate_sps\":1000}}");
  CHECK(isType(io.lines.back(), "settings") && has(io.lines.back(), "\"full_scale_mv\":2500"));

  bus.volts = [](int input, double) { return input == 0 ? 3.0 : 1.0; };   // 3 V is past the 2.5 V range: overrange
  io.lines.clear();
  const int calsBefore = adc.selfCalibrations();
  send(req("start_stream"));
  CHECK(adc.selfCalibrations() == calsBefore + 1);   // the new gain and rate are calibrated before the first sample
  for (int i = 0; i < 20; i++) core.poll();
  CHECK(adc.selfCalibrations() == calsBefore + 1);
  send(req("stop_stream"));
  std::vector<std::string> samples;
  for (const std::string& l : io.lines) if (isType(l, "sample")) samples.push_back(l);
  CHECK(samples.size() == 20);
  if (samples.size() == 20) {
    CHECK(has(samples[0], "\"ch\":\"force\"") && rawOf(samples[0]) == 8388607 && has(samples[0], "\"q\":[\"overrange\"]"));
    CHECK(has(samples[1], "\"ch\":\"displacement\"") && rawOf(samples[1]) == 3355443 && !has(samples[1], "\"q\""));   // 1 V / 2.5 V * 2^23
  }
}

}  // namespace

int main() {
  testMux();
  testPgaAndRate();
  testDriver();
  testAbsent();
  testCore();
  std::printf("ADS1256: %d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
