#pragma once
// Printer adapters (spec 3, 5): type A over HTTP polling, type B over MQTT, probing, and the unified status.
#include "printer_net.h"

namespace fan_printer {
// Link state of the type B client, written from the MQTT task.
// AUTH_FAIL: the broker refused the login. REFUSED: nothing accepted the TCP connection (reported as "auth" too, spec 3.1).
enum class Link : uint8_t { IDLE, CONNECTING, CONNECTED, AUTH_FAIL, REFUSED, UNREACHABLE, TLS_FAIL };
struct MqttSnapshot {
  Link link{Link::IDLE};
  bool has_report{};
  uint32_t since{}, last_report{};  // when the link last came up, when the last report arrived
  PrinterStatus status;
};
class MqttPort {
 public:
  virtual ~MqttPort() = default;
  virtual void start(const std::string &ip, const std::string &serial, const std::string &code) = 0;
  virtual void stop() = 0;
  virtual MqttSnapshot snapshot() = 0;
  virtual void tick(uint32_t) {}  // called every loop while a type B printer is configured
};

struct ProbeFan {
  std::string id;
  int pct{};
  bool suggested{};
};
struct ProbeResult {
  enum class R : uint8_t { NONE, HTTP, MQTT, NOT_FOUND, UNSUPPORTED, NO_FANS } result{R::NONE};
  std::string ip, name;
  uint16_t port{};
  std::vector<ProbeFan> fans;
};

class PrinterManager {
 public:
  PrinterManager(HttpFetch &fetch, MqttPort &mqtt, bool mqtt_supported = true)
      : fetch_(fetch), mqtt_(mqtt), mqtt_supported_(mqtt_supported), scan_(&PrinterManager::on_value, this) {}
  // Outputs
  Conn conn() const { return conn_; }
  Err error() const { return conn_ == Conn::ONLINE ? Err::NONE : err_; }
  const std::string &name() const { return name_; }
  const PrinterConfig &config() const { return cfg_; }
  bool probing() const { return probing_; }
  uint32_t probe_id() const { return probe_id_; }
  const ProbeResult &probe_result() const { return probe_; }
  // fan_pct and progress are unreadable (-1) unless online.
  PrinterStatus status() const {
    PrinterStatus s = status_;
    if (!s.online) s.fan_pct = s.progress = -1;
    return s;
  }

  void apply(const PrinterConfig &cfg, uint32_t now) {
    cancel_probe_only();
    stop_link();
    cfg_ = cfg;
    reset_state();
    if (cfg_.kind == Kind::NONE) return;
    conn_ = Conn::CONNECTING;
    next_poll_ = now;
    if (cfg_.kind == Kind::MQTT) mqtt_.start(cfg_.ip, cfg_.serial, cfg_.code);
  }
  void remove() { apply(PrinterConfig{}, 0); }
  // Same printer, new fan list (spec 7.6 D24): the link, the status and the running poll stay as they are.
  void update_fans(const std::vector<std::string> &fans) { cfg_.fans = fans; }
  // Starts (or restarts) the async probe of spec 3.1.
  void probe(const std::string &ip, uint32_t now) {
    cancel_probe_only();
    probe_ = ProbeResult{};
    probe_.ip = ip;
    probing_ = true;
    ++probe_id_;
    probe_started_ = now;
    port_index_ = 0;
    tcp_seen_ = false;
    if (cfg_.kind == Kind::HTTP) fetch_.cancel();
    request_ = Req::NONE;
    next_probe_port(now);
  }
  void poll(uint32_t now) {
    if (probing_) return poll_probe(now);
    if (cfg_.kind == Kind::HTTP) poll_http(now);
    if (cfg_.kind == Kind::MQTT) poll_mqtt(now);
  }

 private:
  HttpFetch &fetch_;
  MqttPort &mqtt_;
  bool mqtt_supported_;
  PrinterConfig cfg_;
  Conn conn_{Conn::NONE};
  Err err_{Err::NONE};
  PrinterStatus status_;
  std::string name_;
  // type A polling
  enum class Req : uint8_t { NONE, INFO, STATUS, LIST, SPEEDS } request_{Req::NONE};
  uint32_t next_poll_{}, fails_{};
  bool need_info_{true}, ever_ok_{};
  bool need_minimums_{true};
  PinFanMinimums minimums_;  // retained for the configured HTTP printer only
  // probing
  bool probing_{}, tcp_seen_{}, mqtt_probe_{};
  uint32_t probe_id_{}, probe_started_{};
  unsigned port_index_{};
  ProbeResult probe_;
  // reply accumulator shared by all request kinds
  struct Acc {
    bool has_state{}, has_job{};
    Job job{Job::IDLE};
    double sdcard{-1}, display{-1};
    std::string hostname;
    std::vector<double> fan_values;  // aligned with the fan id list in use, NAN when absent
    PinFanMinimums minimums;
  } acc_;
  std::vector<std::string> list_;  // fan object ids being read
  std::vector<std::string> found_; // fan objects discovered by /printer/objects/list
  JsonScan scan_;

