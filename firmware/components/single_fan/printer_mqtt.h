#pragma once
#include "printer_link.h"
#include <mqtt_client.h>

namespace esphome::single_fan {
// Type B link: MQTT over TLS on port 8883. The client (and its TLS buffers) exists only between start() and stop().
class EspMqtt : public fan_printer::MqttPort {
 public:
  ~EspMqtt() override { stop(); }
  void start(const std::string &ip, const std::string &serial, const std::string &code) override;
  void stop() override;
  fan_printer::MqttSnapshot snapshot() override;
  void tick(uint32_t now) override;

 private:
  static void handler(void *self, esp_event_base_t, int32_t id, void *data);
  void on_event(esp_mqtt_event_handle_t event);
  void pushall();
  esp_mqtt_client_handle_t client_{};
  std::string report_topic_, request_topic_;
  fan_printer::MqttLive live_;
  std::atomic<fan_printer::Link> link_{fan_printer::Link::IDLE};
  std::atomic<uint32_t> since_{0};
  uint32_t pushall_at_{};
};
}  // namespace esphome::single_fan
