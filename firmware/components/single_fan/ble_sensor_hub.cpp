#include "single_fan.h"
#include "esphome/core/log.h"

namespace esphome::single_fan {
using namespace fan_core;
namespace bt = esp32_ble_tracker;
static constexpr uint32_t SEARCH_MS = 10000, BIND_MS = 15000;
static constexpr uint32_t BOOT_DELAY_MS = 15000, DIAGNOSTIC_MS = 45000;
static constexpr size_t MAX_RESULTS = 12;
template<size_t N> static bool copy_field(JsonVariant value, std::array<char,N> &dest) {
  if (!value.is<const char *>()) return false;
  auto str = value.as<JsonString>();
  if (str.size() >= N || strlen(str.c_str()) != str.size()) return false;
  dest.fill(0);
  std::copy_n(str.c_str(),str.size(),dest.begin());
  return true;
}
bool BleSensorHub::parse_config(JsonObject o, ExtSensorConfig &out) {
  out.bound = true;
  return copy_field(o["driver"], out.driver) && copy_field(o["mac"], out.mac) &&
         copy_field(o["name"], out.name);
}
bool BleSensorHub::busy() const {
  return ota || owner_->provisioning_busy() || owner_->core.calibrating();
}

void BleSensorHub::advertisement(const bt::ESPBTDevice &device) {
  if ((!scanning_ && !binding_ && !listening_) || busy()) return;
  const uint32_t now = millis();
  if ((scanning_ && now - request_at_ >= SEARCH_MS) || (binding_ && now - request_at_ >= BIND_MS)) return;
  if (listening_) ++reports_;
  std::array<char, 18> mac{};
  device.address_str_to(mac.data());
  auto &core = owner_->core;
  if (binding_ && mac != target_.mac) return;
  const bool current = core.external() && mac == core.settings.ext_sensor.mac;
  if (listening_) {
    if (!current) return;
    ++target_reports_;
  }
  for (const auto &sd : device.get_service_datas()) {
    const auto uuid = sd.uuid.get_uuid();
    BleSample sample;
    if (uuid.len != ESP_UUID_LEN_16 || uuid.uuid.uuid16 != drivers[0].service_uuid) continue;
    if (listening_) ++bthome_reports_;
    if (!parse_bthome(uuid.uuid.uuid16, sd.data.data(), sd.data.size(), sample))
      continue;
    const int rssi = device.get_rssi();
    if (scanning_) {
      auto entry = std::find_if(results_.begin(), results_.end(), [&](const auto &r) { return r.config.mac == mac; });
      Result r{};
      r.config.bound = true;
      r.config.mac = mac;
      const auto &d = drivers[0];
      snprintf(r.config.driver.data(), r.config.driver.size(), "%s", d.id);
      const auto name = device.get_name().str();
      const char *previous = entry == results_.end() ? d.model_en : entry->config.name.data();
      snprintf(r.config.name.data(), r.config.name.size(), "%s", name.empty() ? previous : name.c_str());
      r.sample = sample;
      r.rssi = rssi;
      r.received = now;
      if (entry == results_.end()) results_.push_back(r);
      else *entry = r;
      std::sort(results_.begin(), results_.end(), [](const auto &a, const auto &b) { return a.rssi > b.rssi; });
      if (results_.size() > MAX_RESULTS) results_.pop_back();
    }
    if (binding_) bind(sample, rssi, now);
    else if (current) {
      accept(sample, rssi, now);
    }
    return;
  }
}

void BleSensorHub::end_request(const char *reason) {
  if (scanning_) scan_end_reason_ = reason;
  scanning_ = binding_ = false;
}

static void stop_scan_if_running() {
  auto *tracker = bt::global_esp32_ble_tracker;
  if (tracker->scan_running()) {
    ESP_LOGI("ble_sensor", "Stopping passive scan");
    tracker->stop_scan();
  }
}

void BleSensorHub::pause(const char *reason) {
  if (binding_) error_ = reason;
  end_request("stopped");
  listening_ = false;
  stop_scan_if_running();
}

bool BleSensorHub::allow_calibration() {
  if (binding_) return false;
  error_ = "";
  pause("");
  return true;
}

bool BleSensorHub::command(const std::string &op, JsonObject o) {
  auto &core = owner_->core;
  auto &s = core.settings;
  const uint32_t now = millis();
  if (ota || core.calibrating()) return false;
  if (op == "ext_scan_stop") {
    if (scanning_) { end_request("stopped"); update(now); }
    return true;
  }
  if (binding_) return false;
  error_ = "";
  if (op == "ext_scan_start" || op == "ext_bind") {
    if (owner_->provisioning_busy()) { error_ = "ble_busy"; return false; }
    if (op == "ext_scan_start") {
      end_request("stopped");
      results_.clear();
      ++scan_id_;
      scan_end_reason_ = "";
      request_at_ = now;
      scanning_ = true;
      update(now);
      return true;
    }
    ExtSensorConfig cfg{};
    if (!parse_config(o, cfg)) return false;
    if (!driver_for(cfg.driver.data())) { error_ = "unsupported"; return false; }
    if (!valid_ext(cfg)) return false;
    end_request("stopped");
    target_ = cfg;
    request_at_ = now;
    binding_ = true;
    listening_ = false;
    for (const auto &r : results_)
      if (r.config.mac == cfg.mac && now - r.received <= BIND_MS)
        return bind(r.sample, r.rssi, r.received);
    update(now);
    return true;
  }
  if (op != "ext_source" && op != "ext_unbind") return false;
  const bool unbind = op == "ext_unbind";
  if (!unbind && (!o["source"].is<unsigned>() || o["source"].as<unsigned>() > 1)) return false;
  const bool external = !unbind && o["source"].as<unsigned>() == 1;
  if (external && !s.ext_sensor.bound) return false;
  if (!unbind && external == core.external()) return true;
  auto before = s;
  s.sensor_source = external ? SensorSource::EXTERNAL : SensorSource::INTERNAL;
  if (unbind) { s.ext_sensor = {}; s.ext_handle = 0; }
  if (!owner_->save()) { s = before; error_ = "save_failed"; return false; }
  if (unbind) end_request("stopped");
  core.reset_temperature(now);
  source_since_ = now;
  if (unbind) has_sample_ = false;
  if (external && has_sample_ && now - sample_at_ <= 180000) core.sample_external(sample_, now);
  update(now);
  return true;
}

void BleSensorHub::reset_diagnostics(uint32_t now) {
  diagnostic_at_ = now;
  reports_ = target_reports_ = bthome_reports_ = 0;
}

void BleSensorHub::update(uint32_t now) {
  if (!boot_ready_ && now - boot_at_ >= BOOT_DELAY_MS) boot_ready_ = true;
  if (busy()) { pause("ble_busy"); return; }
  if (scanning_ && now - request_at_ >= SEARCH_MS) end_request("completed");
  if (binding_ && now - request_at_ >= BIND_MS) {
    error_ = "timeout";
    end_request("stopped");
  }
  auto *tracker = bt::global_esp32_ble_tracker;
  const bool background = boot_ready_ && owner_->core.external() && !scanning_ && !binding_;
  if (background && !listening_) reset_diagnostics(now);
  listening_ = background;
  if (listening_ && now - diagnostic_at_ >= DIAGNOSTIC_MS) {
    ESP_LOGW("ble_sensor", "No sample for 45 s: running=%d reports=%u target=%u bthome=%u",
             tracker->scan_running(), unsigned(reports_), unsigned(target_reports_), unsigned(bthome_reports_));
    reset_diagnostics(now);
  }
  if (scanning_ || binding_ || listening_) {
    if (tracker->get_scanner_state() == bt::ScannerState::IDLE) {
      ESP_LOGI("ble_sensor", "Starting passive scan segment");
      tracker->start_scan_if_idle();
    }
  } else {
    // A cancellation during STARTING is applied as soon as the controller reports RUNNING.
    stop_scan_if_running();
  }
}

void BleSensorHub::accept(const BleSample &sample, int rssi, uint32_t received) {
  reset_diagnostics(received);
  ESP_LOGI("ble_sensor", "Received %s at %u ms, RSSI %d dBm",
           owner_->core.settings.ext_sensor.mac.data(), unsigned(received), rssi);
  has_sample_ = true;
  sample_ = sample;
  rssi_ = rssi;
  source_since_ = sample_at_ = received;
  owner_->core.sample_external(sample, received);
}

bool BleSensorHub::bind(const BleSample &sample, int rssi, uint32_t received) {
  end_request("stopped");
  auto &core = owner_->core;
  auto before = core.settings;
  core.settings.ext_sensor = target_;
  core.settings.sensor_source = SensorSource::EXTERNAL;
  core.settings.ext_handle = 0;
  if (!owner_->save()) { core.settings = before; error_ = "save_failed"; return false; }
  const uint32_t now = millis();
  core.reset_temperature(now);
  accept(sample, rssi, received);
  update(now);
  return true;
}
void BleSensorHub::status(JsonObject o) {
  uint32_t now = millis();
  auto &core = owner_->core;
  o["supported"] = true;
  o["scanning"] = scanning_;
  o["scan_remaining"] = scanning_ ? (SEARCH_MS - std::min<uint32_t>(SEARCH_MS,now-request_at_) + 999)/1000 : 0;
  o["scan_id"] = scan_id_;
  o["scan_end_reason"] = scan_end_reason_;
  auto list = o["scan_results"].to<JsonArray>();
  for (auto &r : results_) {
    auto item = list.add<JsonObject>();
    auto *d = driver_for(r.config.driver.data());
    item["driver"] = d->id; item["model_zh"] = d->model_zh; item["model_en"] = d->model_en;
    item["mac"] = r.config.mac.data(); item["name"] = r.config.name.data(); item["rssi"] = r.rssi;
  }
  o["binding"] = binding_; o["bind_error"] = error_;
  bool fresh_session = int32_t(sample_at_ - source_since_) >= 0;
  o["state"] = !core.settings.ext_sensor.bound ? "unbound" :
    core.external() && (core.temp_fault || now-source_since_ > 180000) ? "lost" :
    !has_sample_ || (!fresh_session && now-sample_at_ > 180000) ? "connecting" :
    now-sample_at_ > 180000 ? "lost" : now-sample_at_ > 60000 ? "stale" : "ok";
  o["battery_mv"] = nullptr; o["battery_pct"] = nullptr; o["age_s"] = nullptr; o["rssi"] = nullptr;
  if (has_sample_) {
    if (sample_.mv >= 0) o["battery_mv"] = sample_.mv;
    if (sample_.pct >= 0) o["battery_pct"] = sample_.pct;
    o["age_s"] = (now-sample_at_)/1000;
    o["rssi"] = rssi_;
  }
}
}