  void reset_state() {
    conn_ = cfg_.kind == Kind::NONE ? Conn::NONE : Conn::CONNECTING;
    err_ = Err::NONE;
    status_ = PrinterStatus{};
    name_.clear();
    request_ = Req::NONE;
    fails_ = 0;
    need_info_ = true;
    need_minimums_ = true;
    minimums_ = {};
    ever_ok_ = false;
  }
  void stop_link() {
    fetch_.cancel();
    request_ = Req::NONE;
    mqtt_.stop();
  }
  void cancel_probe_only() {
    if (!probing_) return;
    probing_ = false;
    end_probe();
  }
  // The probe client replaced the configured type B client; bring that one back.
  void end_probe() {
    fetch_.cancel();
    request_ = Req::NONE;
    if (!mqtt_probe_) return;
    mqtt_probe_ = false;
    mqtt_.stop();
    if (cfg_.kind == Kind::MQTT) mqtt_.start(cfg_.ip, cfg_.serial, cfg_.code);
  }

  static void on_value(void *self, const JsonScan &j) { static_cast<PrinterManager *>(self)->value(j); }
  void value(const JsonScan &j) {
    double v;
    if (j.path_len() == 2 && !j.in_array() && j.key_is(0, "result")) {  // /printer/info
      if (j.key_is(1, "state") && j.is_string()) acc_.has_state = true;
      if (j.key_is(1, "hostname") && j.is_string()) acc_.hostname = j.value();
    } else if (j.path_len() == 2 && j.in_array() && j.key_is(0, "result") && j.key_is(1, "objects") && j.is_string()) {
      if (is_fan_object(j.value()) && found_.size() < PROBE_MAX_FANS) found_.push_back(j.value());
    } else if (j.path_len() == 4 && j.key_is(0, "result") && j.key_is(1, "status")) {  // /printer/objects/query
      const char *object = j.key(2), *field = j.key(3);
      if (!std::strcmp(object, "print_stats") && !std::strcmp(field, "state") && j.is_string()) {
        acc_.has_job = true;
        acc_.job = job_from_klipper(j.value());
      } else if (!std::strcmp(object, "gcode_macro PRINTER_PARAM")) {
        if (!j.is_string() && !j.in_array() && parse_number(j.value(), v)) acc_.minimums.set(field, v);
      } else if (!std::strcmp(field, "progress") && parse_number(j.value(), v)) {
        if (!std::strcmp(object, "virtual_sdcard")) acc_.sdcard = v;
        if (!std::strcmp(object, "display_status")) acc_.display = v;
      } else if (parse_number(j.value(), v)) {
        for (size_t i = 0; i < list_.size(); i++)
          if (list_[i] == object && !std::strcmp(field, fan_field(list_[i]))) acc_.fan_values[i] = v;
      }
    }
  }
  void begin_get(Req kind, uint16_t port, const std::string &path, uint32_t now) {
    request_ = kind;
    acc_ = Acc{};
    acc_.fan_values.assign(list_.size(), NAN);
    scan_.reset();
    fetch_.start(cfg_.kind == Kind::NONE || probing_ ? probe_.ip : cfg_.ip, port, path, scan_, now);
  }
  std::string query_path(bool include_minimums) const {
    std::string path = "/printer/objects/query?print_stats=state&virtual_sdcard=progress&display_status=progress";
    for (const auto &id : list_) path += "&" + url_encode(id) + "=" + fan_field(id);
    if (include_minimums) path += "&gcode_macro%20PRINTER_PARAM=fan0_min,fan1_min,fan2_min";
    return path;
  }
  static bool reply_ok(const FetchResult &r, const JsonScan &scan) {
    return r.res == FetchResult::Res::OK && r.http_status == 200 && scan.ok();
  }

  // ---- type A polling
  void fail(Err e) {
    err_ = e;
    if (++fails_ >= HTTP_OFFLINE_FAILS) {
      conn_ = Conn::OFFLINE;
      status_.online = false;
    }
  }
  void poll_http(uint32_t now) {
    if (request_ != Req::NONE) {
      FetchResult r;
      if (!fetch_.poll(now, r)) return;
      const Req done = request_;
      request_ = Req::NONE;
      const bool ok = reply_ok(r, scan_);
      if (done == Req::STATUS && need_minimums_) {
        need_minimums_ = false;
        if (ok) minimums_ = acc_.minimums;
      }
      if (!ok) return fail(r.res == FetchResult::Res::OK ? Err::BAD_REPLY : Err::UNREACHABLE);
      if (done == Req::INFO) {
        if (!acc_.has_state) return fail(Err::BAD_REPLY);
        name_ = acc_.hostname;
        need_info_ = false;
        next_poll_ = now;  // read the job right away
      } else {
        if (!acc_.has_job) return fail(Err::BAD_REPLY);
        status_.online = true;
        conn_ = Conn::ONLINE;
        fails_ = 0;
        ever_ok_ = true;
        err_ = Err::NONE;
        status_.job = acc_.job;
        const double progress = acc_.sdcard >= 0 ? acc_.sdcard : acc_.display;
        status_.progress = progress >= 0 ? percent_from_unit(progress) : -1;
        status_.fan_pct = -1;
        for (size_t i = 0; i < list_.size(); ++i)
          if (std::isfinite(acc_.fan_values[i]))
            status_.fan_pct = std::max(status_.fan_pct, minimums_.percent(list_[i], acc_.fan_values[i]));
      }
      return;
    }
    if (int32_t(now - next_poll_) < 0) return;
    next_poll_ = now + POLL_MS;
    list_ = cfg_.fans;
    begin_get(need_info_ ? Req::INFO : Req::STATUS, cfg_.port, need_info_ ? "/printer/info" : query_path(need_minimums_), now);
  }

