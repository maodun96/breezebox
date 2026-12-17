#pragma once
// 3D printer scene (docs/printer-link-spec.md). Pure C++17, no ESPHome/ESP-IDF includes: built on the host for tests.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace fan_printer {
// Spec section 5. Every number lives here.
static constexpr uint32_t POLL_MS = 5000, REQUEST_TIMEOUT_MS = 3000, HTTP_OFFLINE_FAILS = 3;
static constexpr uint32_t MQTT_SILENCE_MS = 30000, MQTT_RECONNECT_MS = 10000, MQTT_PUSHALL_MS = 300000;
static constexpr uint32_t PROBE_MAX_MS = 15000;
static constexpr std::array<uint16_t, 3> HTTP_PORTS{{7125, 4408, 80}};
static constexpr uint16_t MQTT_PORT = 8883;
static constexpr int MQTT_FAN_STEPS = 15;
static constexpr int PIN_FAN_FULL_SCALE = 255;
static constexpr unsigned MAX_FANS = 8, FAN_NAME_MAX = 64, PROBE_MAX_FANS = 32;
static constexpr unsigned SERIAL_MAX = 32, CODE_MAX = 32;
static constexpr int DURING_DEFAULT = 60, DURING_MIN = 5, DURING_MAX = 100, DURING_STEP = 5;
static constexpr int AFTER_DEFAULT = 80, AFTER_MIN = 5, AFTER_MAX = 100, AFTER_STEP = 5;
static constexpr int MINUTES_DEFAULT = 10, MINUTES_MIN = 0, MINUTES_MAX = 60;
static constexpr int OFFSET_DEFAULT = 0, OFFSET_MIN = -50, OFFSET_MAX = 50, OFFSET_STEP = 5;
static constexpr const char *SUGGEST_WORDS[] = {"chamber", "exhaust", "chassis", "case", "filter", "box"};

enum class Kind : uint8_t { NONE, HTTP, MQTT };
enum class Job : uint8_t { IDLE, PRINTING, FINISHED };
enum class Phase : uint8_t { IDLE, PRINTING, AFTER };
enum class Conn : uint8_t { NONE, CONNECTING, ONLINE, OFFLINE };
enum class Err : uint8_t { NONE, AUTH, UNREACHABLE, BAD_REPLY };

struct PrinterConfig {
  Kind kind{Kind::NONE};
  std::string ip, serial, code;
  uint16_t port{};
  std::vector<std::string> fans;
};
struct PrintRule {
  bool follow{true};
  int offset{OFFSET_DEFAULT}, during_pct{DURING_DEFAULT}, after_pct{AFTER_DEFAULT}, after_min{MINUTES_DEFAULT};
};
// What the fan logic reads (spec 3.3). fan_pct and progress are -1 when unreadable.
struct PrinterStatus {
  bool online{};
  Job job{Job::IDLE};
  int fan_pct{-1}, progress{-1};
};

