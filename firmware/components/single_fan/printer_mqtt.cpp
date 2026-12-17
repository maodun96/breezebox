#include "printer_mqtt.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include <cerrno>
#include <esp_tls.h>

namespace esphome::single_fan {
using fan_printer::Link;
static const char *const TAG = "printer_mqtt";
static constexpr const char *USERNAME = "bblp";
static constexpr int TASK_STACK = 8192;  // the TLS handshake runs on the MQTT task

void EspMqtt::start(const std::string &ip, const std::string &serial, const std::string &code) {
  stop();
  live_.clear();
  link_ = Link::CONNECTING;
  since_ = 0;
  report_topic_ = "device/" + serial + "/report";
  request_topic_ = "device/" + serial + "/request";
  const std::string uri = "mqtts://" + ip + ":" + std::to_string(fan_printer::MQTT_PORT);
  esp_mqtt_client_config_t cfg{};
  cfg.broker.address.uri = uri.c_str();
  // The printer's certificate is self-signed and has no public CA to check against, so only the encryption is used (community practice).
  cfg.broker.verification.skip_cert_common_name_check = true;
  cfg.credentials.username = USERNAME;
  cfg.credentials.authentication.password = code.c_str();
  cfg.network.reconnect_timeout_ms = fan_printer::MQTT_RECONNECT_MS;
  cfg.task.stack_size = TASK_STACK;
  client_ = esp_mqtt_client_init(&cfg);
  if (!client_) {
    link_ = Link::UNREACHABLE;
    return;
  }
  esp_mqtt_client_register_event(client_, MQTT_EVENT_ANY, &EspMqtt::handler, this);
  esp_mqtt_client_start(client_);
}
void EspMqtt::stop() {
  if (!client_) return;
  esp_mqtt_client_stop(client_);
  esp_mqtt_client_destroy(client_);
  client_ = nullptr;
  link_ = Link::IDLE;
}
fan_printer::MqttSnapshot EspMqtt::snapshot() {
  fan_printer::MqttSnapshot s;
  s.link = link_;
  s.has_report = live_.has_report;
  s.since = since_;
  s.last_report = live_.last_ms;
  s.status = live_.status();
  return s;
}
void EspMqtt::pushall() {
  static constexpr char REQUEST[] = R"({"pushing":{"sequence_id":"0","command":"pushall"}})";
  esp_mqtt_client_enqueue(client_, request_topic_.c_str(), REQUEST, sizeof(REQUEST) - 1, 0, false, true);
  pushall_at_ = millis();
}
void EspMqtt::tick(uint32_t now) {
  if (client_ && link_ == Link::CONNECTED && uint32_t(now - pushall_at_) >= fan_printer::MQTT_PUSHALL_MS) pushall();
}
void EspMqtt::handler(void *self, esp_event_base_t, int32_t, void *data) {
  static_cast<EspMqtt *>(self)->on_event(static_cast<esp_mqtt_event_handle_t>(data));
}
void EspMqtt::on_event(esp_mqtt_event_handle_t e) {
  switch (e->event_id) {
    case MQTT_EVENT_BEFORE_CONNECT:
      if (link_ == Link::CONNECTED) link_ = Link::CONNECTING;
      break;
    case MQTT_EVENT_CONNECTED:
      since_ = millis();
      link_ = Link::CONNECTED;
      esp_mqtt_client_subscribe_single(e->client, report_topic_.c_str(), 0);
      pushall();
      break;
    case MQTT_EVENT_DISCONNECTED:
      if (link_ == Link::CONNECTED) link_ = Link::CONNECTING;
      break;
    case MQTT_EVENT_DATA:
      // Large reports arrive in fragments; the scanner reads them as they come.
      if (e->current_data_offset == 0) live_.begin();
      live_.feed(e->data, e->data_len);
      if (e->current_data_offset + e->data_len >= e->total_data_len) live_.end(millis());
      break;
    case MQTT_EVENT_ERROR: {
      const auto *err = e->error_handle;
      if (!err) break;
      if (err->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED)
        link_ = Link::AUTH_FAIL;  // wrong access code
      else if (err->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
        if (err->esp_transport_sock_errno == ECONNREFUSED)
          link_ = Link::REFUSED;
        else if (err->esp_tls_last_esp_err == ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED || err->esp_tls_stack_err != 0)
          link_ = Link::TLS_FAIL;
        else
          link_ = Link::UNREACHABLE;
      }
      ESP_LOGW(TAG, "MQTT error type=%d tls=0x%x sock=%d", int(err->error_type), int(err->esp_tls_last_esp_err),
               int(err->esp_transport_sock_errno));
      break;
    }
    default:
      break;
  }
}
}  // namespace esphome::single_fan