  // ---- type B
  void poll_mqtt(uint32_t now) {
    mqtt_.tick(now);
    const MqttSnapshot s = mqtt_.snapshot();
    const bool got = s.has_report && int32_t(s.last_report - s.since) >= 0;  // a report on this connection
    const bool silent = uint32_t(now - (got ? s.last_report : s.since)) > MQTT_SILENCE_MS;
    status_ = s.status;
    status_.online = s.link == Link::CONNECTED && got && !silent;
    if (status_.online) {
      ever_ok_ = true;
      conn_ = Conn::ONLINE;
      err_ = Err::NONE;
      return;
    }
    switch (s.link) {
      case Link::AUTH_FAIL: case Link::REFUSED: conn_ = Conn::OFFLINE; err_ = Err::AUTH; break;
      case Link::UNREACHABLE: case Link::TLS_FAIL: conn_ = Conn::OFFLINE; err_ = Err::UNREACHABLE; break;
      case Link::CONNECTED:
        if (ever_ok_ || silent) { conn_ = Conn::OFFLINE; err_ = Err::UNREACHABLE; }
        break;
      default:  // dropped and reconnecting
        if (ever_ok_) { conn_ = Conn::OFFLINE; err_ = Err::UNREACHABLE; }
        break;
    }
  }

  // ---- probe (spec 3.1)
  void finish_probe(ProbeResult::R r) {
    probe_.result = r;
    probing_ = false;
    end_probe();
    next_poll_ = 0;
  }
  void next_probe_port(uint32_t now) {
    if (port_index_ < HTTP_PORTS.size()) {
      probe_.port = HTTP_PORTS[port_index_];
      list_.clear();
      return begin_get(Req::INFO, probe_.port, "/printer/info", now);
    }
    if (!mqtt_supported_) return finish_probe(tcp_seen_ ? ProbeResult::R::UNSUPPORTED : ProbeResult::R::NOT_FOUND);
    // Type B: one TLS + MQTT login attempt with a throwaway code. A refusal still proves a broker speaking MQTT over TLS.
    if (cfg_.kind == Kind::MQTT) mqtt_.stop();
    mqtt_probe_ = true;
    probe_.port = MQTT_PORT;
    mqtt_.start(probe_.ip, "probe", "probe");
  }
  void poll_probe(uint32_t now) {
    if (uint32_t(now - probe_started_) >= PROBE_MAX_MS) return finish_probe(ProbeResult::R::NOT_FOUND);
    if (mqtt_probe_) {
      const Link link = mqtt_.snapshot().link;
      if (link == Link::CONNECTING || link == Link::IDLE) return;
      if (link == Link::CONNECTED || link == Link::AUTH_FAIL) {
        probe_.port = MQTT_PORT;
        return finish_probe(ProbeResult::R::MQTT);
      }
      return finish_probe(link == Link::TLS_FAIL || tcp_seen_ ? ProbeResult::R::UNSUPPORTED : ProbeResult::R::NOT_FOUND);
    }
    FetchResult r;
    if (!fetch_.poll(now, r)) return;
    tcp_seen_ |= r.connected;
    const Req done = request_;
    request_ = Req::NONE;
    const bool ok = reply_ok(r, scan_);
    if (done == Req::INFO) {
      if (!ok || !acc_.has_state) {
        ++port_index_;
        return next_probe_port(now);
      }
      probe_.name = acc_.hostname;
      found_.clear();
      return begin_get(Req::LIST, probe_.port, "/printer/objects/list", now);
    }
    if (!ok) return finish_probe(ProbeResult::R::UNSUPPORTED);
    if (done == Req::LIST) {
      if (found_.empty()) return finish_probe(ProbeResult::R::NO_FANS);
      list_ = found_;
      probe_.fans.clear();
      for (const auto &id : list_) probe_.fans.push_back({id, 0, suggested_fan(id)});
      return begin_get(Req::SPEEDS, probe_.port, query_path(true), now);
    }
    for (size_t i = 0; i < probe_.fans.size() && i < acc_.fan_values.size(); i++)
      if (std::isfinite(acc_.fan_values[i])) probe_.fans[i].pct = acc_.minimums.percent(probe_.fans[i].id, acc_.fan_values[i]);
    finish_probe(ProbeResult::R::HTTP);
  }
};
}  // namespace fan_printer
