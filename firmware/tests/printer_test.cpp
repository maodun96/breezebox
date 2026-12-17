#include "../components/single_fan/core.h"
#include "../components/single_fan/printer_link.h"
#include "printer_fixtures.h"
#include <cassert>
#include <deque>
#include <iostream>
#include <map>
using namespace fan_core;
using namespace fan_printer;

// ---------------------------------------------------------------- P01..P33 (spec 4.5)
// Defaults come from PrintRule{}: follow, offset 0, 60 %, 80 %, 10 min. Times are in ms.
struct Rig {
  ControllerCore c;
  Rig() {
    c.settings.enabled = true;
    c.settings.automatic = true;
    c.scene.usage = 1;
    c.scene.has_printer = true;
    c.scene.status.online = true;
    c.boot(0);
  }
  void state(Job job, int fan, bool online = true) { c.scene.status = PrinterStatus{online, job, fan, -1}; }
  void at(uint32_t t) {
    c.sample_temperature(25, t);  // keep the temperature sensor alive unless a test wants it lost
    c.tick(t);
  }
  Phase phase() const { return c.scene.phase(); }
  float target() const { return c.target; }
};
static void P01() { Rig r; r.c.scene.rule.offset = 10; r.state(Job::PRINTING, 45); r.at(0); assert(r.phase() == Phase::PRINTING && r.target() == 55); }
static void P02() { Rig r; r.state(Job::PRINTING, 0); r.at(0); r.at(1500); assert(r.phase() == Phase::PRINTING && r.target() == 0 && r.c.output == 0); }
static void P03() { Rig r; r.c.scene.rule.offset = 10; r.state(Job::PRINTING, 95); r.at(0); assert(r.target() == 100); }
static void P04() {
  Rig r; r.c.scene.rule.offset = -20; r.state(Job::PRINTING, 10); r.at(0); r.at(1500);
  assert(r.target() == 1 && r.c.output == r.c.settings.cal.minimum);  // 1 % is the calibrated minimum speed
}
static void P05() { Rig r; r.state(Job::PRINTING, -1); r.at(0); assert(r.phase() == Phase::PRINTING && r.target() == 0); }
static void P06() { Rig r; r.c.scene.rule.follow = false; r.state(Job::PRINTING, 0); r.at(0); assert(r.target() == 60); }
static void P07() {
  Rig r; r.state(Job::PRINTING, 45); r.at(1000);
  r.state(Job::FINISHED, 45); r.at(2000);
  assert(r.phase() == Phase::AFTER && r.target() == 80 && r.c.scene.after_left_s() == 600);
}
static void P08() {
  Rig r; r.state(Job::PRINTING, 45); r.at(1000); r.state(Job::FINISHED, 45); r.at(2000);
  r.at(2000 + 599999); assert(r.phase() == Phase::AFTER && r.c.scene.after_left_s() == 1);
  r.at(2000 + 600000); assert(r.phase() == Phase::IDLE && r.target() == 0);
}
static void P09() {
  Rig r; r.state(Job::PRINTING, 45); r.at(1000); r.state(Job::FINISHED, 45); r.at(2000);
  r.at(122000); assert(r.phase() == Phase::AFTER);
  r.state(Job::PRINTING, 45); r.at(122000); assert(r.phase() == Phase::PRINTING);
}
static void P10() {
  Rig r; r.state(Job::PRINTING, 45); r.at(1000); r.state(Job::FINISHED, 45); r.at(2000);
  r.state(Job::FINISHED, 45, false); r.at(122000);
  assert(r.phase() == Phase::AFTER && r.c.scene.after_left_s() == 480);
}
static void P11() {
  Rig r; r.state(Job::PRINTING, 45); r.at(1000);
  r.state(Job::PRINTING, 45, false); r.at(5000);  // the adapter judged the printer offline
  assert(r.phase() == Phase::AFTER && r.target() == 80 && r.c.scene.after_left_s() == 600);
  r.at(65000); assert(r.c.scene.after_left_s() == 540);
}
static void P12() {
  Rig r; r.state(Job::PRINTING, 45); r.at(1000); r.state(Job::IDLE, 0); r.at(2000);
  assert(r.phase() == Phase::AFTER);
}
static void P13() { Rig r; r.state(Job::FINISHED, 0); r.at(0); assert(r.phase() == Phase::IDLE); r.at(5000); assert(r.phase() == Phase::IDLE && r.target() == 0); }
static void P14() {
  Rig r; r.c.scene.rule.after_min = 0; r.state(Job::PRINTING, 45); r.at(1000);
  r.state(Job::FINISHED, 45); r.at(2000); assert(r.phase() == Phase::IDLE && r.target() == 0);
}
static void P15() {
  Rig r; r.state(Job::PRINTING, 45); r.at(1000); r.state(Job::FINISHED, 45); r.at(2000);
  r.at(302000); assert(r.phase() == Phase::AFTER);
  r.c.scene.rule.after_min = 4; r.at(302000); assert(r.phase() == Phase::IDLE);
}
static void P16() {
  Rig r; r.state(Job::PRINTING, 45); r.at(1000); r.state(Job::FINISHED, 45); r.at(2000);
  r.at(122000); r.c.scene.rule.after_min = 20; r.at(122000);
  assert(r.phase() == Phase::AFTER && r.c.scene.after_left_s() == 1080);
}
static void P17() {
  Rig r; r.c.scene.usage = 0; r.state(Job::PRINTING, 45); r.at(1000); r.state(Job::FINISHED, 45); r.at(2000);
  r.c.scene.usage = 1; r.at(3000); assert(r.phase() == Phase::IDLE);
}
static void P18() {
  Rig r; r.c.scene.usage = 0; r.state(Job::PRINTING, 45); r.at(1000);
  r.c.scene.usage = 1; r.at(2000); assert(r.phase() == Phase::PRINTING && r.target() == 45);
}
static void P19() {
  assert(job_from_klipper("paused") == Job::PRINTING);
  Rig r; r.state(job_from_klipper("paused"), 30); r.at(0); assert(r.phase() == Phase::PRINTING && r.target() == 30);
}
static void P20() {
  Rig r; r.c.settings.automatic = false; r.c.settings.manual = 30; r.state(Job::PRINTING, 80); r.at(0);
  assert(r.target() == 30);
}
static void P21() {
  Rig r; r.state(Job::PRINTING, 45);
  r.c.tick(20000);  // no temperature sample for 20 s
  assert(r.c.temp_fault && r.phase() == Phase::PRINTING && r.target() == 45);
  Rig idle; idle.state(Job::IDLE, 0); idle.c.tick(20000);  // idle printer and lost sensor: stopped, not full speed
  assert(idle.c.temp_fault && idle.target() == 0 && idle.c.output == 0);
}
static void P22() { Rig r; r.c.scene.has_printer = false; r.at(0); assert(r.phase() == Phase::IDLE && r.target() == 0 && r.c.output == 0); }
static void P23() { Rig r; r.c.settings.enabled = false; r.state(Job::PRINTING, 45); r.at(0); assert(r.c.output == 0 && r.target() == 0); }