// Spec 7.6 D24: the same printer means same kind, ip and port; type B also needs the same serial and an absent or equal code.
inline bool same_printer(const PrinterConfig &current, const PrinterConfig &next) {
  if (current.kind == Kind::NONE || current.kind != next.kind || current.ip != next.ip || current.port != next.port) return false;
  return current.kind != Kind::MQTT || (current.serial == next.serial && (next.code.empty() || next.code == current.code));
}
inline bool in_step(int v, int lo, int hi, int step) { return v >= lo && v <= hi && v % step == 0; }
inline bool valid_rule(const PrintRule &r) {
  return in_step(r.offset, OFFSET_MIN, OFFSET_MAX, OFFSET_STEP) && in_step(r.during_pct, DURING_MIN, DURING_MAX, DURING_STEP) &&
         in_step(r.after_pct, AFTER_MIN, AFTER_MAX, AFTER_STEP) && in_step(r.after_min, MINUTES_MIN, MINUTES_MAX, 1);
}
inline bool valid_ipv4(std::string_view s) {
  unsigned parts = 0;
  for (size_t i = 0; i <= s.size();) {
    size_t j = i;
    unsigned v = 0;
    while (j < s.size() && s[j] >= '0' && s[j] <= '9') {
      if (j - i >= 3) return false;
      v = v * 10 + (s[j++] - '0');
    }
    if (j == i || v > 255 || (j - i > 1 && s[i] == '0')) return false;  // no empty or zero-padded parts
    ++parts;
    if (j == s.size()) break;
    if (s[j] != '.') return false;
    i = j + 1;
  }
  return parts == 4;
}
inline bool valid_serial(std::string_view s) {
  if (s.empty() || s.size() > SERIAL_MAX) return false;
  for (char c : s)
    if (!std::isalnum(static_cast<unsigned char>(c))) return false;
  return true;
}
inline bool valid_code(std::string_view s) {
  if (s.empty() || s.size() > CODE_MAX) return false;
  for (char c : s)
    if (c < 0x21 || c > 0x7E) return false;
  return true;
}
inline bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }
// Fan objects (spec 3.2): fan, fan_generic *, output_pin *, temperature_fan *, heater_fan *, controller_fan *.
inline bool is_fan_object(std::string_view id) {
  if (id.size() > FAN_NAME_MAX) return false;
  if (id == "fan") return true;
  for (auto prefix : {"fan_generic ", "output_pin ", "temperature_fan ", "heater_fan ", "controller_fan "})
    if (starts_with(id, prefix) && id.size() > std::strlen(prefix)) return true;
  return false;
}
inline bool suggested_fan(std::string_view id) {
  std::string lower(id);
  for (char &c : lower) c = std::tolower(static_cast<unsigned char>(c));
  for (auto word : SUGGEST_WORDS)
    if (lower.find(word) != std::string::npos) return true;
  return false;
}
// output_pin exposes "value", every other fan object "speed" (spec 3.2).
inline const char *fan_field(std::string_view id) { return starts_with(id, "output_pin ") ? "value" : "speed"; }
inline int percent_from_unit(double v) { return int(std::lround(std::clamp(v, 0.0, 1.0) * 100)); }
// Only these output pins can report a duty cycle that includes a start offset (spec 3.2).
struct PinFanMinimums {
  struct Field { std::string_view pin, name; };
  static constexpr std::array<Field, 3> fields{{
      {"output_pin fan0", "fan0_min"}, {"output_pin fan1", "fan1_min"}, {"output_pin fan2", "fan2_min"}}};
  std::array<double, fields.size()> minimums{};  // zero means no offset

