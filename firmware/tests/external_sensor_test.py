"""Exercise the shipped bilingual sensor dialog and check its command wiring."""
from pathlib import Path
import os
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
page = (root / 'web/index.html').read_text()
helpers = page[page.index('const X='):page.index('/* ---- printer data')] + page[page.index('function prepare(id){'):page.index('function goSet')]
spec = r'''
const assert=require('node:assert/strict');
const document={addEventListener:()=>{}};
const addEventListener=()=>{};
let lang='zh', state={temperature:24.3,humidity:50.5,config:{sensor_source:0},ext_status:{supported:true,scanning:false,binding:false,scan_id:0,scan_end_reason:'',scan_results:[]}},
 commandsPending=0,dl={external:true},online=true,html='',toasts=[],closed=0,ui={opt:{}},enabledShown=()=>state.config.enabled,autoShown=()=>state.config.automatic,printerOn=()=>false,extOK=()=>state?.ext_status?.supported===true;
const live=()=>online,esc=String,t=k=>k,ic=()=>'',opt=(l,a,b,v,s)=>l+s,
 bn=(k,i,b,s)=>k+':'+b+s,toast=(m,e,d)=>toasts.push([m,e,d]),setH=(_,s)=>html=s,
 $=()=>({querySelectorAll:()=>[]}),dlg=o=>dl=o,closeDlg=()=>{dl=null;closed++;},
 send=()=>Promise.resolve(true);
'''
checks = r'''
const renderExt=()=>{html=extBody()},openExt=()=>{prepare('src');renderExt()};
assert.equal(extRow().includes('内置传感器'),true);
state.ext_status.supported=false;assert.equal(extRow(),'');
state.ext_status.supported=1;assert.equal(extRow(),'');
state.ext_status.supported='true';assert.equal(extRow(),'');
state.ext_status.supported=true;
renderExt();assert(html.includes('未绑定，请先在下方搜索添加')&&!html.includes('未发现支持'));

// Stale completed scan on fresh open must NOT show empty hint.
const x=state.ext_status,c=state.config;
x.scan_id=2;x.scan_end_reason='completed';x.scan_results=[];x.bind_error='timeout';
openExt();assert(!html.includes('未发现支持')&&!html.includes('未收到温湿度广播'));

// Observing scanning=true then natural completed -> shows empty hint; new scanning=true clears it.
x.scanning=true;x.scan_id=3;x.scan_end_reason='';renderExt();
assert(!html.includes('未发现支持'));
x.scanning=false;x.scan_end_reason='completed';renderExt();
assert(html.includes('未发现支持的传感器'));
x.scanning=true;x.scan_id=4;x.scan_end_reason='';renderExt();
assert(!html.includes('未发现支持'));
// Early stop (scan_end_reason === 'stopped') must NOT show empty hint.
x.scanning=false;x.scan_end_reason='stopped';renderExt();
assert(!html.includes('未发现支持'));

// Stopped by this client suppresses empty hint even if reason were completed.
x.scanning=true;x.scan_id=5;x.scan_end_reason='';renderExt();
extUI.stoppedByThisClient=true;x.scanning=false;x.scan_end_reason='completed';renderExt();
assert(!html.includes('未发现支持'));

// Bound state, ok subtitle (null battery -> '--', never '--%'; half-up humidity 50.5 -> 51%).
c.ext_sensor={driver:'bthome',mac:' a4:c1:38:46:6b:6f '};
c.sensor_source=1;x.state='ok';x.battery_pct=null;x.age_s=12;x.bind_error='';
openExt();
assert(html.includes('24.3°C · 51% · 电量 -- · 12秒前')&&!html.includes('--%'));
assert(html.includes('A4:C1:38:46:6B:6F') && html.includes('BTHome 温湿度计'));
lang='en';renderExt();
assert(html.includes('BTHome Sensor'));
assert(html.includes('24.3°C · 51% · Battery -- · 12s ago')&&!html.includes('--%'));

// Bound model comes from the scan result with the same MAC (trim + uppercase, as iOS/Android); blank or unmatched falls back to BTHome name.
lang='zh';c.ext_sensor={driver:'bthome',mac:' a4:c1:38:46:6b:6f ',name:'raw'};
x.scan_results=[{driver:'bthome',mac:'A4:C1:38:46:6B:6F',name:'raw',model_zh:' 客厅温湿度计 ',model_en:'Living Room Meter',rssi:-60}];
renderExt();assert(html.includes('客厅温湿度计')&&!html.includes('BTHome 温湿度计'));assert(extRow().includes('客厅温湿度计'));
lang='en';renderExt();assert(html.includes('Living Room Meter'));assert(extRow().includes('Living Room Meter'));
x.scan_results[0].mac='a4:c1:38:46:6b:6f';lang='zh';renderExt();assert(html.includes('客厅温湿度计'));
x.scan_results[0].model_zh='   ';renderExt();assert(html.includes('BTHome 温湿度计')&&extRow().includes('BTHome 温湿度计'));
x.scan_results[0].model_zh='客厅温湿度计';x.scan_results[0].mac='A4-C1-38-46-6B-6F';renderExt();assert(!html.includes('客厅温湿度计')&&html.includes('BTHome 温湿度计'));
x.scan_results=[];c.ext_sensor={driver:'other',mac:'A4:C1:38:46:6B:6F',name:' Custom '};renderExt();assert(html.includes('Custom')&&extRow().includes('Custom'));
c.ext_sensor={driver:'bthome',mac:'A4:C1:38:46:6B:6F'};

// Blank MAC / unknown model fall back to '--'.
c.ext_sensor={driver:'unknown',mac:'   ',name:'   '};renderExt();
assert(html.includes('>--<'));

// Built-in selected: paired tail shown, low battery warning suppressed.
lang='zh';c.sensor_source=0;c.ext_sensor={driver:'bthome',mac:'A4:C1:38:46:6B:6F'};
x.battery_pct=20;x.state='lost';renderExt();
assert(html.includes('已绑定 · 尾号 6B:6F')&&!html.includes('请尽快更换'));

// Lost banner switches copy by enabled && automatic and uses danger ('err') style.
c.sensor_source=1;c.enabled=false;c.automatic=true;renderExt();
assert(html.includes('err:外置传感器已失联超过 3 分钟')&&html.includes('开启自动模式时将满速')&&!html.includes('自动模式已满速 100%'));
c.enabled=true;c.automatic=true;renderExt();
assert(html.includes('自动模式已满速 100%'));
lang='en';renderExt();assert(html.includes('Auto mode is running at 100% for safety.'));
// 3D printer usage: the lost warning says the printer logic is not affected (spec 4.1 / settings-ia 3D printer note).
printerOn=()=>true;renderExt();assert(html.includes('srcLostP')&&!html.includes('100% for safety'));printerOn=()=>false;
x.state='stale';x.age_s=66;renderExt();assert(html.includes('Weak signal (66s ago)'));

// Signal strength thresholds.
assert.equal(signal(-65),'Strong');assert.equal(signal(-66),'Fair');assert.equal(signal(-80),'Fair');assert.equal(signal(-81),'Weak');

// Error mapping for current bind_error codes, ble_busy, HTTP 400 fallback, and non-400 network fallback.
for(const code of ['ble_busy','save_failed','unsupported','timeout'])
 assert.equal(extError({ext_status:{bind_error:code}},400),code);
assert.equal(extError({ext_status:{bind_error:'busy'}},400),'busy');
assert.equal(extError({error:'ble_busy'},400),'ble_busy');
assert.equal(extError({},400),'busy');
assert.equal(extError({},503),'network');

// Binding progress + 2500ms success toast.
lang='zh';x.binding=true;extUI.target='A4:C1:38:46:6B:6F';extUI.bindPending=false;renderExt();
assert(html.includes('正在等待传感器广播（最多 15 秒）'));
x.binding=false;x.bind_error='';renderExt();
assert.deepEqual(toasts.at(-1),['已绑定并切换为外置传感器',false,2500]);

// Binding error observed across true -> false transition displays error.
x.binding=true;renderExt();
x.binding=false;x.bind_error='timeout';renderExt();
assert(html.includes('已开启 BTHome v2 明文广播'));

// The temperature-source page is empty when the firmware has no external sensor support.
x.supported=false;assert.equal(extBody(),'');
'''
subprocess.run(['node','-e',spec+helpers+checks],check=True)
hub = (root/'components/single_fan/ble_sensor_hub.cpp').read_text()
for op in ['ext_bind','ext_scan_start','ext_scan_stop','ext_source','ext_unbind']:
    assert op in hub and op in page