// Fake transports for the adapter tests.
struct FakeFetch : HttpFetch {
  struct Script {
    FetchResult res;
    std::string body;
    bool hang{};
  };
  std::deque<Script> script;
  std::vector<std::string> paths, ips;
  std::vector<uint16_t> ports;
  JsonScan *sink{};
  Script current;
  bool busy{};
  void ok(const std::string &body, int status = 200) { script.push_back({{FetchResult::Res::OK, status, true}, body, false}); }
  void refuse() { script.push_back({{FetchResult::Res::CONNECT_FAIL, 0, false}, "", false}); }
  void hang() { script.push_back({{}, "", true}); }
  void start(const std::string &ip, uint16_t port, const std::string &path, JsonScan &s, uint32_t) override {
    ips.push_back(ip), ports.push_back(port), paths.push_back(path);
    sink = &s;
    busy = true;
    current = script.empty() ? Script{{FetchResult::Res::CONNECT_FAIL, 0, false}, "", false} : script.front();
    if (!script.empty()) script.pop_front();
  }
  bool poll(uint32_t, FetchResult &out) override {
    if (!busy || current.hang) return false;
    sink->feed(current.body.data(), current.body.size());
    busy = false;
    out = current.res;
    return true;
  }
  void cancel() override { busy = false; }
};
struct FakeMqtt : MqttPort {
  MqttSnapshot snap;
  unsigned starts{}, stops{};
  std::string ip, serial;
  void start(const std::string &i, const std::string &s, const std::string &) override { ++starts; ip = i; serial = s; }
  void stop() override { ++stops; }
  MqttSnapshot snapshot() override { return snap; }
};
static std::string query_reply(const char *state, const std::string &extra, double sdcard = 0.5) {
  return std::string("{\"result\":{\"eventtime\":1.5,\"status\":{\"print_stats\":{\"state\":\"") + state +
         "\"},\"virtual_sdcard\":{\"progress\":" + std::to_string(sdcard) + "}" + extra + "}}}";
}
static void pump(PrinterManager &m, uint32_t t, unsigned n = 4) {
  for (unsigned i = 0; i < n; i++) m.poll(t);
}
static PrinterConfig http_cfg(std::vector<std::string> fans) {
  PrinterConfig c;
  c.kind = Kind::HTTP, c.ip = "192.168.10.245", c.port = 7125, c.fans = std::move(fans);
  return c;
}
static void P24() {
  FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
  m.apply(http_cfg({"output_pin a", "heater_fan b"}), 0);
  f.ok(fixtures::HTTP_INFO);
  f.ok(query_reply("printing", ",\"output_pin a\":{\"value\":0.2},\"heater_fan b\":{\"speed\":0.5}"));
  pump(m, 0);
  assert(m.conn() == Conn::ONLINE && m.status().fan_pct == 50 && m.status().job == Job::PRINTING);
}
static void P25() {
  MqttLive b;
  const std::string m = R"({"print":{"big_fan2_speed":"8"}})";
  assert(b.message(m.data(), m.size(), 1) && b.status().fan_pct == 53);
}
static void P26() {
  MqttLive b;
  const std::string a = R"({"print":{"gcode_state":"RUNNING","big_fan2_speed":"15"}})";
  assert(b.message(a.data(), a.size(), 1) && b.status().fan_pct == 100);
  const std::string c = fixtures::MQTT_TEMPS_ONLY;
  assert(b.message(c.data(), c.size(), 2) && b.status().fan_pct == 100 && b.status().job == Job::PRINTING);
}
static void P27() {
  Rig r; r.state(Job::PRINTING, 70); r.at(1000); r.state(Job::FINISHED, 70); r.at(2000);
  assert(r.phase() == Phase::AFTER && r.target() == 80);
}

static constexpr char MINIMUMS_QUERY[] = "&gcode_macro%20PRINTER_PARAM=fan0_min,fan1_min,fan2_min";
static constexpr char FAN1_READING[] = R"(,"output_pin fan1":{"value":0.4105})";
static constexpr char FAN1_MIN_50[] = R"(,"gcode_macro PRINTER_PARAM":{"fan1_min":50})";

struct HttpRig {
  FakeFetch fetch;
  FakeMqtt mqtt;
  PrinterManager manager{fetch, mqtt};