  void set(std::string_view field, double v) {
    if (!(v > 0 && v < PIN_FAN_FULL_SCALE)) return;
    for (size_t i = 0; i < minimums.size(); ++i)
      if (fields[i].name == field) minimums[i] = v;
  }
  int percent(std::string_view pin, double v) const {
    if (v <= 0) return 0;
    for (size_t i = 0; i < minimums.size(); ++i) {
      const double minimum = minimums[i];
      if (fields[i].pin != pin || minimum == 0) continue;
      const double raw = std::clamp(v, 0.0, 1.0) * PIN_FAN_FULL_SCALE;
      if (raw <= minimum) return 1;
      return std::max(1, percent_from_unit((raw - minimum) / (PIN_FAN_FULL_SCALE - minimum)));
    }
    return percent_from_unit(v);
  }
};
inline int mqtt_fan_pct(int raw) { return int(std::lround(std::clamp(raw, 0, MQTT_FAN_STEPS) * 100.0 / MQTT_FAN_STEPS)); }
inline Job job_from_klipper(std::string_view s) {
  if (s == "printing" || s == "paused") return Job::PRINTING;
  if (s == "complete" || s == "cancelled" || s == "error") return Job::FINISHED;
  return Job::IDLE;
}
inline Job job_from_mqtt(std::string_view s) {
  if (s == "RUNNING" || s == "PAUSE" || s == "PREPARE" || s == "SLICING") return Job::PRINTING;
  if (s == "FINISH" || s == "FAILED") return Job::FINISHED;
  return Job::IDLE;
}
inline std::string url_encode(std::string_view s) {
  std::string out;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
      out += char(c);
    else {
      static const char hex[] = "0123456789ABCDEF";
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
}
inline bool parse_number(const char *s, double &out) {
  char *end = nullptr;
  out = std::strtod(s, &end);
  return end != s && *end == 0 && std::isfinite(out);
}

// Spec 4.3 / 4.4: which segment we are in, and the target percentage for it.
class PrintScene {
 public:
  unsigned usage{};
  bool has_printer{};
  PrintRule rule;
  PrinterStatus status;
  Phase phase() const { return phase_; }
  uint32_t after_left_s() const { return left_s_; }
  // A printer was just added, replaced or removed: judge from the current state, no "after" period.
  void reset() { phase_ = Phase::IDLE, was_printing_ = false, left_s_ = 0; }
  void update(uint32_t now) {
    const bool active = usage == 1 && has_printer;
    const bool printing = active && status.online && status.job == Job::PRINTING;
    if (!active) {
      phase_ = Phase::IDLE;
      was_printing_ = false;
    } else if (printing) {
      phase_ = Phase::PRINTING;
      was_printing_ = true;
    } else {
      if (was_printing_) {
        was_printing_ = false;
        phase_ = Phase::AFTER;
        after_since_ = now;
      }
      if (phase_ == Phase::PRINTING) phase_ = Phase::IDLE;  // defensive; was_printing_ always accompanies PRINTING
    }
    left_s_ = 0;
    if (phase_ == Phase::AFTER) {
      const uint64_t total = uint64_t(rule.after_min) * 60000, elapsed = uint32_t(now - after_since_);
      if (elapsed >= total)
        phase_ = Phase::IDLE;
      else
        left_s_ = uint32_t((total - elapsed + 999) / 1000);
    }
  }
  float target() const {
    switch (phase_) {
      case Phase::PRINTING:
        if (!rule.follow) return rule.during_pct;
        return status.fan_pct <= 0 ? 0.0f : float(std::clamp(status.fan_pct + rule.offset, 1, 100));
      case Phase::AFTER:
        return rule.after_pct;
      default:
        return 0;
    }
  }

 private:
  Phase phase_{Phase::IDLE};
  bool was_printing_{};
  uint32_t after_since_{}, left_s_{};
};

// Streaming JSON scanner: reports every scalar with its key path, never stores the document.
// shortcut: strings are cut at VAL_MAX bytes, keys at KEY_MAX, depth over MAX_PATH is skipped; enough for these replies.
class JsonScan {
 public:
  static constexpr unsigned MAX_PATH = 5, KEY_MAX = 96, VAL_MAX = 96, MAX_DEPTH = 64;
  using Callback = void (*)(void *, const JsonScan &);
  JsonScan(Callback cb, void *ctx) : cb_(cb), ctx_(ctx) {}
  void reset() { *this = JsonScan(cb_, ctx_); }
  void feed(const char *p, size_t n) {
    for (size_t i = 0; i < n && !bad_; i++) step(p[i]);
  }
  // True only if one complete value was read and nothing broke.
  bool ok() const { return !bad_ && started_ && depth_ == 0 && !in_str_ && !in_tok_; }
  unsigned path_len() const { return path_len_; }
  const char *key(unsigned i) const { return keys_[i]; }
  bool in_array() const { return in_array_; }
  bool is_string() const { return is_string_; }
  const char *value() const { return val_; }
  bool key_is(unsigned i, const char *s) const { return i < path_len_ && std::strcmp(keys_[i], s) == 0; }

 private:
  Callback cb_;
  void *ctx_;
  enum class S : uint8_t { VALUE, KEY, COLON, AFTER } s_{S::VALUE};
  unsigned depth_{}, path_len_{}, val_len_{}, key_len_{}, uni_{};
  uint64_t array_bits_{};
  bool bad_{}, started_{}, in_str_{}, str_is_key_{}, esc_{}, in_tok_{}, in_array_{}, is_string_{};
  char keys_[MAX_PATH][KEY_MAX]{};
  char val_[VAL_MAX]{};
  bool top_is_array() const { return depth_ && (array_bits_ >> depth_ & 1); }
  void append(char c) {
    if (str_is_key_) {
      if (depth_ - 1 < MAX_PATH && key_len_ + 1 < KEY_MAX) keys_[depth_ - 1][key_len_++] = c;
    } else if (val_len_ + 1 < VAL_MAX)
      val_[val_len_++] = c;
  }
  void emit(bool str) {
    val_[val_len_] = 0;
    in_array_ = top_is_array();
    path_len_ = in_array_ ? depth_ - 1 : depth_;
    is_string_ = str;
    if (path_len_ <= MAX_PATH && cb_) cb_(ctx_, *this);
    val_len_ = 0;
  }
  void push(bool array) {
    if (++depth_ >= MAX_DEPTH) {
      bad_ = true;
      return;
    }
    array_bits_ = array ? array_bits_ | (1ull << depth_) : array_bits_ & ~(1ull << depth_);
  }
  void step(char c) {
    if (in_str_) {
      if (uni_) {
        --uni_;
      } else if (esc_) {
        esc_ = false;
        if (c == 'u') {
          uni_ = 4;
          append('?');
        } else
          append(c == 'n' || c == 't' || c == 'r' ? ' ' : c);
      } else if (c == '\\')
        esc_ = true;
      else if (c == '"') {
        in_str_ = false;
        if (str_is_key_) {
          if (depth_ - 1 < MAX_PATH) keys_[depth_ - 1][key_len_] = 0;
          s_ = S::COLON;
        } else {
          emit(true);
          s_ = S::AFTER;
        }
      } else
        append(c);
      return;
    }
    if (in_tok_) {
      if (c == ',' || c == ']' || c == '}' || c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        in_tok_ = false;
        emit(false);
        s_ = S::AFTER;
      } else {
        append(c);
        return;
      }
    }
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') return;
    switch (s_) {
      case S::VALUE:
        started_ = true;
        if (c == '"') {
          in_str_ = true, str_is_key_ = false, val_len_ = 0;
        } else if (c == '{') {
          push(false);
          s_ = S::KEY;
        } else if (c == '[') {
          push(true);
          s_ = S::VALUE;
        } else if (c == ']' && top_is_array()) {
          --depth_;
          s_ = S::AFTER;
        } else {
          in_tok_ = true, str_is_key_ = false, val_len_ = 0;
          append(c);
        }
        break;
      case S::KEY:
        if (c == '"')
          in_str_ = true, str_is_key_ = true, key_len_ = 0;
        else if (c == '}') {
          --depth_;
          s_ = S::AFTER;
        } else
          bad_ = true;
        break;
      case S::COLON:
        c == ':' ? void(s_ = S::VALUE) : void(bad_ = true);
        break;
      case S::AFTER:
        if (c == ',')
          s_ = top_is_array() ? S::VALUE : S::KEY;
        else if ((c == '}' && depth_ && !top_is_array()) || (c == ']' && top_is_array())) {
          --depth_;
        } else
          bad_ = true;
        break;
    }
  }
};

// Latest MQTT report values. Reports are incremental: a field missing from one report keeps its last value.
class MqttLive {
 public:
  std::atomic<int> job{-1}, percent{-1}, fan_raw{-1};  // job holds Job, -1 until the first gcode_state
  std::atomic<uint32_t> last_ms{0};
  std::atomic<bool> has_report{false};
  MqttLive() : scan_(&MqttLive::on_value, this) {}
  void begin() {
    scan_.reset();
    pending_ = Pending{};
  }
  void feed(const char *p, size_t n) { scan_.feed(p, n); }
  // Returns false (and keeps the old values) when the message was not valid JSON.
  bool end(uint32_t now) {
    if (!scan_.ok()) return false;
    if (pending_.job >= 0) job = pending_.job;
    if (pending_.percent >= 0) percent = pending_.percent;
    if (pending_.fan >= 0) fan_raw = pending_.fan;
    last_ms = now;
    has_report = true;
    return true;
  }
  bool message(const char *p, size_t n, uint32_t now) {
    begin();
    feed(p, n);
    return end(now);
  }
  void clear() {
    job = percent = fan_raw = -1;
    last_ms = 0;
    has_report = false;
  }
  PrinterStatus status() const {
    PrinterStatus s;
    s.job = job < 0 ? Job::IDLE : Job(job.load());
    s.fan_pct = fan_raw < 0 ? -1 : mqtt_fan_pct(fan_raw);
    s.progress = percent < 0 ? -1 : std::clamp(percent.load(), 0, 100);
    return s;
  }

 private:
  struct Pending {
    int job{-1}, percent{-1}, fan{-1};
  } pending_;
  JsonScan scan_;
  static void on_value(void *self, const JsonScan &j) {
    auto &b = *static_cast<MqttLive *>(self);
    if (j.path_len() != 2 || j.in_array() || !j.key_is(0, "print")) return;
    double v;
    if (j.key_is(1, "gcode_state") && j.is_string())
      b.pending_.job = int(job_from_mqtt(j.value()));
    else if (j.key_is(1, "mc_percent") && parse_number(j.value(), v))
      b.pending_.percent = int(std::lround(v));
    else if (j.key_is(1, "big_fan2_speed") && parse_number(j.value(), v))  // sent as a string "0".."15"
      b.pending_.fan = int(std::lround(v));
  }
};
}  // namespace fan_printer
