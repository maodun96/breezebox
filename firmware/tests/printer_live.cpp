// Manual check against a real type A printer. Read-only: the adapter only sends GET /printer/info,
// GET /printer/objects/list and GET /printer/objects/query. Not part of build.py check.
//   clang++ -std=c++17 tests/printer_live.cpp -o /tmp/printer-live && /tmp/printer-live 192.168.10.245
#include "../components/single_fan/printer_link.h"
#include <chrono>
#include <iostream>
#include <thread>
using namespace fan_printer;

struct NoMqtt : MqttPort {
  void start(const std::string &, const std::string &, const std::string &) override {}
  void stop() override {}
  MqttSnapshot snapshot() override { return {}; }
};
static uint32_t now_ms() {
  using namespace std::chrono;
  return uint32_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
static const char *conn_name(Conn c) { return c == Conn::ONLINE ? "online" : c == Conn::OFFLINE ? "offline" : c == Conn::CONNECTING ? "connecting" : "none"; }
static const char *job_name(Job j) { return j == Job::PRINTING ? "printing" : j == Job::FINISHED ? "finished" : "idle"; }

int main(int argc, char **argv) {
  const std::string ip = argc > 1 ? argv[1] : "192.168.10.245";
  SocketFetch fetch;
  NoMqtt mqtt;
  PrinterManager m(fetch, mqtt, false);
  const uint32_t t0 = now_ms();
  m.probe(ip, t0);
  while (m.probing()) {
    m.poll(now_ms());
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  const auto &p = m.probe_result();
  const char *names[] = {"none", "http", "mqtt", "not_found", "unsupported", "no_fans"};
  std::cout << "probe: " << names[int(p.result)] << " port=" << p.port << " name=" << p.name << " took=" << now_ms() - t0 << " ms\n";
  PrinterConfig cfg;
  cfg.kind = Kind::HTTP, cfg.ip = ip, cfg.port = p.port;
  for (const auto &f : p.fans) {
    std::cout << "  fan " << f.id << " " << f.pct << "%" << (f.suggested ? " (suggested)" : "") << "\n";
    if (f.suggested) cfg.fans.push_back(f.id);
  }
  if (p.result != ProbeResult::R::HTTP) return 1;
  m.apply(cfg, now_ms());
  const uint32_t start = now_ms();
  uint32_t last = 0;
  while (now_ms() - start < 22000) {
    m.poll(now_ms());
    if (m.conn() == Conn::ONLINE && m.status().online && now_ms() - last >= 4900) {
      last = now_ms();
      const auto s = m.status();
      std::cout << "poll +" << (last - start) / 1000.0 << "s conn=" << conn_name(m.conn()) << " name=" << m.name() << " job=" << job_name(s.job)
                << " progress=" << s.progress << " printer_fan=" << s.fan_pct << " (follow " << cfg.fans.size() << " fan objects)\n";
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  std::cout << "final conn=" << conn_name(m.conn()) << " error=" << int(m.error()) << "\n";
}