  void connect(const PrinterConfig &cfg, const std::string &fields, uint32_t now = 0) {
    manager.apply(cfg, now);
    fetch.ok(fixtures::HTTP_INFO);
    poll(now, fields);
    assert(manager.conn() == Conn::ONLINE && manager.error() == Err::NONE);
  }
  int poll(uint32_t now, const std::string &fields) {
    fetch.ok(query_reply("printing", fields));
    pump(manager, now);
    return manager.status().fan_pct;
  }
};
static void P28() {
  HttpRig r;
  r.connect(http_cfg({"output_pin fan1"}), std::string(FAN1_READING) + FAN1_MIN_50);
  assert(r.manager.status().fan_pct == 27);
}
static void P29() {
  HttpRig r;
  r.connect(http_cfg({"output_pin fan1"}), std::string(FAN1_MIN_50) + R"(,"output_pin fan1":{"value":0})");
  assert(r.manager.status().fan_pct == 0);
  assert(r.poll(POLL_MS, R"(,"output_pin fan1":{"value":1.0})") == 100);
  assert(r.poll(2 * POLL_MS, R"(,"output_pin fan1":{"value":-0.1})") == 0);
  assert(r.poll(3 * POLL_MS, R"(,"output_pin fan1":{"value":1.1})") == 100);
}
static void P30() {
  HttpRig r;
  r.connect(http_cfg({"output_pin fan1"}), std::string(FAN1_MIN_50) + R"(,"output_pin fan1":{"value":0.15})");
  assert(r.manager.status().fan_pct == 1);
  assert(r.poll(POLL_MS, R"(,"output_pin fan1":{"value":0.197})") == 1);  // just above the minimum, rounds to zero
}
static void P31() {
  const auto cfg = http_cfg({"output_pin fan1"});
  HttpRig r;
  r.connect(cfg, FAN1_READING);
  assert(r.manager.status().fan_pct == 41);
  for (const char *value : {"null", "false", "\"50\"", "[50]", "-1", "0", "255", "256", "1e999"}) {
    r.connect(cfg, std::string(FAN1_READING) + R"(,"gcode_macro PRINTER_PARAM":{"fan0_min":25,"fan1_min":)" + value + "}");
    assert(r.manager.status().fan_pct == 41);
  }
  r.connect(cfg, std::string(FAN1_READING) + R"(,"gcode_macro PRINTER_PARAM":{"fan2_min":100})");
  assert(r.manager.status().fan_pct == 41);
}
static void P32() {
  HttpRig r;
  const auto cfg = http_cfg({"output_pin fan1", "temperature_fan chamber_fan"});
  r.connect(cfg, std::string(FAN1_READING) + FAN1_MIN_50 + R"(,"temperature_fan chamber_fan":{"speed":1.0})");
  assert(r.manager.status().fan_pct == 100);
  // The larger raw value (0.4105) becomes the smaller percentage (27).
  assert(r.poll(POLL_MS, std::string(FAN1_READING) + R"(,"temperature_fan chamber_fan":{"speed":0.35})") == 35);
}
static void P33() {
  HttpRig r;
  r.fetch.ok(fixtures::HTTP_INFO);
  r.fetch.ok(R"({"result":{"objects":["output_pin fan0","output_pin fan2","gcode_macro PRINTER_PARAM"]}})");
  r.fetch.ok(query_reply("printing", R"(,"output_pin fan2":{"value":0.6949},"output_pin fan0":{"value":0.4588},"gcode_macro PRINTER_PARAM":{"fan2_min":100,"fan0_min":25})"));
  r.manager.probe("10.0.0.8", 0);
  pump(r.manager, 0);
  const auto &probe = r.manager.probe_result();
  assert(probe.result == ProbeResult::R::HTTP && probe.fans.size() == 2);
  assert(probe.fans[0].id == "output_pin fan0" && probe.fans[0].pct == 40);
  assert(probe.fans[1].id == "output_pin fan2" && probe.fans[1].pct == 50);
}