for key in ['"scan_id"', '"scan_end_reason"', '"completed"', '"stopped"']:
    assert key in hub, key
cfg = (root/'config.yaml').read_text()
assert 'active: false' in cfg and 'continuous: false' in cfg and 'on_ble_advertise:' in cfg
scan_params = cfg.split('  scan_parameters:', 1)[1].split('  on_ble_advertise:', 1)[0]
assert all(f'{key}: {value}' in scan_params for key,value in
           [('duration','300s'), ('interval','100ms'), ('window','100ms'), ('active','false'), ('continuous','false')])

def method(name, following):
    return hub[hub.index(name):hub.index(following)]

advert = method('void BleSensorHub::advertisement(', 'void BleSensorHub::end_request(')
assert 'accept(sample, rssi, now)' in advert and 'stop_scan' not in advert
assert 'if (scanning_) {' in advert and 'if (!current) return;' in advert
assert '持续监听' in page and 'listens every 30s' not in page
# Exercise the production scheduler with a tracker that completes a 300 s segment or an async stop.
transitions = method('void BleSensorHub::end_request(', 'bool BleSensorHub::allow_calibration(')
update = method('void BleSensorHub::reset_diagnostics(', 'void BleSensorHub::accept(')
constants = '\n'.join(re.findall(r'static constexpr uint32_t [^;]+;', hub))
timing = r"""
#include <cassert>
#include <cstdint>
#include <string>
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
namespace bt {
enum class ScannerState { IDLE, STARTING, RUNNING, STOPPING };
struct Tracker {
  ScannerState state{ScannerState::IDLE};
  int starts{}, stops{};
  bool scan_running() const { return state == ScannerState::RUNNING; }
  ScannerState get_scanner_state() const { return state; }
  void start_scan_if_idle() { assert(state == ScannerState::IDLE); ++starts; state = ScannerState::STARTING; }
  void stop_scan() { assert(scan_running()); ++stops; state = ScannerState::STOPPING; }
};
Tracker tracker;
Tracker *global_esp32_ble_tracker = &tracker;
}
struct Core { bool use_external{true}; bool external() const { return use_external; } };
struct Owner { Core core; };
struct BleSensorHub {
  Owner owner; Owner *owner_ = &owner;
  bool scanning_{}, binding_{}, listening_{}, boot_ready_{}, busy_{};
  uint32_t request_at_{}, boot_at_{}, diagnostic_at_{}, reports_{}, target_reports_{}, bthome_reports_{};
  std::string error_, scan_end_reason_;
  bool busy() const { return busy_; }
  void end_request(const char *); void pause(const char *); void reset_diagnostics(uint32_t); void update(uint32_t);
};
""" + constants + transitions + update + r"""
int main() {
  using bt::ScannerState;
  for (uint32_t start : {0U, UINT32_MAX - 10000}) {
    bt::tracker = {};
    auto &t = bt::tracker;
    BleSensorHub h;
    h.boot_at_ = start;
    auto at = [&](uint32_t offset) { h.update(start + offset); };
    at(14999); assert(!h.listening_ && !t.starts);
    at(15000); assert(h.listening_ && !h.scanning_ && t.starts == 1);
    t.state = ScannerState::RUNNING;
    at(45000); at(105000); at(314999); assert(t.starts == 1 && !t.stops);
    t.state = ScannerState::IDLE; at(315000); assert(t.starts == 2 && h.scan_end_reason_.empty());
    h.busy_ = true; at(315001); assert(!h.listening_ && !t.stops);
    t.state = ScannerState::RUNNING; at(315002); assert(t.stops == 1);
    t.state = ScannerState::IDLE; at(316000); assert(t.starts == 2);
    h.busy_ = false; at(316001); assert(h.listening_ && t.starts == 3);
    t.state = ScannerState::RUNNING;
    h.scanning_ = true; h.request_at_ = start + 320000; at(329999);
    assert(h.scanning_ && !h.listening_); at(330000);
    assert(h.listening_ && !h.scanning_ && h.scan_end_reason_ == "completed" && t.stops == 1);
    h.owner.core.use_external = false; at(330001);
    assert(!h.listening_ && t.stops == 2);
    t.state = ScannerState::IDLE; h.binding_ = true; h.request_at_ = start + 340000;
    at(340000); assert(t.starts == 4 && !h.listening_);
    t.state = ScannerState::RUNNING; at(354999); assert(h.binding_);
    at(355000); assert(!h.binding_ && h.error_ == "timeout" && t.stops == 3);
  }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    binary = Path(tmp) / 'listen-test'
    subprocess.run([os.environ.get('CXX', 'clang++'), '-std=c++17', '-x', 'c++', '-', '-o', binary],
                   input=timing, text=True, check=True)
    subprocess.run([binary], check=True)
print('PASS continuous passive listening: boot delay, renewal, pause, search, binding and clock rollover')
for obsolete in ['ble_client', 'sensor_client', 'CONFIG_BT_GATTC_CACHE_NVS_FLASH', 'connect_failed']:
    assert obsolete not in cfg + hub + page
assert 'class="ext-tag"' in page
assert "bn('err','alert',t('tempFault'),t('tempFaultS'))" in page
print('PASS external sensor dialog, scan_end_reason, bilingual errors, signal thresholds and command wiring')
