// ESP32 reference acquisition firmware: ADS1256 over SPI, protocol v1 over USB serial.
// Only the board-specific wiring of the pieces is here. Board facts are in include/board_config.h.
// It reads; it sends no command to the tensile tester and has no connection to its controller.
#include <Arduino.h>
#include <SPI.h>
#include <esp_random.h>
#include <esp_timer.h>

#include "acquisition_core.h"
#include "ads1256_driver.h"
#include "board_config.h"

// ===================================================================================================
// Board-specific: ESP32 (Arduino core). Everything that calls the ESP32 or Arduino (SPI, GPIO, Serial,
// esp_timer, esp_random, the efuse MAC) is in this block. Another board rewrites only this block.
// ===================================================================================================
namespace {

// SPI mode 1 (clock idle low, data read on the falling edge), most significant bit first, as the ADS1256 needs.
class EspSpiBus : public tt::SpiBus {
 public:
  void select(bool on) override {
    if (on) {
      SPI.beginTransaction(SPISettings(TT_SPI_CLOCK_HZ, MSBFIRST, SPI_MODE1));
      digitalWrite(TT_SPI_CS_PIN, LOW);
    } else {
      digitalWrite(TT_SPI_CS_PIN, HIGH);
      SPI.endTransaction();
    }
  }
  uint8_t transfer(uint8_t out) override { return SPI.transfer(out); }
  bool dataReady() override { return digitalRead(TT_DRDY_PIN) == LOW; }
  void delayMicros(uint32_t us) override { delayMicroseconds(us); }
  uint64_t micros64() override { return static_cast<uint64_t>(esp_timer_get_time()); }
};

class SerialPlatform : public tt::Platform {
 public:
  uint64_t micros64() override { return static_cast<uint64_t>(esp_timer_get_time()); }
  size_t writeRoom() override { return static_cast<size_t>(Serial.availableForWrite()); }
  void write(const std::string& line) override { Serial.write(reinterpret_cast<const uint8_t*>(line.data()), line.size()); }
};

std::string hex32(uint32_t v) {
  char buf[9];
  snprintf(buf, sizeof buf, "%08lx", static_cast<unsigned long>(v));
  return buf;
}

// Id and boot id sources. The id is stable for this chip; the boot id is new on every start.
std::string chipId() { return hex32(static_cast<uint32_t>(ESP.getEfuseMac() >> 16)); }
std::string newBootId() { return hex32(esp_random()); }

void startSerial() {
  Serial.setTxBufferSize(8192);
  Serial.begin(TT_SERIAL_BAUD);
}
void startBus() {
  pinMode(TT_SPI_CS_PIN, OUTPUT);
  digitalWrite(TT_SPI_CS_PIN, HIGH);
  pinMode(TT_DRDY_PIN, INPUT);
  SPI.begin(TT_SPI_SCLK_PIN, TT_SPI_MISO_PIN, TT_SPI_MOSI_PIN, TT_SPI_CS_PIN);
}

bool serialReadByte(uint8_t& b) {
  if (!Serial.available()) return false;
  b = static_cast<uint8_t>(Serial.read());
  return true;
}

EspSpiBus bus;
SerialPlatform platform;
// ===================================================================================================
// End of the board-specific block.
// ===================================================================================================

tt::Ads1256 adc(bus, TT_ADS1256_VREF_MV, TT_ADS1256_BUFFER != 0);
tt::AcquisitionCore* core = nullptr;

}  // namespace

void setup() {
  startSerial();
  startBus();
  tt::CoreConfig cfg;
  cfg.deviceId = std::string(TT_DEVICE_TYPE) + "-" + chipId();
  cfg.deviceType = TT_DEVICE_TYPE;
  cfg.swVersion = TT_SOFTWARE_VERSION;
  cfg.bootId = newBootId();   // new on every start, so the app notices a restart
  cfg.channels = TT_CHANNELS;
  cfg.fullScale_mV = TT_DEFAULT_FULL_SCALE_MV;
  cfg.dataRate_sps = TT_DEFAULT_DATA_RATE_SPS;
  core = new tt::AcquisitionCore(cfg, adc, platform);
  core->begin();
}

void loop() {
  uint8_t buf[128];
  size_t n = 0;
  while (n < sizeof buf && serialReadByte(buf[n])) n++;
  if (n) core->receive(reinterpret_cast<const char*>(buf), n);
  core->poll();
}