// ---------------------------------------------------------------- JSON scanner and report parsing
struct Seen {
  std::vector<std::string> lines;
};
static void collect(void *ctx, const JsonScan &j) {
  std::string path;
  for (unsigned i = 0; i < j.path_len(); i++) path += std::string(i ? "." : "") + j.key(i);
  static_cast<Seen *>(ctx)->lines.push_back(path + (j.in_array() ? "[]" : "") + "=" + j.value() + (j.is_string() ? "'" : ""));
}
static void json_scanner() {
  const std::string doc = R"({"a":{"b":[1,"x\"y",{"c":null}],"d":true},"e":-1.5e2,"f":[],"g":{},"h":"\u00e9z"})";
  Seen whole;
  JsonScan one(collect, &whole);
  one.feed(doc.data(), doc.size());
  assert(one.ok());
  const std::vector<std::string> want{"a.b[]=1", "a.b[]=x\"y'", "a.b..c=null", "a.d=true", "e=-1.5e2", "h=?z'"};
  assert(whole.lines == want);
  Seen bytes;  // any split of the input gives the same events
  JsonScan two(collect, &bytes);
  for (char c : doc) two.feed(&c, 1);
  assert(two.ok() && bytes.lines == want);
  for (const char *bad : {"{\"a\":}", "{\"a\" 1}", "[1,2", "{\"a\":1}}", "{\"a\":1,}x"}) {
    Seen s;
    JsonScan j(collect, &s);
    j.feed(bad, std::strlen(bad));
    assert(!j.ok());
  }
}
static void mqtt_reports() {
  MqttLive b;
  assert(!b.has_report && b.status().job == Job::IDLE && b.status().fan_pct == -1);
  assert(b.message(fixtures::MQTT_FULL, std::strlen(fixtures::MQTT_FULL), 10));
  assert(b.status().job == Job::IDLE && b.status().fan_pct == 0 && b.status().progress == 0 && b.last_ms == 10);
  assert(b.message(fixtures::MQTT_RUNNING, std::strlen(fixtures::MQTT_RUNNING), 20));
  assert(b.status().job == Job::PRINTING && b.status().progress == 42 && b.status().fan_pct == 53);
  // An incremental report without these fields leaves them alone, and unrelated messages still count as a report.
  assert(b.message(fixtures::MQTT_TEMPS_ONLY, std::strlen(fixtures::MQTT_TEMPS_ONLY), 30));
  assert(b.status().job == Job::PRINTING && b.status().progress == 42 && b.status().fan_pct == 53 && b.last_ms == 30);
  assert(b.message(fixtures::MQTT_INFO, std::strlen(fixtures::MQTT_INFO), 40) && b.status().fan_pct == 53);
  // Split into 7-byte fragments like esp-mqtt does for large messages.
  const std::string m = R"({"print":{"gcode_state":"FINISH","mc_percent":100}})";
  b.begin();
  for (size_t i = 0; i < m.size(); i += 7) b.feed(m.data() + i, std::min<size_t>(7, m.size() - i));
  assert(b.end(50) && b.status().job == Job::FINISHED && b.status().progress == 100 && b.status().fan_pct == 53);
  // Broken JSON changes nothing.
  assert(!b.message("{\"print\":{\"gcode_state\":\"IDLE\"", 30, 60) && b.status().job == Job::FINISHED && b.last_ms == 50);
  assert(job_from_mqtt("PAUSE") == Job::PRINTING && job_from_mqtt("PREPARE") == Job::PRINTING &&
         job_from_mqtt("SLICING") == Job::PRINTING && job_from_mqtt("FAILED") == Job::FINISHED &&
         job_from_mqtt("INIT") == Job::IDLE && job_from_mqtt("") == Job::IDLE);
  assert(mqtt_fan_pct(0) == 0 && mqtt_fan_pct(15) == 100 && mqtt_fan_pct(8) == 53 && mqtt_fan_pct(99) == 100);
}
static void D24_same_printer() {
  const PrinterConfig a = http_cfg({"output_pin fan1"});
  PrinterConfig b = a;
  b.fans = {"heater_fan x", "fan"};
  assert(same_printer(a, b));  // only fans differ
  b.ip = "192.168.10.246"; assert(!same_printer(a, b));
  b = a; b.port = 4408; assert(!same_printer(a, b));
  b = a; b.kind = Kind::MQTT; assert(!same_printer(a, b));
  assert(!same_printer(PrinterConfig{}, PrinterConfig{}));
  PrinterConfig m; m.kind = Kind::MQTT; m.ip = "192.168.10.50"; m.port = 8883; m.serial = "S1"; m.code = "11112222";
  PrinterConfig n = m;
  assert(same_printer(m, n));
  n.code.clear(); assert(same_printer(m, n));  // no code sent
  n.code = "33334444"; assert(!same_printer(m, n));
  n = m; n.serial = "S2"; assert(!same_printer(m, n));
  n = m; n.code.clear(); n.serial = "S2"; assert(!same_printer(m, n));
  // update_fans keeps the running link: status stays online and nothing restarts.
  FakeFetch f; FakeMqtt q; PrinterManager mgr(f, q);
  mgr.apply(a, 0);
  f.ok(fixtures::HTTP_INFO);
  f.ok(query_reply("printing", std::string(FAN1_READING) + R"(,"gcode_macro PRINTER_PARAM":{"fan1_min":50,"fan2_min":100})"));
  pump(mgr, 0);
  assert(mgr.conn() == Conn::ONLINE && mgr.status().fan_pct == 27);
  mgr.update_fans({"output_pin fan1", "output_pin fan2"});
  assert(mgr.conn() == Conn::ONLINE && mgr.status().online && mgr.status().fan_pct == 27 && mgr.config().fans.size() == 2 && q.starts == 0);
  f.ok(query_reply("printing", std::string(FAN1_READING) + R"(,"output_pin fan2":{"value":0.6949})"));
  pump(mgr, POLL_MS);
  assert(f.paths.size() == 3 && f.paths.back().find("&output_pin%20fan2=value") != std::string::npos);
  assert(f.paths.back().find("PRINTER_PARAM") == std::string::npos && mgr.status().fan_pct == 50);
}
static void validators() {
  for (const char *ok : {"192.168.10.245", "0.0.0.0", "255.255.255.255"}) assert(valid_ipv4(ok));
  for (const char *bad : {"", "printer.local", "1.2.3", "1.2.3.4.5", "256.1.1.1", "01.2.3.4", "1..2.3", "1.2.3.", "1.2.3.4 ", "1.2.3.1234", "1.2.3.00", "1.2.3.007", "192.168.010.1"})
    assert(!valid_ipv4(bad));
  assert(valid_serial("01P00A123456789") && !valid_serial("") && !valid_serial("a-b") && !valid_serial(std::string(33, 'a')));
  assert(valid_code("12345678") && !valid_code("") && !valid_code("a b") && !valid_code(std::string(33, '1')));
  assert(valid_rule(PrintRule{}) && !valid_rule(PrintRule{true, 7, 60, 80, 10}) && !valid_rule(PrintRule{true, 0, 0, 80, 10}) &&
         !valid_rule(PrintRule{true, 0, 60, 105, 10}) && !valid_rule(PrintRule{true, 0, 60, 80, 61}) &&
         valid_rule(PrintRule{false, -50, 5, 100, 0}));
  assert(is_fan_object("fan") && is_fan_object("output_pin fan1") && is_fan_object("heater_fan hotend_fan") &&
         !is_fan_object("output_pin ") && !is_fan_object("gcode_macro fan1") && !is_fan_object("fan1"));
  assert(suggested_fan("heater_fan CHAMBER_fan") && suggested_fan("fan_generic exhaust") && !suggested_fan("output_pin fan1"));
  assert(url_encode("output_pin fan1") == "output_pin%20fan1");
}

