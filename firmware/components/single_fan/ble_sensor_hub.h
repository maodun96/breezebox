#pragma once
#include "ble_sensor_driver.h"
#include "esphome/components/esp32_ble_tracker/esp32_ble_tracker.h"
#include "esphome/components/json/json_util.h"

namespace esphome::single_fan {
class Controller;
class BleSensorHub {
 public:
  explicit BleSensorHub(Controller *owner) : owner_(owner) {}
  void boot(uint32_t now) { boot_at_ = source_since_ = now; }
  void update(uint32_t now);
  void advertisement(const esp32_ble_tracker::ESPBTDevice &device);
  void pause(const char *reason);
  bool allow_calibration();
  bool command(const std::string &op, JsonObject o);
  void status(JsonObject o);
  static bool parse_config(JsonObject o, fan_core::ExtSensorConfig &out);
  bool ota{};
 private:
  struct Result {
    fan_core::ExtSensorConfig config;
    fan_core::BleSample sample;
    int rssi;
    uint32_t received;
  };
  Controller *owner_;
  std::vector<Result> results_;
  fan_core::ExtSensorConfig target_{};
  fan_core::BleSample sample_{};
  bool scanning_{}, binding_{}, listening_{}, boot_ready_{}, has_sample_{};
  uint32_t request_at_{}, boot_at_{}, sample_at_{}, source_since_{}, scan_id_{};
  uint32_t diagnostic_at_{}, reports_{}, target_reports_{}, bthome_reports_{};
  int rssi_{};
  const char *error_{""}, *scan_end_reason_{""};
  bool busy() const;
  void end_request(const char *reason);
  void reset_diagnostics(uint32_t now);
  void accept(const fan_core::BleSample &sample, int rssi, uint32_t received);
  bool bind(const fan_core::BleSample &sample, int rssi, uint32_t received);
};
}
