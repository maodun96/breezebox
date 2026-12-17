"""Compile the production printer config/protocol code (parse, store, /control JSON) against ArduinoJson and run it."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).parents[1]
source = (root/'components/single_fan/single_fan.cpp').read_text()
block = source.split('bool Controller::parse_printer(')[1].split('bool Controller::save() {')[0]
loop = source.split('void Controller::loop() {')[1].split('void Controller::apply_output()')[0]
command = source.split('bool Controller::command(JsonObject o) {')[1].split('void Controller::finish_command()')[0]
for needle in ('op == "usage"', 'op == "printer_probe"', 'op == "printer_set"', 'op == "printer_remove"', 'op == "print_rule"'):
    assert needle in command, needle
# printer_set, printer_remove and print_rule are allowed while calibrating (spec 6.3); usage and printer_probe are not.
guard = command.index('if (core.calibrating())\n    return false;\n  if (op.compare(0,4,"ext_")')
assert command.index('op == "printer_set"') < guard < command.index('op == "usage"') < command.index('op == "printer_probe"')
assert 'core.scene.has_printer = printer_cfg_.kind != fan_printer::Kind::NONE;\n    core.scene.status = printer_.status();' in loop
# Not part of the old record: the saved 1.5.0 JSON must not gain printer keys.
assert 'print_config_json(config, false)' in source and 'config_json(o, core.settings); o["ext_handle"]' in source

header = None
env = os.environ.get('FAN_ARDUINOJSON')
candidates = [Path(env)] if env else []
candidates += [p.parent for p in (root/'.esphome').rglob('*/src/ArduinoJson.h')]
for c in candidates:
    if (c/'ArduinoJson.h').exists():
        header = c
        break
if header is None:
    print('SKIP printer config integration: ArduinoJson headers unavailable')
    raise SystemExit(0)

code = r'''
#include <ArduinoJson.h>
#include <cassert>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include "core.h"
#include "printer_link.h"
uint32_t millis() { return 1000; }
namespace json {
template<class F> bool parse_json(const std::string &s, F f) { JsonDocument d; if (deserializeJson(d, s)) return false; return f(d.as<JsonObject>()); }
template<class F> std::string build_json(F f) { JsonDocument d; f(d.to<JsonObject>()); std::string out; serializeJson(d, out); return out; }
}
struct Storage { std::map<uint32_t, std::string> blobs; bool fail = false; };
Storage storage;
template<class T> struct Pref {
  uint32_t key{};
  bool save(const T *v) { if (storage.fail) return false; storage.blobs[key] = std::string(reinterpret_cast<const char *>(v), sizeof(T)); return true; }
  bool load(T *v) { auto it = storage.blobs.find(key); if (it == storage.blobs.end()) return false; std::memcpy(v, it->second.data(), sizeof(T)); return true; }
};
struct Prefs { bool sync() { return true; } template<class T> Pref<T> make_preference(uint32_t key, bool) { return Pref<T>{key}; } } prefs;
Prefs *global_preferences = &prefs;
static constexpr uint32_t CONFIG_KEY = 0x53464E20, PRINTER_KEY = CONFIG_KEY + 16;
using namespace fan_printer;
struct FakeFetch : HttpFetch {
  unsigned cancels = 0;
  void start(const std::string &, uint16_t, const std::string &, JsonScan &, uint32_t) override {}
  bool poll(uint32_t, FetchResult &) override { return false; }
  void cancel() override { ++cancels; }
};
struct FakeMqtt : MqttPort {
  unsigned starts = 0, stops = 0;
  void start(const std::string &, const std::string &, const std::string &) override { ++starts; }
  void stop() override { ++stops; }
  MqttSnapshot snapshot() override { return {}; }
};
struct Controller {
  fan_core::ControllerCore core;
  FakeFetch fetch_; FakeMqtt mqtt_;
  PrinterManager printer_{fetch_, mqtt_};
  PrinterConfig printer_cfg_;
  struct PrinterRecord { uint32_t seq{}; char json[1024]{}; };
  Pref<PrinterRecord> printer_slots_[2];
  uint32_t printer_seq_{};
  bool printer_started_{};
  bool parse_printer_public(JsonObject o, PrinterConfig &c) { return parse_printer(o, c); }
  bool rule(JsonObject o, PrintRule &r) { return parse_rule(o, r); }
  void load_printer();
  bool save_printer();
  bool set_printer(PrinterConfig cfg);
  void print_config_json(JsonObject obj, bool store);
  void printer_status_json(JsonObject obj);
  static bool parse_printer(JsonObject obj, PrinterConfig &out, bool allow_no_code = false);
  static bool parse_rule(JsonObject obj, PrintRule &out);
};
''' + '\nbool Controller::parse_printer(' + block + r'''
static PrinterConfig make_http(const char *ip, uint16_t port, std::vector<std::string> fans) {
  PrinterConfig c; c.kind = Kind::HTTP; c.ip = ip; c.port = port; c.fans = std::move(fans); return c;
}
static PrinterConfig make_mqtt(const char *ip, const char *serial, const char *code) {
  PrinterConfig c; c.kind = Kind::MQTT; c.ip = ip; c.port = 8883; c.serial = serial; c.code = code; return c;
}
// D24: advance the scene the way Controller::loop does.
static void scene_at(Controller &c, uint32_t t, Job job, bool online = true) {
  c.core.scene.status = PrinterStatus{online, job, 30, -1};
  c.core.scene.update(t);
}
static JsonObject parse(JsonDocument &d, const char *text) { assert(!deserializeJson(d, text)); return d.as<JsonObject>(); }
static bool printer_ok(const char *text) { JsonDocument d; PrinterConfig c; return Controller::parse_printer(parse(d, text), c); }
static bool rule_ok(const char *text) { JsonDocument d; PrintRule r; return Controller::parse_rule(parse(d, text), r); }
int main() {
  Controller c;
  c.load_printer();
  assert(c.core.scene.usage == 0 && !c.core.scene.has_printer && c.printer_cfg_.kind == Kind::NONE && c.core.scene.rule.after_min == 10);
  {  // /control view: no access code, default rule, no printer
    JsonDocument d; auto o = d.to<JsonObject>(); c.print_config_json(o, false);
    assert(o["usage"].as<int>() == 0 && o["printer"].isNull() && std::string(o["print_rule"]["during"].as<const char *>()) == "follow");
    assert(o["print_rule"]["offset"].as<int>() == 0 && o["print_rule"]["during_pct"].as<int>() == 60 && o["print_rule"]["after_pct"].as<int>() == 80);
  }
  // printer_set validation (spec 6.3)
  assert(printer_ok(R"({"kind":"http","ip":"192.168.10.245","port":7125,"fans":["output_pin fan1"]})"));
  assert(!printer_ok(R"({"kind":"http","ip":"192.168.10.245","port":7125,"fans":[]})"));
  assert(!printer_ok(R"({"kind":"http","ip":"192.168.10.245","port":0,"fans":["a"]})"));
  assert(!printer_ok(R"({"kind":"http","ip":"192.168.10.245","port":65536,"fans":["a"]})"));
  assert(printer_ok(R"({"kind":"http","ip":"192.168.10.245","port":65535,"fans":["a","b","c","d","e","f","g","h"]})"));
  assert(!printer_ok(R"({"kind":"http","ip":"192.168.10.245","port":7125,"fans":["a","b","c","d","e","f","g","h","i"]})"));
  assert(printer_ok((std::string(R"({"kind":"http","ip":"1.2.3.4","port":80,"fans":[")") + std::string(64, 'x') + "\"]}").c_str()));
  assert(!printer_ok((std::string(R"({"kind":"http","ip":"1.2.3.4","port":80,"fans":[")") + std::string(65, 'x') + "\"]}").c_str()));
  assert(!printer_ok(R"({"kind":"http","ip":"1.2.3.4","port":80,"fans":[1]})"));
  assert(!printer_ok(R"({"kind":"http","ip":"printer.local","port":80,"fans":["a"]})"));
  assert(!printer_ok(R"({"kind":"other","ip":"1.2.3.4"})"));
  assert(printer_ok(R"({"kind":"mqtt","ip":"192.168.10.50","serial":"01P00A123456789","code":"12345678"})"));
  assert(!printer_ok(R"({"kind":"mqtt","ip":"192.168.10.50","serial":"01P-00A","code":"12345678"})"));
  assert(!printer_ok(R"({"kind":"mqtt","ip":"192.168.10.50","serial":"","code":"12345678"})"));
  assert(!printer_ok(R"({"kind":"mqtt","ip":"192.168.10.50","serial":"01P00A","code":"has space"})"));
  assert(!printer_ok(R"({"kind":"mqtt","ip":"192.168.10.50","serial":"01P00A"})"));
  // print_rule validation: all five fields, types, ranges, step multiples
  assert(rule_ok(R"({"during":"follow","offset":10,"during_pct":60,"after_pct":80,"after_min":10})"));
  assert(rule_ok(R"({"during":"fixed","offset":-50,"during_pct":5,"after_pct":100,"after_min":0})"));
  assert(!rule_ok(R"({"during":"follow","offset":10,"during_pct":60,"after_pct":80})"));
  assert(!rule_ok(R"({"during":"x","offset":10,"during_pct":60,"after_pct":80,"after_min":10})"));
  assert(!rule_ok(R"({"during":"follow","offset":"10","during_pct":60,"after_pct":80,"after_min":10})"));
  assert(!rule_ok(R"({"during":"follow","offset":10.5,"during_pct":60,"after_pct":80,"after_min":10})"));
  assert(!rule_ok(R"({"during":"follow","offset":12,"during_pct":60,"after_pct":80,"after_min":10})"));
  assert(!rule_ok(R"({"during":"follow","offset":55,"during_pct":60,"after_pct":80,"after_min":10})"));
  assert(!rule_ok(R"({"during":"follow","offset":10,"during_pct":0,"after_pct":80,"after_min":10})"));
  assert(!rule_ok(R"({"during":"follow","offset":10,"during_pct":62,"after_pct":80,"after_min":10})"));
  assert(!rule_ok(R"({"during":"follow","offset":10,"during_pct":60,"after_pct":105,"after_min":10})"));
  assert(!rule_ok(R"({"during":"follow","offset":10,"during_pct":60,"after_pct":80,"after_min":61})"));
  assert(!rule_ok(R"({"during":"follow","offset":10,"during_pct":60,"after_pct":80,"after_min":-1})"));
  // usage value must be the integer 0 or 1
  { JsonDocument d; auto o = parse(d, R"({"value":1,"a":1.5,"b":true,"c":"1"})");
    assert(o["value"].is<int>() && !o["a"].is<int>() && !o["b"].is<int>() && !o["c"].is<int>()); }
  // set_printer saves, replaces and survives a restart; the access code is stored but never shown
  {
    JsonDocument d; PrinterConfig cfg;
    assert(Controller::parse_printer(parse(d, R"({"kind":"mqtt","ip":"192.168.10.50","serial":"01P00A123456789","code":"99887766"})"), cfg));
    c.core.scene.usage = 1;
    assert(c.set_printer(cfg) && c.printer_cfg_.kind == Kind::MQTT && c.core.scene.has_printer);
    JsonDocument v; auto o = v.to<JsonObject>(); c.print_config_json(o, false);
    std::string shown; serializeJson(v, shown);
    assert(shown.find("99887766") == std::string::npos && o["printer"]["has_code"].as<bool>() && o["printer"]["port"].as<int>() == 8883);
    assert(o["printer"]["fans"].as<JsonArray>().size() == 0 && std::string(o["printer"]["serial"].as<const char *>()) == "01P00A123456789");
    Controller again; again.load_printer();
    assert(again.core.scene.usage == 1 && again.printer_cfg_.kind == Kind::MQTT && again.printer_cfg_.code == "99887766" && again.core.scene.has_printer);
    JsonDocument d2; PrinterConfig http;
    assert(Controller::parse_printer(parse(d2, R"({"kind":"http","ip":"192.168.10.245","port":7125,"fans":["output_pin fan1","heater_fan x"]})"), http));
    again.core.scene.rule = {false, -15, 25, 45, 3};
    assert(again.set_printer(http));
    Controller third; third.load_printer();
    assert(third.printer_cfg_.kind == Kind::HTTP && third.printer_cfg_.fans.size() == 2 && third.printer_cfg_.code.empty() && third.core.scene.rule.after_min == 3);
    JsonDocument v2; auto o2 = v2.to<JsonObject>(); third.print_config_json(o2, false);
    assert(!o2["printer"]["has_code"].as<bool>() && std::string(o2["printer"]["serial"].as<const char *>()).empty() && !o2["print_rule"]["during"].isNull());
    // removing is idempotent and clears the saved printer
    assert(third.set_printer({}) && third.set_printer({}));
    Controller fourth; fourth.load_printer();
    assert(fourth.printer_cfg_.kind == Kind::NONE && !fourth.core.scene.has_printer && fourth.core.scene.usage == 1);
    // a failed save leaves everything as it was
    storage.fail = true;
    assert(!fourth.set_printer(http) && fourth.printer_cfg_.kind == Kind::NONE);
    storage.fail = false;
    // a damaged record is ignored: defaults
    storage.blobs.clear();
    Controller fifth; fifth.load_printer(); assert(fifth.core.scene.usage == 0 && !fifth.core.scene.has_printer);
    storage.blobs[PRINTER_KEY] = std::string(sizeof(Controller::PrinterRecord), 'x');
    Controller sixth; sixth.load_printer(); assert(sixth.core.scene.usage == 0 && !sixth.core.scene.has_printer);
  }
  // D24 (spec 7.6): the same printer only gets a new fan list; anything else replaces it and clears the "after" period.
  {
    Controller d; d.load_printer();
    d.core.scene.usage = 1;
    assert(d.set_printer(make_http("192.168.10.245", 7125, {"output_pin fan1"})));
    d.printer_started_ = true;  // Wi-Fi is up
    d.printer_.apply(d.printer_cfg_, 0);
    const unsigned stops = d.mqtt_.stops, cancels = d.fetch_.cancels, starts = d.mqtt_.starts;
    scene_at(d, 1000, Job::PRINTING);
    scene_at(d, 2000, Job::FINISHED);
    assert(d.core.scene.phase() == Phase::AFTER);
    scene_at(d, 122000, Job::FINISHED);
    assert(d.core.scene.after_left_s() == 480);
    // Same printer, only fans differ: phase and countdown untouched, link untouched.
    assert(d.set_printer(make_http("192.168.10.245", 7125, {"output_pin fan1", "heater_fan chamber_fan"})));
    scene_at(d, 122000, Job::FINISHED);
    assert(d.core.scene.phase() == Phase::AFTER && d.core.scene.after_left_s() == 480);
    assert(d.printer_cfg_.fans.size() == 2 && d.printer_.config().fans.size() == 2 && d.printer_.config().fans[1] == "heater_fan chamber_fan");
    assert(d.mqtt_.stops == stops && d.fetch_.cancels == cancels && d.mqtt_.starts == starts);
    Controller reread; reread.load_printer();
    assert(reread.printer_cfg_.fans.size() == 2 && reread.printer_cfg_.ip == "192.168.10.245");
    // A different ip: the printer is replaced, the link restarts and the "after" period is cleared.
    assert(d.set_printer(make_http("192.168.10.246", 7125, {"output_pin fan1"})));
    scene_at(d, 123000, Job::FINISHED);
    assert(d.core.scene.phase() == Phase::IDLE && d.core.scene.after_left_s() == 0);
    assert(d.fetch_.cancels > cancels && d.printer_.config().ip == "192.168.10.246");
    // A different port clears the period as well.
    scene_at(d, 200000, Job::PRINTING);
    scene_at(d, 201000, Job::FINISHED);
    assert(d.core.scene.phase() == Phase::AFTER);
    assert(d.set_printer(make_http("192.168.10.246", 4408, {"output_pin fan1"})));
    scene_at(d, 202000, Job::FINISHED);
    assert(d.core.scene.phase() == Phase::IDLE);
    // Type B: same ip, serial and no code keeps the saved code and the connection; a changed code reconnects.
    assert(d.set_printer(make_mqtt("192.168.10.50", "01P00A123456789", "11112222")));
    const unsigned b_starts = d.mqtt_.starts;
    scene_at(d, 300000, Job::PRINTING);
    scene_at(d, 301000, Job::FINISHED);
    assert(d.core.scene.phase() == Phase::AFTER);
    {
      JsonDocument j; PrinterConfig no_code;
      assert(Controller::parse_printer(parse(j, R"({"kind":"mqtt","ip":"192.168.10.50","serial":"01P00A123456789"})"), no_code, true) && no_code.code.empty());
      JsonDocument j2; PrinterConfig rejected;
      assert(!Controller::parse_printer(parse(j2, R"({"kind":"mqtt","ip":"192.168.10.50","serial":"01P00A123456789"})"), rejected, false));
      JsonDocument j3; PrinterConfig bad;
      assert(!Controller::parse_printer(parse(j3, R"({"kind":"mqtt","ip":"192.168.10.50","serial":"01P00A123456789","code":"has space"})"), bad, true));
      assert(d.set_printer(no_code));
    }
    scene_at(d, 302000, Job::FINISHED);
    assert(d.core.scene.phase() == Phase::AFTER && d.printer_cfg_.code == "11112222" && d.mqtt_.starts == b_starts);
    assert(d.set_printer(make_mqtt("192.168.10.50", "01P00A123456789", "11112222")) && d.mqtt_.starts == b_starts);  // same code
    scene_at(d, 303000, Job::FINISHED);
    assert(d.core.scene.phase() == Phase::AFTER);
    assert(d.set_printer(make_mqtt("192.168.10.50", "01P00A123456789", "33334444")));  // different code
    scene_at(d, 304000, Job::FINISHED);
    assert(d.core.scene.phase() == Phase::IDLE && d.mqtt_.starts == b_starts + 1 && d.printer_cfg_.code == "33334444");
    // A different serial without a code is refused and nothing changes.
    JsonDocument j4; PrinterConfig other;
    assert(Controller::parse_printer(parse(j4, R"({"kind":"mqtt","ip":"192.168.10.50","serial":"01P00A999999999"})"), other, true));
    assert(!d.set_printer(other) && d.printer_cfg_.serial == "01P00A123456789" && d.mqtt_.starts == b_starts + 1);
    // A type B printer on another ip without a code is refused too.
    JsonDocument j5; PrinterConfig moved;
    assert(Controller::parse_printer(parse(j5, R"({"kind":"mqtt","ip":"192.168.10.51","serial":"01P00A123456789"})"), moved, true));
    assert(!d.set_printer(moved));
    // Removing (idempotent) is never "the same printer".
    assert(d.set_printer({}) && d.set_printer({}) && d.printer_cfg_.kind == Kind::NONE);
    std::cout << "PASS D24 printer_set: same printer only updates fans, other changes clear the after period\n";
  }
  // printer_status shape
  {
    Controller s; s.load_printer();
    JsonDocument d; auto o = d.to<JsonObject>(); s.printer_status_json(o);
    assert(o["supported"].is<bool>() && o["supported"].as<bool>() && o["kinds"].size() == 2 && std::string(o["kinds"][1].as<const char *>()) == "mqtt");
    assert(std::string(o["conn"].as<const char *>()) == "none" && std::string(o["error"].as<const char *>()).empty() && std::string(o["phase"].as<const char *>()) == "idle");
    assert(o["after_left_s"].as<int>() == 0 && o["progress"].isNull() && o["printer_fan"].isNull() && !o["probing"].as<bool>() && o["probe_id"].as<int>() == 0 && o["probe"].isNull());
    assert(std::string(o["name"].as<const char *>()).empty());
    JsonDocument d2; PrinterConfig cfg;
    assert(Controller::parse_printer(parse(d2, R"({"kind":"http","ip":"192.168.10.245","port":7125,"fans":["fan"]})"), cfg));
    assert(s.set_printer(cfg));
    JsonDocument d3; auto o3 = d3.to<JsonObject>(); s.printer_status_json(o3);
    assert(std::string(o3["conn"].as<const char *>()) == "connecting");
  }
  std::cout << "PASS printer config: validation, storage round trip, access code hidden, status JSON\n";
}
'''
with tempfile.TemporaryDirectory(prefix='fan-printer-config-') as tmp:
    cpp = Path(tmp)/'printer_config.cpp'
    binary = Path(tmp)/'printer_config'
    cpp.write_text(code)
    subprocess.run([os.environ.get('CXX', 'clang++'), '-std=c++17', '-Wno-deprecated-declarations', '-Wno-unused-function',
                    '-fsanitize=address,undefined', '-I', str(header), '-I', str(root/'components/single_fan'),
                    str(cpp), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