// ---------------------------------------------------------------- type A against the captured HTTP replies
static void a_poll_real_replies() {
  FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
  m.apply(http_cfg({"output_pin fan1"}), 0);
  assert(m.conn() == Conn::CONNECTING);
  f.ok(fixtures::HTTP_INFO);
  f.ok(fixtures::HTTP_QUERY);
  pump(m, 0);
  assert(f.paths[0] == "/printer/info" && f.ports[0] == 7125 && f.ips[0] == "192.168.10.245");
  assert(f.paths[1] == std::string("/printer/objects/query?print_stats=state&virtual_sdcard=progress&display_status=progress&output_pin%20fan1=value") + MINIMUMS_QUERY);
  assert(m.name() == "printer-797C" && m.conn() == Conn::ONLINE && m.error() == Err::NONE);
  const auto s = m.status();
  assert(s.online && s.job == Job::PRINTING && s.progress == 19 && s.fan_pct == 41);  // 0.1916 -> 19, 0.4105 -> 41
  // Combined fan reading: output_pin fan0 0.4588, fan1 0.4105, hotend_fan speed 1.0 -> maximum 100.
  PrinterManager m2(f, q);
  m2.apply(http_cfg({"output_pin fan0", "output_pin fan1", "heater_fan hotend_fan"}), 0);
  f.ok(fixtures::HTTP_INFO); f.ok(fixtures::HTTP_QUERY);
  pump(m2, 0);
  assert(m2.status().fan_pct == 100);
  // A fan object missing from the reply is ignored; no readable fan means null.
  PrinterManager m3(f, q);
  m3.apply(http_cfg({"output_pin nope"}), 0);
  f.ok(fixtures::HTTP_INFO); f.ok(fixtures::HTTP_QUERY);
  pump(m3, 0);
  assert(m3.conn() == Conn::ONLINE && m3.status().fan_pct == -1 && m3.status().progress == 19);
  // The short query used for polling.
  PrinterManager m4(f, q);
  m4.apply(http_cfg({"output_pin fan1"}), 0);
  f.ok(fixtures::HTTP_INFO); f.ok(fixtures::HTTP_COMBO);
  pump(m4, 0);
  assert(m4.conn() == Conn::ONLINE && m4.status().job == Job::PRINTING && m4.status().progress == -1);
}
static void a_status_mapping() {
  struct Case { const char *state; Job job; } cases[] = {{"printing", Job::PRINTING}, {"paused", Job::PRINTING},
      {"complete", Job::FINISHED}, {"cancelled", Job::FINISHED}, {"error", Job::FINISHED}, {"standby", Job::IDLE}, {"weird", Job::IDLE}};
  for (const auto &c : cases) {
    FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
    m.apply(http_cfg({"fan"}), 0);
    f.ok(fixtures::HTTP_INFO);
    f.ok(query_reply(c.state, ",\"fan\":{\"speed\":0.3}", 1.0));
    pump(m, 0);
    assert(m.status().job == c.job && m.status().fan_pct == 30 && m.status().progress == 100);
  }
  // display_status is used only when virtual_sdcard has no progress.
  FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
  m.apply(http_cfg({"fan"}), 0);
  f.ok(fixtures::HTTP_INFO);
  f.ok(R"({"result":{"status":{"print_stats":{"state":"standby"},"display_status":{"progress":0.25}}}})");
  pump(m, 0);
  assert(m.status().progress == 25 && m.status().fan_pct == -1);
}
static void a_offline_and_recovery() {
  FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
  m.apply(http_cfg({"fan"}), 0);
  f.ok(fixtures::HTTP_INFO);
  f.ok(query_reply("printing", ",\"fan\":{\"speed\":0.3}"));
  pump(m, 0);
  assert(m.conn() == Conn::ONLINE);
  uint32_t t = 0;
  for (int i = 1; i <= 3; i++) {  // three failed polls in a row, 5 s apart
    t += POLL_MS;
    f.refuse();
    pump(m, t);
    assert(i < 3 ? (m.conn() == Conn::ONLINE && m.status().online) : (m.conn() == Conn::OFFLINE && !m.status().online));
  }
  assert(m.error() == Err::UNREACHABLE && m.status().fan_pct == -1);
  t += POLL_MS;  // one good reply brings it back
  f.ok(query_reply("standby", ""));
  pump(m, t);
  assert(m.conn() == Conn::ONLINE && m.error() == Err::NONE && m.status().online && m.status().job == Job::IDLE);
  // A reply that is not a status report counts as a failure with bad_reply.
  for (int i = 0; i < 3; i++) { t += POLL_MS; f.ok("<html>nope</html>"); pump(m, t); }
  assert(m.conn() == Conn::OFFLINE && m.error() == Err::BAD_REPLY);
  t += POLL_MS; f.ok("{}", 503); pump(m, t);
  assert(m.error() == Err::BAD_REPLY);
  // Never reachable: stays "connecting" for two failures, offline at the third.
  FakeFetch f2; PrinterManager m2(f2, q);
  m2.apply(http_cfg({"fan"}), 0);
  for (uint32_t i = 0; i < 3; i++) {
    f2.refuse();
    pump(m2, i * POLL_MS);
    assert(m2.conn() == (i < 2 ? Conn::CONNECTING : Conn::OFFLINE));
  }
  m2.remove();
  assert(m2.conn() == Conn::NONE && m2.config().kind == Kind::NONE);
}
static void a_poll_interval() {
  FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
  m.apply(http_cfg({"fan"}), 0);
  f.ok(fixtures::HTTP_INFO);
  for (int i = 0; i < 10; i++) f.ok(query_reply("printing", ""));
  pump(m, 0);
  assert(f.paths.size() == 2 && f.paths[1].find(MINIMUMS_QUERY) != std::string::npos);
  pump(m, 4999);
  assert(f.paths.size() == 2);
  for (size_t i = 1; i <= 3; ++i) {
    pump(m, i * POLL_MS);
    assert(f.paths.size() == 2 + i);
    assert(f.paths.back() == "/printer/objects/query?print_stats=state&virtual_sdcard=progress&display_status=progress&fan=speed");
  }
}
static void a_replace_printer() {
  HttpRig r;
  auto cfg = http_cfg({"output_pin fan1"});
  r.connect(cfg, std::string(FAN1_READING) + FAN1_MIN_50);
  assert(r.manager.status().fan_pct == 27);
  cfg.ip = "10.0.0.2";
  r.connect(cfg, FAN1_READING, POLL_MS);
  assert(r.fetch.paths.size() == 4 && r.fetch.ips.back() == cfg.ip && r.fetch.paths.back().find(MINIMUMS_QUERY) != std::string::npos);
  assert(r.manager.status().fan_pct == 41 && r.poll(2 * POLL_MS, FAN1_READING) == 41);
  assert(r.fetch.paths.back().find("PRINTER_PARAM") == std::string::npos);
  HttpRig restarted;
  restarted.connect(cfg, std::string(FAN1_READING) + FAN1_MIN_50);
  assert(restarted.fetch.paths.size() == 2 && restarted.fetch.paths.back().find(MINIMUMS_QUERY) != std::string::npos);
  assert(restarted.manager.status().fan_pct == 27);
}
static void a_minimums_exact_pin() {
  for (const char *id : {"fan", "fan_generic fan1", "heater_fan fan1", "controller_fan fan1", "temperature_fan fan1"}) {
    HttpRig r;
    r.connect(http_cfg({id}), std::string(FAN1_MIN_50) + ",\"" + id + R"(":{"speed":0.4105})");
    assert(r.manager.status().fan_pct == 41);
  }
  for (const char *id : {"output_pin fan1_en", "output_pin fan10", "output_pin FAN1"}) {
    HttpRig r;
    r.connect(http_cfg({id}), std::string(FAN1_MIN_50) + ",\"" + id + R"(":{"value":0.4105})");
    assert(r.manager.status().fan_pct == 41);
  }
}

// ---------------------------------------------------------------- probing (spec 3.1)
static void probe_http_real() {
  FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
  f.ok(fixtures::HTTP_INFO); f.ok(fixtures::HTTP_LIST); f.ok(fixtures::HTTP_QUERY);
  m.probe("192.168.10.245", 0);
  assert(m.probing() && m.probe_id() == 1);
  pump(m, 0, 6);
  const auto &p = m.probe_result();
  assert(!m.probing() && p.result == ProbeResult::R::HTTP && p.port == 7125 && p.name == "printer-797C" && p.ip == "192.168.10.245");
  assert(f.paths[1] == "/printer/objects/list" && f.paths[2].rfind("/printer/objects/query?print_stats=state", 0) == 0);
  assert(f.paths.size() == 3 && f.paths[2].find(MINIMUMS_QUERY) != std::string::npos);
  std::map<std::string, ProbeFan> by;
  for (const auto &x : p.fans) by[x.id] = x;
  assert(p.fans.size() == 12 && by.size() == 12);
  assert(by["output_pin fan1"].pct == 41 && !by["output_pin fan1"].suggested);
  assert(by["output_pin fan0"].pct == 46 && by["output_pin fan2"].pct == 0);
  assert(by["heater_fan hotend_fan"].pct == 100 && !by["heater_fan hotend_fan"].suggested);
  assert(by["temperature_fan chamber_fan"].suggested && by["heater_fan chamber_fan"].suggested);
  assert(by.count("output_pin LED") && by.count("output_pin power") && !by.count("gcode_macro M106") && !by.count("temperature_sensor chamber_temp"));
}
static void probe_port_order() {
  FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
  f.refuse(); f.refuse(); f.ok(fixtures::HTTP_INFO); f.ok(fixtures::HTTP_LIST); f.ok(fixtures::HTTP_QUERY);
  m.probe("10.0.0.2", 0);
  pump(m, 0, 10);
  assert(f.ports[0] == 7125 && f.ports[1] == 4408 && f.ports[2] == 80);
  assert(m.probe_result().result == ProbeResult::R::HTTP && m.probe_result().port == 80 && q.starts == 0);
  // A page that answers on port 80 but is not the printer API is skipped.
  FakeFetch g; PrinterManager n(g, q);
  g.ok("<html></html>"); g.ok("{\"result\":{\"x\":1}}"); g.ok("[]");
  q.snap.link = Link::UNREACHABLE;
  n.probe("10.0.0.3", 0);
  pump(n, 0, 12);
  assert(n.probe_result().result == ProbeResult::R::UNSUPPORTED);  // something answered TCP, nothing was recognised
}
static void probe_mqtt_and_failures() {
  {  // Nothing listens: not_found, after the type B attempt.
    FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
    q.snap.link = Link::CONNECTING;
    m.probe("10.0.0.9", 0);
    pump(m, 0, 10);
    assert(m.probing() && q.starts == 1 && q.serial == "probe");  // waiting for the TLS attempt
    q.snap.link = Link::UNREACHABLE;
    pump(m, 100);
    assert(m.probe_result().result == ProbeResult::R::NOT_FOUND && q.stops >= 1);
  }
  {  // A port that refuses the TCP connection is not a type B printer.
    FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
    q.snap.link = Link::REFUSED;
    m.probe("10.0.0.9", 0);
    pump(m, 0, 10);
    assert(m.probe_result().result == ProbeResult::R::NOT_FOUND);
  }
  {  // A refused login still proves MQTT over TLS.
    FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
    q.snap.link = Link::CONNECTING;
    m.probe("10.0.0.9", 0);
    pump(m, 0, 10);
    q.snap.link = Link::AUTH_FAIL;
    pump(m, 100);
    assert(m.probe_result().result == ProbeResult::R::MQTT && m.probe_result().port == 8883);
  }
  {  // Port open but no TLS handshake.
    FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
    q.snap.link = Link::TLS_FAIL;
    m.probe("10.0.0.9", 0);
    pump(m, 0, 10);
    assert(m.probe_result().result == ProbeResult::R::UNSUPPORTED);
  }
  {  // Firmware without type B support skips it.
    FakeFetch f; FakeMqtt q; PrinterManager m(f, q, false);
    m.probe("10.0.0.9", 0);
    pump(m, 0, 10);
    assert(m.probe_result().result == ProbeResult::R::NOT_FOUND && q.starts == 0);
  }
  {  // Moonraker without any fan object.
    FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
    f.ok(fixtures::HTTP_INFO); f.ok(R"({"result":{"objects":["webhooks","gcode_macro fan1","extruder"]}})");
    m.probe("10.0.0.9", 0);
    pump(m, 0, 6);
    assert(m.probe_result().result == ProbeResult::R::NO_FANS && m.probe_result().name == "printer-797C");
  }
  {  // Overall limit: 15 s, then not_found; a second probe cancels the first.
    FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
    f.hang();
    m.probe("10.0.0.9", 1000);
    pump(m, 15999);
    assert(m.probing());
    pump(m, 16000);
    assert(!m.probing() && m.probe_result().result == ProbeResult::R::NOT_FOUND);
    f.hang(); m.probe("10.0.0.9", 20000);
    assert(m.probe_id() == 2);
    f.ok(fixtures::HTTP_INFO); f.ok(fixtures::HTTP_LIST); f.ok(fixtures::HTTP_QUERY);
    m.probe("10.0.0.10", 21000);
    assert(m.probe_id() == 3 && m.probing());
    pump(m, 21000, 6);
    assert(m.probe_result().ip == "10.0.0.10" && m.probe_result().result == ProbeResult::R::HTTP);
  }
}
static void probe_pauses_polling() {
  FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
  m.apply(http_cfg({"output_pin fan1"}), 0);
  f.ok(fixtures::HTTP_INFO); f.ok(query_reply("printing", std::string(FAN1_READING) + FAN1_MIN_50));
  pump(m, 0);
  assert(m.status().fan_pct == 27);
  const auto before = f.paths.size();
  f.ok(fixtures::HTTP_INFO); f.ok(R"({"result":{"objects":["output_pin fan1","gcode_macro PRINTER_PARAM"]}})");
  f.ok(query_reply("printing", std::string(FAN1_READING) + R"(,"gcode_macro PRINTER_PARAM":{"fan1_min":100})"));
  m.probe("10.0.0.8", 6000);
  pump(m, 6000, 3);
  assert(f.ips[before] == "10.0.0.8" && m.status().online && m.status().job == Job::PRINTING);  // status frozen, not offline
  const auto &probe = m.probe_result();
  assert(probe.result == ProbeResult::R::HTTP && probe.fans.size() == 1 && probe.fans[0].pct == 3 && m.status().fan_pct == 27);
  f.ok(query_reply("printing", FAN1_READING));
  pump(m, 6000, 2);
  assert(f.ips.back() == "192.168.10.245" && m.status().fan_pct == 27);
  assert(f.paths.back().find("PRINTER_PARAM") == std::string::npos);
}

// ---------------------------------------------------------------- type B link states
static void mqtt_states() {
  FakeFetch f; FakeMqtt q; PrinterManager m(f, q);
  PrinterConfig c;
  c.kind = Kind::MQTT, c.ip = "192.168.10.50", c.port = 8883, c.serial = "01P00A123456789", c.code = "12345678";
  m.apply(c, 0);
  assert(q.starts == 1 && q.ip == "192.168.10.50" && q.serial == "01P00A123456789" && m.conn() == Conn::CONNECTING);
  q.snap.link = Link::CONNECTING;
  m.poll(1000); assert(m.conn() == Conn::CONNECTING);
  q.snap.link = Link::CONNECTED; q.snap.since = 1000;
  m.poll(2000); assert(m.conn() == Conn::CONNECTING);  // no report yet
  q.snap.has_report = true; q.snap.last_report = 2500; q.snap.status = PrinterStatus{false, Job::PRINTING, 53, 10};
  m.poll(3000);
  assert(m.conn() == Conn::ONLINE && m.status().online && m.status().job == Job::PRINTING && m.status().fan_pct == 53);
  m.poll(2500 + 30000); assert(m.conn() == Conn::ONLINE);   // exactly 30 s is still fine
  m.poll(2500 + 30001); assert(m.conn() == Conn::OFFLINE && m.error() == Err::UNREACHABLE && !m.status().online);
  q.snap.last_report = 40000;  // a report brings it back
  m.poll(40100); assert(m.conn() == Conn::ONLINE && m.error() == Err::NONE);
  q.snap.link = Link::CONNECTING;  // dropped and reconnecting
  m.poll(41000); assert(m.conn() == Conn::OFFLINE);
  q.snap.link = Link::CONNECTED; q.snap.since = 42000;  // reconnected; the old report does not count
  m.poll(43000); assert(m.conn() == Conn::OFFLINE);
  q.snap.last_report = 43500;
  m.poll(44000); assert(m.conn() == Conn::ONLINE);
  q.snap.link = Link::AUTH_FAIL;
  m.poll(45000); assert(m.conn() == Conn::OFFLINE && m.error() == Err::AUTH);
  // Never reported, silent for 30 s after connecting.
  FakeMqtt q2; PrinterManager m2(f, q2);
  m2.apply(c, 0);
  q2.snap.link = Link::CONNECTED; q2.snap.since = 100;
  m2.poll(30100); assert(m2.conn() == Conn::CONNECTING);
  m2.poll(30101); assert(m2.conn() == Conn::OFFLINE);
  m2.remove(); assert(q2.stops >= 1);
  FakeMqtt q3; PrinterManager m3(f, q3);  // nothing accepts the TCP connection: reported as auth
  m3.apply(c, 0); q3.snap.link = Link::REFUSED; m3.poll(10);
  assert(m3.conn() == Conn::OFFLINE && m3.error() == Err::AUTH);
}

// ---------------------------------------------------------------- the socket client against a local server
struct Local {
  int ls{-1}, cs{-1};
  uint16_t port{};
  Local() {
    ls = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(::bind(ls, reinterpret_cast<sockaddr *>(&a), sizeof(a)) == 0 && ::listen(ls, 1) == 0);
    socklen_t n = sizeof(a);
    ::getsockname(ls, reinterpret_cast<sockaddr *>(&a), &n);
    port = ntohs(a.sin_port);
    ::fcntl(ls, F_SETFL, O_NONBLOCK);
  }
  ~Local() { close_client(); if (ls >= 0) ::close(ls); }
  void close_client() { if (cs >= 0) ::close(cs); cs = -1; }
  void close_listener() { ::close(ls); ls = -1; }
  bool request_seen(std::string &req) {
    if (cs < 0) cs = ::accept(ls, nullptr, nullptr);
    if (cs < 0) return false;
    char b[512];
    const ssize_t n = ::recv(cs, b, sizeof(b), MSG_DONTWAIT);
    if (n > 0) req.append(b, n);
    return req.find("\r\n\r\n") != std::string::npos;
  }
};
static void socket_fetch() {
  {  // Normal reply, delivered in two parts; the body goes through the scanner as it arrives.
    Local srv; SocketFetch f; Seen seen; JsonScan scan(collect, &seen);
    f.start("127.0.0.1", srv.port, "/printer/info", scan, 0);
    std::string req; bool replied = false; FetchResult r; bool done = false; int step = 0;
    for (uint32_t t = 0; t < 2000 && !done; t += 10) {
      done = f.poll(t, r);
      usleep(2000);  // the simulated clock must not outrun the kernel's loopback handshake
      if (!replied && srv.request_seen(req)) {
        const std::string body = R"({"result":{"state":"ready","hostname":"printer-797C"}})";
        const std::string head = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n";
        ::send(srv.cs, (head + body.substr(0, 20)).data(), head.size() + 20, 0);
        step = 1; replied = true;
        done = f.poll(t, r);
      usleep(2000);  // the simulated clock must not outrun the kernel's loopback handshake
        assert(!done);
        ::send(srv.cs, body.data() + 20, body.size() - 20, 0);  // no close: Content-Length ends the reply
      }
    }
    assert(step == 1 && done && r.res == FetchResult::Res::OK && r.http_status == 200 && r.connected && scan.ok());
    assert(req.rfind("GET /printer/info HTTP/1.0\r\n", 0) == 0 && req.find("Host: 127.0.0.1:") != std::string::npos);
    assert(seen.lines.size() == 2 && seen.lines[1] == "result.hostname=printer-797C'");
  }
  {  // Error status and close-delimited body.
    Local srv; SocketFetch f; Seen seen; JsonScan scan(collect, &seen);
    f.start("127.0.0.1", srv.port, "/x", scan, 0);
    std::string req; FetchResult r; bool done = false, sent = false;
    for (uint32_t t = 0; t < 2000 && !done; t += 10) {
      done = f.poll(t, r);
      usleep(2000);  // the simulated clock must not outrun the kernel's loopback handshake
      if (!sent && srv.request_seen(req)) { const char *m = "HTTP/1.1 503 Service Unavailable\r\n\r\n{\"a\":1}"; ::send(srv.cs, m, std::strlen(m), 0); srv.close_client(); sent = true; }
    }
    assert(done && r.res == FetchResult::Res::OK && r.http_status == 503 && seen.lines.size() == 1);
  }
  {  // Server accepts and stays silent: timeout at 3 s.
    Local srv; SocketFetch f; Seen seen; JsonScan scan(collect, &seen);
    f.start("127.0.0.1", srv.port, "/x", scan, 1000);
    std::string req; FetchResult r; bool done = false; uint32_t t = 1000;
    for (; t < 10000 && !done; t += 100) { done = f.poll(t, r); srv.request_seen(req); usleep(2000); }
    assert(done && r.res == FetchResult::Res::TIMEOUT && r.connected && t - 100 == 4000);
  }
  {  // Nothing listening: refused.
    uint16_t port; { Local srv; port = srv.port; srv.close_listener(); }
    SocketFetch f; Seen seen; JsonScan scan(collect, &seen);
    f.start("127.0.0.1", port, "/x", scan, 0);
    FetchResult r; bool done = false;
    for (uint32_t t = 0; t < 1000 && !done; t += 10) { done = f.poll(t, r); usleep(2000); }
    assert(done && r.res == FetchResult::Res::CONNECT_FAIL && !r.connected);
  }
  {  // Chunked replies are not decoded; they fail instead of feeding garbage to the scanner.
    Local srv; SocketFetch f; Seen seen; JsonScan scan(collect, &seen);
    f.start("127.0.0.1", srv.port, "/x", scan, 0);
    std::string req; FetchResult r; bool done = false, sent = false;
    for (uint32_t t = 0; t < 2000 && !done; t += 10) {
      done = f.poll(t, r);
      usleep(2000);  // the simulated clock must not outrun the kernel's loopback handshake
      if (!sent && srv.request_seen(req)) { const char *m = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\n{}\n\r\n0\r\n\r\n"; ::send(srv.cs, m, std::strlen(m), 0); sent = true; }
    }
    assert(done && r.res == FetchResult::Res::BAD);
  }
}

#define RUN(name, text) (name(), std::cout << "PASS " #name " " text "\n")
int main() {
  RUN(P01, "follow 45 + 10 -> 55");
  RUN(P02, "printer fan 0 -> stop");
  RUN(P03, "95 + 10 -> 100");
  RUN(P04, "10 - 20 -> 1 (minimum speed)");
  RUN(P05, "fan unreadable -> 0");
  RUN(P06, "fixed 60");
  RUN(P07, "printing -> finished: after, 80, 600 s");
  RUN(P08, "after 600 s -> idle");
  RUN(P09, "printing again during after");
  RUN(P10, "offline during after keeps counting");
  RUN(P11, "offline while printing starts after");
  RUN(P12, "printing -> idle starts after");
  RUN(P13, "finished at boot -> idle");
  RUN(P14, "duration 0 -> idle");
  RUN(P15, "shorten duration -> idle at once");
  RUN(P16, "lengthen duration -> 1080 s left");
  RUN(P17, "usage 0->1 while finished -> idle");
  RUN(P18, "usage 0->1 while printing -> printing");
  RUN(P19, "paused counts as printing");
  RUN(P20, "manual ignores printer");
  RUN(P21, "usage 1: no lost-sensor full speed");
  RUN(P22, "usage 1 without printer -> idle");
  RUN(P23, "power off -> stop");
  RUN(P24, "two fans -> maximum");
  RUN(P25, "big_fan2_speed 8 -> 53");
  RUN(P26, "incremental report keeps fan -> 100");
  RUN(P27, "after phase does not follow");
  RUN(P28, "pin duty 0.4105 with minimum 50 -> 27");
  RUN(P29, "zero and full duty -> 0 and 100");
  RUN(P30, "positive duty below the minimum -> 1");
  RUN(P31, "absent or invalid minimum -> 41");
  RUN(P32, "maximum of individually converted fan percentages");
  RUN(P33, "probe reports pin fan0 at 40 and fan2 at 50");
  RUN(json_scanner, "streaming JSON scanner");
  RUN(mqtt_reports, "type B report merge");
  RUN(D24_same_printer, "same printer check and fan-only update");
  RUN(validators, "address, serial, code, rule checks");
  RUN(a_poll_real_replies, "type A parsing, captured HTTP replies");
  RUN(a_status_mapping, "klipper state mapping");
  RUN(a_offline_and_recovery, "3 failures offline, 1 success online");
  RUN(a_poll_interval, "5 s poll interval");
  RUN(a_replace_printer, "replacement and restart query fresh minimums");
  RUN(a_minimums_exact_pin, "other fan objects use raw percentages");
  RUN(probe_http_real, "probe with captured HTTP replies");
  RUN(probe_port_order, "probe port order");
  RUN(probe_mqtt_and_failures, "probe type B / not_found / unsupported / no_fans / 15 s");
  RUN(probe_pauses_polling, "probe pauses and resumes polling");
  RUN(mqtt_states, "type B online/offline rules");
  RUN(socket_fetch, "non-blocking socket client");
  std::cout << "printer tests passed\n";
}
